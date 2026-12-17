<#
.SYNOPSIS
  CSOS 项目一键初始化脚本。

.DESCRIPTION
  依次完成运行前的全部准备工作：
    1. 检查必备工具（交叉编译器、make、csfs、py 启动器等）与环境变量（NASM_PREFIX、IASL_PREFIX）；
    2. 创建磁盘镜像 qemu\DEXT4.img（2G，单分区 ext4 根盘）并完成分区与格式化（全程命令行，经 Node 调用 csos-fsshell 的 core 库实现）；
    3. 编译内核（make kernel）；
    4. 在 cmd 环境中执行 edksetup 并编译 EDK2 的 CsosBootPkg 与 OVMF；
    5. 编译用户程序并安装 OS 到磁盘镜像与启动盘（make install，含 sysroot）。
  全部为增量操作，可重复执行；已完成的步骤会自动跳过或走增量。

.EXAMPLE
  .\setup.ps1
  完整初始化。

.EXAMPLE
  .\setup.ps1 -SkipOvmf
  跳过耗时较长的 OVMF 编译。

.EXAMPLE
  .\setup.ps1 -SkipImages -SkipKernel
  只编 EDK2 部分（BaseTools、CsosBootPkg、OVMF）。
#>
[CmdletBinding()]
param(
    # 跳过磁盘镜像的创建与检查
    [switch]$SkipImages,
    # 跳过内核与 OS 安装构建（make kernel / make install）
    [switch]$SkipKernel,
    # 跳过全部 EDK2 构建（BaseTools、CsosBootPkg、OVMF）
    [switch]$SkipEdk2,
    # 只跳过 OVMF 构建（CsosBootPkg 仍编）
    [switch]$SkipOvmf
)

$ErrorActionPreference = 'Stop'

# 脚本所在目录即项目根目录，保证从任何位置调用都定位正确
$ProjectRoot = $PSScriptRoot
if (-not $ProjectRoot) { $ProjectRoot = (Get-Location).Path }
$Edk2Dir  = Join-Path $ProjectRoot 'edk2'
$QemuDir  = Join-Path $ProjectRoot 'qemu'

function Write-Step([string]$Text) {
    Write-Host "`n=== $Text ===" -ForegroundColor Cyan
}

# 执行外部命令并在退出码非 0 时抛错中断（Windows PowerShell 5.1 不会因外部命令失败自动停）
function Invoke-Native {
    param(
        [Parameter(Mandatory)][string]$File,
        [string[]]$ArgList = @(),
        [Parameter(Mandatory)][string]$What
    )
    Write-Host "> $File $($ArgList -join ' ')" -ForegroundColor DarkGray
    & $File @ArgList
    if ($LASTEXITCODE -ne 0) { throw "$What 失败（退出码 $LASTEXITCODE）" }
}

# 断言某个命令在 PATH 中可用，缺失时给出可操作的提示
function Assert-Command([string]$Name, [string]$Hint) {
    if (-not (Get-Command $Name -ErrorAction SilentlyContinue)) {
        throw "缺少必备命令 '$Name'。$Hint"
    }
}

# 断言环境变量指向的文件存在（当前进程没有时回退到用户/系统级读取，方便刚改完环境变量未开新窗口的情况）
function Assert-EnvFile([string]$VarName, [string]$FileName, [string]$Hint) {
    $dir = [Environment]::GetEnvironmentVariable($VarName, 'Process')
    if (-not $dir) { $dir = [Environment]::GetEnvironmentVariable($VarName, 'User') }
    if (-not $dir) { $dir = [Environment]::GetEnvironmentVariable($VarName, 'Machine') }
    if (-not $dir) { throw "环境变量 $VarName 未设置。$Hint" }
    $file = Join-Path $dir $FileName
    if (-not (Test-Path $file)) { throw "环境变量 $VarName 指向的文件不存在：$file。$Hint" }
}

# 前置检查：只检查本次启用步骤真正依赖的工具
function Test-Prerequisites {
    Write-Step '检查必备工具与环境变量'

    if (-not $SkipImages -or -not $SkipKernel) {
        Assert-Command 'csfs' '请先安装：npm install -g csos-fsshell（或在本地包目录 npm link）。'
    }
    if (-not $SkipImages) {
        # 建盘的分区/格式化经 Node 调用 csos-fsshell 的 core 库完成，故 node/npm 也必须可用
        Assert-Command 'node' 'csfs 及其 core 库都依赖 Node.js，请先安装 Node.js。'
        Assert-Command 'npm' '需要用 npm root -g 定位全局安装的 csos-fsshell 包。'
    }
    if (-not $SkipKernel) {
        Assert-Command 'x86_64-elf-gcc' '请把 x86_64-elf-tools 的 bin 目录加入 PATH。'
        Assert-Command 'make' '请确认 Cygwin64 的 bin 目录在 PATH 中（提供 GNU Make）。'
    }
    if (-not $SkipEdk2) {
        Assert-Command 'py' '请安装 Windows 版 Python 3.12 并确保 py 启动器可用（EDK2 依赖 py -3）。'
        Assert-EnvFile 'NASM_PREFIX' 'nasm.exe' '示例：setx NASM_PREFIX "%LOCALAPPDATA%\bin\NASM\"（注意结尾反斜杠），改后新开窗口。'
        Assert-EnvFile 'IASL_PREFIX' 'iasl.exe' '示例：setx IASL_PREFIX "D:\devtools\iasl\"（注意结尾反斜杠），改后新开窗口。'
    }
    # QEMU 只在最后运行阶段用到，缺失只警告不中断初始化
    if (-not (Get-Command 'qemu-system-x86_64' -ErrorAction SilentlyContinue)) {
        Write-Warning '未在 PATH 中找到 qemu-system-x86_64，初始化可继续，但之后无法用 make qemu 启动虚拟机。'
    }
    Write-Host '工具与环境变量检查通过。'
}

