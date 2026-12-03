### Tools Version List

+ Make: GNU Make 4.4.1
+ Qemu: 9.1.91
+ MSVC: VS2026
+ x86_64-elf-gcc: gcc version 13.2.0 (GCC)
+ x86_64-elf-ld: GNU ld (GNU Binutils) 2.41
+ x86_64-elf-objcopy: GNU objcopy (GNU Binutils) 2.41

## 运行前的准备工作

### 1. 工具清单

| 用途 | 工具 | 说明 |
| --- | --- | --- |
| 内核/用户程序构建 | Cygwin64（make、gdb） | `C:\cygwin64\bin` 已在 PATH 中即可 |
| 内核/用户程序构建 | x86_64-elf-gcc 13.2.0 + Binutils 2.41 | 预编译包 `x86_64-elf-tools-windows.zip`（lordmilko/i686-elf-tools 的 13.2.0 发布），解压后把 `bin` 加入 PATH，本机放在 `D:\devtools\x86_64-elf` |
| 虚拟机 | QEMU（`qemu-system-x86_64`） | 加入 PATH |
| UEFI 构建 | Visual Studio 2026 生成工具（含 VCTools 工作负载，提供 cl/nmake） | 工具链标签为 `VS2026` |
| UEFI 构建 | Python 3.12（`py -3` 启动器可用） | EDK2 的 BaseTools 依赖 |
| UEFI 构建 | NASM | EDK2 汇编文件依赖 |
| UEFI 构建 | ACPICA iasl | OVMF 的 ACPI 表编译依赖 |
| 磁盘镜像 | Node.js + `csfs` | `npm install -g csos-fsshell`（或本地 `npm link`），提供 `csfs` 命令 |

### 2. 环境变量

