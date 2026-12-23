<#
.SYNOPSIS
Upload the CSOS packages/ repository to Aliyun OSS.

.DESCRIPTION
Uses tools/ossutil.exe to upload packages/ to oss://<bucket>/<prefix>/.
Package payload files are uploaded before index, so clients never see an
index that references files that have not been uploaded yet.

Authentication is handled by ossutil itself (default ~/.ossutilconfig,
OSS_* environment variables, or -ConfigFile / -Profile). The script does
not store or accept AK/SK on the command line.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File tools\upload-packages-oss.ps1 `
    -Bucket my-bucket -Endpoint oss-cn-hangzhou.aliyuncs.com `
    -Prefix csos/packages

.EXAMPLE
$env:CSOS_OSS_BUCKET = 'my-bucket'
$env:CSOS_OSS_ENDPOINT = 'oss-cn-hangzhou.aliyuncs.com'
powershell -ExecutionPolicy Bypass -File tools\upload-packages-oss.ps1

.EXAMPLE
powershell -ExecutionPolicy Bypass -File tools\upload-packages-oss.ps1 `
    -Bucket my-bucket -DryRun
#>
[CmdletBinding()]
param(
    [string]$Bucket = $env:CSOS_OSS_BUCKET,
    [string]$Prefix = $(if ($env:CSOS_OSS_PREFIX) { $env:CSOS_OSS_PREFIX } else { 'csos/packages' }),
    [string]$PackagesDir = '',
    [string]$Endpoint = $env:CSOS_OSS_ENDPOINT,
    [string]$Region = $env:CSOS_OSS_REGION,
    [string]$ConfigFile = $env:CSOS_OSS_CONFIG,
    [string]$Profile = $env:CSOS_OSS_PROFILE,
    [switch]$DryRun,
    [switch]$ForceUpload,
    [switch]$PublicRead,
    [switch]$IncludeDocs
)

$ErrorActionPreference = 'Stop'

$ScriptRoot = if ($PSScriptRoot) {
    $PSScriptRoot
} else {
    Split-Path -Parent $MyInvocation.MyCommand.Path
}
if ([string]::IsNullOrWhiteSpace($PackagesDir)) {
    $PackagesDir = Join-Path (Split-Path -Parent $ScriptRoot) 'packages'
}

function Show-Usage {
    Write-Host @"
Usage:
  powershell -ExecutionPolicy Bypass -File tools\upload-packages-oss.ps1 -Bucket <bucket> [options]

Options:
  -Bucket <name>        OSS bucket name (or set CSOS_OSS_BUCKET)
  -Prefix <path>        OSS object prefix (default: csos/packages; env CSOS_OSS_PREFIX)
  -PackagesDir <dir>    Local package repository (default: <repo>\packages)
  -Endpoint <host>      OSS endpoint, e.g. oss-cn-hangzhou.aliyuncs.com (env CSOS_OSS_ENDPOINT)
  -Region <region>      OSS region, e.g. cn-hangzhou (env CSOS_OSS_REGION)
  -ConfigFile <file>    ossutil config file (default: ossutil's ~/.ossutilconfig)
  -Profile <name>       ossutil profile name
  -DryRun               Pass -n to ossutil, do not upload
  -ForceUpload          Upload every file even if destination is newer
  -PublicRead           Set uploaded objects to public-read ACL
  -IncludeDocs          Also upload packages/README.md and packages/.gitignore
"@
}

$script:OssUtil = Join-Path $ScriptRoot 'ossutil.exe'
if (-not (Test-Path -LiteralPath $script:OssUtil -PathType Leaf)) {
    Write-Error "ossutil.exe not found: $script:OssUtil"
    exit 1
}

if ([string]::IsNullOrWhiteSpace($Bucket)) {
    Write-Host 'ERROR: OSS bucket is required.' -ForegroundColor Red
    Show-Usage
    exit 2
}

$Bucket = ($Bucket -replace '^oss://', '').Trim('/')
if ([string]::IsNullOrWhiteSpace($Bucket)) {
    Write-Error 'Invalid bucket name.'
    exit 2
}

if (-not (Test-Path -LiteralPath $PackagesDir -PathType Container)) {
    Write-Error "packages directory not found: $PackagesDir"
    exit 1
}

$script:PackagesFull = (Resolve-Path -LiteralPath $PackagesDir).Path.TrimEnd('\', '/')
$script:IndexFile = Join-Path $script:PackagesFull 'index'
if (-not (Test-Path -LiteralPath $script:IndexFile -PathType Leaf)) {
    Write-Error "package index not found: $script:IndexFile"
    exit 1
}

$script:Bucket = $Bucket
$script:Prefix = ($Prefix -replace '\\', '/').Trim('/')
if ($script:Prefix -and $script:Prefix -notmatch '^[^/]+(/[^/]+)*$') {
    Write-Error "Invalid prefix: $Prefix"
    exit 2
}

if ([string]::IsNullOrWhiteSpace($Region) -and
    -not [string]::IsNullOrWhiteSpace($Endpoint)) {
    $endpointHost = ($Endpoint -replace '^https?://', '').TrimEnd('/')
    if ($endpointHost -match '^oss-([a-z0-9-]+?)(?:-internal)?\.aliyuncs\.com(?::\d+)?$') {
        $Region = $Matches[1]
    }
}

$script:CommonFlags = @()
if (-not [string]::IsNullOrWhiteSpace($ConfigFile)) {
    $script:CommonFlags += @('-c', $ConfigFile)
}
if (-not [string]::IsNullOrWhiteSpace($Profile)) {
    $script:CommonFlags += @('--profile', $Profile)
}
if (-not [string]::IsNullOrWhiteSpace($Endpoint)) {
    $script:CommonFlags += @('-e', $Endpoint)
}
if (-not [string]::IsNullOrWhiteSpace($Region)) {
    $script:CommonFlags += @('--region', $Region)
}

$script:CpFlags = @('--no-progress', '--no-error-report', '-f')
if (-not $ForceUpload) {
    $script:CpFlags += '--update'
}
if ($DryRun) {
    $script:CpFlags += '-n'
}
if ($PublicRead) {
    $script:CpFlags += @('--acl', 'public-read')
}

$script:DryRun = [bool]$DryRun
$script:VerboseOutput = [bool]($VerbosePreference -ne 'SilentlyContinue')

function Send-PackageFile {
    param(
        [string]$LocalPath,
        [string]$RelativePath,
        [string[]]$ExtraFlags = @(),
        [switch]$AlwaysUpload
    )

    if ($script:Prefix) {
        $dest = "oss://$($script:Bucket)/$($script:Prefix)/$RelativePath"
    } else {
        $dest = "oss://$($script:Bucket)/$RelativePath"
    }

    $flags = @()
    foreach ($flag in $script:CpFlags) {
        if ($AlwaysUpload -and $flag -eq '--update') {
            continue
        }
        $flags += $flag
    }
    $ossArgs = @('cp', $LocalPath, $dest) + $flags + $ExtraFlags + $script:CommonFlags

    $oldEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $output = & $script:OssUtil @ossArgs 2>&1
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $oldEap
    }

    if ($code -ne 0) {
        Write-Host ("FAILED: {0} -> {1} (exit {2})" -f $RelativePath, $dest, $code) -ForegroundColor Red
        foreach ($line in @($output)) {
            $text = ($line | Out-String).TrimEnd()
            if ($text) {
                Write-Host "  $text"
            }
        }
        return $false
    }
    if ($script:VerboseOutput) {
        foreach ($line in @($output)) {
            $text = ($line | Out-String).TrimEnd()
            if ($text) {
                Write-Verbose $text
            }
        }
    }
    return $true
}

$allEntries = @()
foreach ($file in Get-ChildItem -LiteralPath $script:PackagesFull -Recurse -File) {
    $rel = $file.FullName.Substring($script:PackagesFull.Length)
    if ($rel.StartsWith('\') -or $rel.StartsWith('/')) {
        $rel = $rel.Substring(1)
    }
    $rel = $rel.Replace('\', '/')
    if (-not $IncludeDocs -and ($rel -eq '.gitignore' -or $rel -eq 'README.md')) {
        continue
    }
    $allEntries += [pscustomobject]@{
        File = $file
        Rel = $rel
    }
}
$allEntries = @($allEntries | Sort-Object Rel)

$payloadEntries = @($allEntries | Where-Object { $_.Rel -ne 'index' })
$indexEntry = $allEntries | Where-Object { $_.Rel -eq 'index' } | Select-Object -First 1
if ($null -eq $indexEntry) {
    Write-Error 'index was excluded from upload list.'
    exit 1
}

$total = $payloadEntries.Count + 1
$uploaded = 0
$mode = if ($DryRun) { 'dry-run' } else { 'upload' }
$base = if ($script:Prefix) {
    "oss://$($script:Bucket)/$($script:Prefix)"
} else {
    "oss://$($script:Bucket)"
}

Write-Host "Starting ${mode}: $($payloadEntries.Count) payload file(s) + index -> $base"

for ($i = 0; $i -lt $payloadEntries.Count; $i++) {
    $entry = $payloadEntries[$i]
    Write-Host ("[{0}/{1}] {2}" -f ($i + 1), $total, $entry.Rel)
    if (-not (Send-PackageFile -LocalPath $entry.File.FullName -RelativePath $entry.Rel)) {
        Write-Host 'Payload upload failed; index was not updated.' -ForegroundColor Red
        exit 1
    }
    $uploaded++
}

Write-Host ("[{0}/{1}] index" -f $total, $total)
$indexFlags = @('--cache-control', 'no-cache', '--content-type', 'text/plain; charset=utf-8')
if (-not (Send-PackageFile -LocalPath $indexEntry.File.FullName -RelativePath 'index' -ExtraFlags $indexFlags -AlwaysUpload)) {
    Write-Host 'Index upload failed.' -ForegroundColor Red
    exit 1
}
$uploaded++

Write-Host ("Done: {0} object(s) {1} -> {2}" -f $uploaded, $mode, $base) -ForegroundColor Green

if (-not [string]::IsNullOrWhiteSpace($Endpoint)) {
    $ep = $Endpoint -replace '^https?://', ''
    $repoUrl = "https://$($script:Bucket).$ep"
    if ($script:Prefix) {
        $repoUrl += "/$($script:Prefix)"
    }
    Write-Host "CPM_REPO=$repoUrl"
}