# 判断镜像是否已建立分区表：检查 MBR 签名 0x55AA 且任一分区表项类型非 0（GPT 的保护 MBR 类型为 0xEE，同样识别）
function Test-DiskPartitioned([string]$Path) {
    try {
        $stream = [System.IO.File]::OpenRead($Path)
        try {
            if ($stream.Length -lt 512) { return $false }
            $sector = New-Object byte[] 512
            [void]$stream.Read($sector, 0, 512)
        } finally { $stream.Dispose() }
    } catch { return $false }

    if ($sector[510] -ne 0x55 -or $sector[511] -ne 0xAA) { return $false }
    for ($i = 0; $i -lt 4; $i++) {
        # 分区表从偏移 446 开始，每项 16 字节，+4 处为分区类型
        if ($sector[446 + $i * 16 + 4] -ne 0) { return $true }
    }
    return $false
}

# csfs 命令行暂不提供分区/格式化，而其 TUI 用的正是包内 core 库（initPartitionTable/addPartition）；
# 这里通过 Node 直接调用同一套 dist/core 实现，全程命令行建盘，不再要求用户打开 TUI。
$script:CsfsPackageRoot  = $null
$script:MkDiskHelperPath = $null

# 定位全局安装的 csos-fsshell 包目录（npm link 的本地包同理，npm root -g 指向其全局链接处）
function Get-CsfsPackageRoot {
    if ($script:CsfsPackageRoot) { return $script:CsfsPackageRoot }
    $globalRoot = (& npm root -g | Select-Object -First 1)
    if (-not $globalRoot) { throw '无法通过 npm root -g 定位全局包目录，请确认 npm 可用。' }
    $pkg = Join-Path $globalRoot.Trim() 'csos-fsshell'
    if (-not (Test-Path (Join-Path $pkg 'dist\core\disk.js'))) {
        throw "在 $pkg 下找不到 dist\core，请确认 csos-fsshell 已全局安装（npm install -g csos-fsshell）且已构建 dist。"
    }
    $script:CsfsPackageRoot = $pkg
    return $pkg
}

# 生成临时 Node 助手（建盘/补分区/校验三合一），主流程结束时由 finally 删除
function Get-MkDiskHelper {
    if ($script:MkDiskHelperPath -and (Test-Path $script:MkDiskHelperPath)) { return $script:MkDiskHelperPath }
    $code = @'
import { join } from "node:path";
import { pathToFileURL } from "node:url";

// 参数：<包目录> <镜像路径> <mbr|gpt> <FAT32|ext4> <字节数> <卷标>
const [pkgRoot, imagePath, style, fs, sizeText, label] = process.argv.slice(2);
const core = (name) => import(pathToFileURL(join(pkgRoot, "dist", "core", name)).href);
const { DiskImage } = await core("image.js");
const { initPartitionTable, addPartition, inspectDisk } = await core("disk.js");

// 不存在则按指定大小新建（create 用 wx 语义，已存在会抛错转打开）
let img;
try {
  img = await DiskImage.create(imagePath, Number(sizeText));
} catch {
  img = await DiskImage.open(imagePath);
}
try {
  const before = await inspectDisk(img);
  if (before.volumes.some((v) => v.kind === "partition")) {
    console.log("ALREADY_PARTITIONED");
    process.exit(0);
  }
  await initPartitionTable(img, style);
  // 统一 1MiB（2048 扇区）对齐起始；GPT 末尾再留 1MiB 余量避开备份头区
  const startLba = 2048;
  const sectors = img.totalSectors - startLba - (style === "gpt" ? 2048 : 0);
  await addPartition(img, { startLba, sectors, fs, label });
  // 建后自检：必须能检出第 1 分区的文件系统才算成功
  const after = await inspectDisk(img);
  const vol = after.volumes.find((v) => v.kind === "partition");
  if (!vol || !vol.fs) throw new Error("分区后未检出文件系统");
  console.log(vol.fs.type);
} finally {
  await img.close();
}
'@
    $path = Join-Path ([System.IO.Path]::GetTempPath()) "csos-mkdisk-$PID.mjs"
    Set-Content -Path $path -Value $code -Encoding UTF8
    $script:MkDiskHelperPath = $path
    return $path
}