| 变量 | 示例 | 用途 |
| --- | --- | --- |
| `NASM_PREFIX` | `%LOCALAPPDATA%\bin\NASM\` | EDK2 定位 nasm（注意结尾反斜杠） |
| `IASL_PREFIX` | `D:\devtools\iasl\` | EDK2 定位 iasl.exe（注意结尾反斜杠） |
| `VS2026_PREFIX` | 由 `edksetup` 自动设置 | VS 不装在默认路径时见下方补丁说明 |

交叉编译器的 `bin`、QEMU、Python、NASM、iasl 所在目录都应进入 PATH（系统或用户级均可；已打开的终端不会自动刷新，改完要新开窗口）。

### 3. 补齐 EDK2 源码（首次克隆后必做）

仓库只跟踪 `edk2/CsosBootPkg` 与 `edk2/MdeModulePkg/Application/HelloWorld`，其余 EDK2 代码被 `.gitignore` 忽略，需要自行补齐：

1. 完整克隆一份 `tianocore/edk2`，并初始化子模块：`git submodule update --init`。本项目实际用到的子模块包括 openssl、mbedtls、两处 brotli、oniguruma、libfdt、mipisyst、libtl、jansson、libspdm、TPM；
2. 把该源码树（不含 `.git`、上游 HelloWorld）覆盖到本仓库的 `edk2\` 目录；
3. 两处本地补丁（EDK2 属于第三方代码、已被 git 忽略，重新覆盖源码后需重打）：
   - `edk2\BaseTools\set_vsprefix_envs.bat`：VS2026 分支的两处 vswhere 查询需加上 `-products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64`，否则 VS2026 装在非默认路径（如 D 盘）时 `edksetup` 找不到它；
   - `edk2\BaseTools\Conf\tools_def.template` 与 `edk2\Conf\tools_def.txt`：VS2026 的 6 条 `*_CC_FLAGS`（IA32/X64 × DEBUG/RELEASE/NOOPT）末尾加 `/wd4819`。中文代码页（936）下部分上游源文件会触发 C4819，又因 `/WX` 被当作错误，不加必挂。

### 4. 构建

#### 4.1 内核与用户程序（Cygwin bash 或任意能调到 make 的终端）

```bash
make all        # 产物：build/kernel.elf、init.elf、compositor.elf、term.elf 等
make clean      # 清理 build/
```

#### 4.2 BaseTools 与 UEFI 程序（新开 cmd，在 edk2 目录）

每个新窗口都要先执行一次 `edksetup` 再 `build`，裸跑 `edksetup.bat`（不带 `VS2026`）会走默认的旧版 VS 环境：

```bat
cd /d D:\csos-v2-teach\edk2
edksetup.bat VS2026 Rebuild
build -a X64 -t VS2026 -b DEBUG -p CsosBootPkg\CsosBootPkg.dsc
build -a X64 -t VS2026 -b NOOPT -p OvmfPkg\OvmfPkgX64.dsc
```

- `Rebuild` 增量重编 BaseTools 的 C 工具（产物在 `BaseTools\Bin\Win32`），彻底重编用 `ForceRebuild`；日常只改代码时 `edksetup.bat VS2026` 即可；
- CsosBootPkg 产物：`Build\CsosBootPkg\DEBUG_VS2026\X64\EfiBoot.efi`、`GopMode.efi`；
- OVMF 产物：`Build\OvmfX64\NOOPT_VS2026\FV\OVMF.fd`。Makefile 写死的就是 `NOOPT_VS2026` 路径，不要换成 DEBUG/RELEASE 构建。

#### 4.3 磁盘镜像（首次必做）

`csfs create` 只生成空白镜像（无分区表），建好后用 TUI 建分区并格式化：

```bat
csfs create qemu\DMBR.img 256M
csfs create qemu\DGPT.img 256M
csfs qemu\DMBR.img
csfs qemu\DGPT.img
```

- `DMBR.img`：MBR 分区表，第 1 分区格式化为 **FAT32**（根盘，`make` 会把 init、字体等装进去，字体约 17MB，盘不要太小）；
- `DGPT.img`：GPT 分区表，第 1 分区格式化为 **ext4**（挂载为 `/data`）；
- 分区/文件系统约定与 `qemu\hda-contents\csos.cfg` 中的 `mount` 配置保持一致（hd2p0=FAT32 根，hd3p0=ext4 数据盘）。

### 5. 运行

```bash
make qemu
```

一条龙完成：编译全部程序 → 用 `csfs` 把 init/compositor/终端/字体等装入 `DMBR.img` 第 1 分区 → 把 `OVMF.fd`、`BOOTX64.EFI`（即 EfiBoot.efi）与各 ELF 拷到 `qemu\hda-contents` → 启动 QEMU。QEMU 带 `-s -S` 启动（暂停等待 gdb 连入 `127.0.0.1:1234`），配合 VS Code 里现成的 “QEMU Kernel (gdb)” 调试配置断点调试；不需要调试时去掉 `-s -S` 自行启动亦可。另有 `qemu.bat` 可在不重新构建时直接拉起虚拟机（仍需上述产物与镜像齐备）。

注：`make vbox`（生成 VirtualBox 镜像）另外依赖 `csos-image` 命令，不在 `csos-fsshell` 包内。

### 6. 常见问题

| 现象 | 原因与处理 |
| --- | --- |
| `PYTHON_COMMAND="py -3" does not exist` | 终端是装 Python 之前打开的，PATH 是旧快照；新开终端 |
| 初始化的是 Visual Studio 2022 而非 2026 | 在 VS2022 提示符里裸跑了 `edksetup.bat`；改用新开的普通 cmd 并带 `VS2026` 参数 |
| `Cannot find BaseTools Bin Win32` | 首次运行时的上游脚本误报（变量展开时序问题），后续汇总行里 `EDK_TOOLS_BIN` 正确即可，无视 |
| `error C2220 / C4819` | 中文代码页与 `/WX` 冲突；见第 3 节的 `/wd4819` 补丁 |
| `make: csfs: No such file or directory` | 未装 `csos-fsshell`，或其全局 bin 目录不在 PATH |
| `install-init` 找不到 `qemu/DMBR.img` | 未按 4.3 创建并分区格式化镜像 |