# 把 2G 这类容量文本换算为字节（与 csfs create 的后缀约定保持一致）
function Convert-SizeToBytes([string]$Text) {
    if ($Text -notmatch '^(\d+)\s*([KMG])$') { throw "无法解析的容量：$Text（示例：2G）" }
    $bytes = [int64]$Matches[1]
    switch ($Matches[2]) {
        'K' { $bytes *= 1KB }
        'M' { $bytes *= 1MB }
        'G' { $bytes *= 1GB }
    }
    return $bytes
}

# 确保单块磁盘镜像就绪：已分区直接跳过；不存在或未分区时全程命令行新建/补建并格式化
function Ensure-DiskImage([string]$Name, [string]$Size, [string]$Style, [string]$Fs, [string]$Label) {
    $path = Join-Path $QemuDir $Name
    if ((Test-Path $path) -and (Test-DiskPartitioned $path)) {
        Write-Host "$Name 已就绪（已分区），跳过。"
        return
    }

    $bytes  = Convert-SizeToBytes $Size
    $helper = Get-MkDiskHelper
    $pkg    = Get-CsfsPackageRoot
    Write-Host "命令行初始化 $Name（$Style + $Fs，$Size）..."
    Invoke-Native 'node' @($helper, $pkg, $path, $Style, $Fs, "$bytes", $Label) "初始化镜像 $Name"
    if (-not (Test-DiskPartitioned $path)) { throw "$Name 初始化后仍未检出分区表" }
    Write-Host "$Name 就绪。"
}

function Initialize-DiskImages {
    Write-Step '准备磁盘镜像'
    # 单块 2G 根盘：MBR 分区表，第 1 分区占满整个磁盘并格式化为 ext4，挂载到 /
    Ensure-DiskImage 'DEXT4.img' '2G' 'mbr' 'ext4' 'CSOSROOT'
}

function Build-Kernel {
    Write-Step '编译内核（make kernel）'
    Push-Location $ProjectRoot
    try {
        Invoke-Native 'make' @('kernel') '内核构建'
    } finally { Pop-Location }
    Write-Host "内核产物：$(Join-Path $ProjectRoot 'build\kernel.elf')"
}

function Install-Os {
    Write-Step '编译用户程序并安装 OS（make install）'
    Push-Location $ProjectRoot
    try {
        Invoke-Native 'make' @('install') 'OS 安装'
    } finally { Pop-Location }
}

function Build-Edk2 {
    Write-Step '编译 EDK2（BaseTools、CsosBootPkg、OVMF）'
    # edksetup.bat 是 cmd 批处理，环境变量无法传回 PowerShell，必须整条链放在同一个 cmd 进程里执行；
    # 每个新窗口都要先 edksetup 且必须带 VS2026 参数，否则会走默认的旧版 VS 环境
    $buildCmds = @('build -a X64 -t VS2026 -b DEBUG -p CsosBootPkg\CsosBootPkg.dsc')
    if (-not $SkipOvmf) {
        $buildCmds += 'build -a X64 -t VS2026 -b NOOPT -p OvmfPkg\OvmfPkgX64.dsc'
    }
    $cmdLine = "cd /d `"$Edk2Dir`" && call edksetup.bat VS2026 Rebuild && " + ($buildCmds -join ' && ')
    Write-Host "> cmd /c $cmdLine" -ForegroundColor DarkGray
    & cmd.exe /c $cmdLine
    if ($LASTEXITCODE -ne 0) { throw "EDK2 构建失败（退出码 $LASTEXITCODE），完整输出见上方日志" }

    Write-Host "CsosBootPkg 产物：$(Join-Path $Edk2Dir 'Build\CsosBootPkg\DEBUG_VS2026\X64\EfiBoot.efi')"
    if (-not $SkipOvmf) {
        Write-Host "OVMF 产物：$(Join-Path $Edk2Dir 'Build\OvmfX64\NOOPT_VS2026\FV\OVMF.fd')"
    }
}

try {
    Write-Host "CSOS 项目初始化（根目录：$ProjectRoot）"
    Test-Prerequisites
    if (-not $SkipImages) { Initialize-DiskImages } else { Write-Step '跳过磁盘镜像（-SkipImages）' }
    if (-not $SkipKernel) { Build-Kernel }          else { Write-Step '跳过内核构建（-SkipKernel）' }
    if (-not $SkipEdk2)    { Build-Edk2 }            else { Write-Step '跳过 EDK2 构建（-SkipEdk2）' }
    if (-not $SkipKernel)  { Install-Os }            else { Write-Step '跳过用户程序构建与 OS 安装（-SkipKernel）' }

    Write-Step '初始化完成'
    Write-Host '下一步运行：make qemu（只编译内核并启动 QEMU，带 gdb 调试桩）'
} catch {
    Write-Host "`n初始化中断：$($_.Exception.Message)" -ForegroundColor Red
    exit 1
} finally {
    # 删除建盘用的临时 Node 助手，不留临时文件
    if ($script:MkDiskHelperPath -and (Test-Path $script:MkDiskHelperPath)) {
        Remove-Item $script:MkDiskHelperPath -Force -ErrorAction SilentlyContinue
    }
}
