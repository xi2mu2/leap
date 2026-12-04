# 生成更新清单（latest.json）并签名。
#
# 客户端检查更新时读的就是这份文件。它是整条更新链路的入口，所以：
#   - 每个产物的 size 与 sha256 必须是实测值，不能手填；
#   - 生成后立刻用 release-key 私钥签名，签名对象是文件的原始字节，
#     因此必须先写文件、再签名，顺序不能反。
#
# 用法：
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\gen_manifest.ps1 `
#       -Version 2.18.0 `
#       -Installer release\leap-2.18.0-setup.exe `
#       -Portable  release\leap-v2.18.0-win64.zip `
#       -OutFile   release\latest.json `
#       [-Notes "改动说明"] [-Channel stable] [-Repo xi2mu2/leap]
#       [-NetdiskFile release\\netdisk-v2.18.0.json]
#
# -NetdiskFile 指向一个 {"url": "...", "pwd": "..."} 文件。网盘入口写进清单顶层
# netdisk 字段，必须在签名前提供：签名覆盖 latest.json 的原始字节，生成后再改
# 清单会让客户端验签一律失败。

param(
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$OutFile,
    [string]$Installer = '',
    [string]$Portable = '',
    [string]$Notes = '',
    [string]$NotesFile = '',
    [string]$Channel = 'stable',
    [string]$Repo = 'xi2mu2/leap',
    [string]$MinSupportedVersion = '',
    [string]$NetdiskFile = '',
    [string]$ReleasedAt = '',
    [switch]$NoSign
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot

function Get-AssetEntry {
    param([string]$Path, [string]$Tag)
    if ([string]::IsNullOrWhiteSpace($Path) -or -not (Test-Path $Path)) {
        return $null
    }
    $full = (Resolve-Path $Path).Path
    $name = Split-Path -Leaf $full
    $hash = (Get-FileHash -Path $full -Algorithm SHA256).Hash.ToLowerInvariant()
    $size = (Get-Item $full).Length
    $url = "https://github.com/$Repo/releases/download/v$Version/$name"
    Write-Host ("  {0,-9} {1}  {2:N0} bytes  {3}" -f $Tag, $name, $size, $hash.Substring(0, 12))
    return [ordered]@{
        url     = $url
        mirrors = @()
        size    = $size
        sha256  = $hash
    }
}

Write-Host "Generating update manifest..."
Write-Host "  version: $Version   channel: $Channel"

$assets = [ordered]@{}
$installerEntry = Get-AssetEntry -Path $Installer -Tag 'installer'
$portableEntry  = Get-AssetEntry -Path $Portable  -Tag 'portable'
if ($null -ne $installerEntry) { $assets['installer'] = $installerEntry }
if ($null -ne $portableEntry)  { $assets['portable']  = $portableEntry }

if ($assets.Count -eq 0) {
    throw "两个产物都不存在，拒绝生成清单：installer='$Installer' portable='$Portable'"
}

# 更新说明优先读文件：多行 Markdown 在命令行里传容易把换行和引号吃掉。
if (-not [string]::IsNullOrWhiteSpace($NotesFile)) {
    if (-not (Test-Path $NotesFile)) {
        throw "更新说明文件不存在：$NotesFile"
    }
    $Notes = Get-Content -Path $NotesFile -Raw -Encoding UTF8
}
if ([string]::IsNullOrWhiteSpace($Notes)) {
    $Notes = "leap v$Version"
}

if ([string]::IsNullOrWhiteSpace($MinSupportedVersion)) {
    # 默认与当前版本相同：老版本客户端不会被强制要求先升级。
    $MinSupportedVersion = $Version
}

# 网盘手动下载入口。只写进清单顶层 netdisk 字段，**不**写进 assets 的 mirrors：
# 下载器对 mirrors 做普通 HTTP GET，网盘分享页返回的是 HTML，会被当成镜像去试，
# 最后 SHA-256 校验失败，反而把正常下载链路带坏。
#
# 关键：这一步必须在签名之前完成。签名覆盖的是 latest.json 的原始字节，
# 任何"生成完再改清单"的动作都会让签名失效，客户端验签一律拒绝。
$netdisk = $null
if (-not [string]::IsNullOrWhiteSpace($NetdiskFile)) {
    if (-not (Test-Path $NetdiskFile)) {
        throw "网盘信息文件不存在：$NetdiskFile"
    }
    $netdisk = (Get-Content -Path $NetdiskFile -Raw -Encoding UTF8) | ConvertFrom-Json
    if (-not $netdisk -or [string]::IsNullOrWhiteSpace($netdisk.url)) {
        Write-Warning "网盘信息文件 $NetdiskFile 里没有 url，忽略网盘入口。"
        $netdisk = $null
    } else {
        Write-Host ("  netdisk: {0}" -f $netdisk.url)
    }
}

# 补写网盘链接这类「同版本重跑」不应改变发布日期：沿用原清单里的 releasedAt。
# 只有显式传 -ReleasedAt 或原清单版本不同时才用当前时间。
if ([string]::IsNullOrWhiteSpace($ReleasedAt)) {
    $releasedAt = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    $prevPath = $OutFile
    if (-not ($prevPath -match '^[A-Za-z]:[\\/]' -or $prevPath.StartsWith('/'))) {
        $prevPath = Join-Path $repoRoot $OutFile
    }
    if (Test-Path $prevPath) {
        try {
            $prev = (Get-Content -Path $prevPath -Raw -Encoding UTF8) | ConvertFrom-Json
            if ($prev.version -eq $Version -and -not [string]::IsNullOrWhiteSpace($prev.releasedAt)) {
                $releasedAt = $prev.releasedAt
                Write-Host ("  releasedAt: {0} (same version re-run, keeping original date)" -f $releasedAt)
            }
        } catch { }
    }
} else {
    $releasedAt = $ReleasedAt
    Write-Host ("  releasedAt: {0} (explicit)" -f $releasedAt)
}
$manifest = [ordered]@{
    schema              = 1
    channel             = $Channel
    version             = $Version
    displayVersion      = "v$Version"
    releasedAt          = $releasedAt
    minSupportedVersion = $MinSupportedVersion
    notes               = $Notes
    releaseUrl          = "https://github.com/$Repo/releases/tag/v$Version"
}
if ($null -ne $netdisk) {
    $manifest['netdisk'] = [ordered]@{
        url = $netdisk.url
        pwd = [string]$netdisk.pwd
    }
}
$manifest['assets'] = $assets

# 允许传绝对路径（含 MSYS 风格的 /tmp/...），只有相对路径才拼到仓库根目录下。
if ($OutFile -match '^[A-Za-z]:[\\/]' -or $OutFile.StartsWith('/')) {
    $outFull = $OutFile
} else {
    $outFull = Join-Path $repoRoot $OutFile
}
$outFull = [System.IO.Path]::GetFullPath($outFull)
$outDir = Split-Path -Parent $outFull
if (-not (Test-Path $outDir)) {
    New-Item -ItemType Directory -Path $outDir -Force | Out-Null
}

# 必须写成 UTF-8 无 BOM：客户端把文件原始字节交给验签，BOM 会让
# 签名与解析用到的字节不一致（解析器能吃 BOM，但字节已经变了）。
$json = $manifest | ConvertTo-Json -Depth 6
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($outFull, $json, $utf8NoBom)
Write-Host "  wrote $outFull"

if (-not $NoSign) {
    & (Join-Path $PSScriptRoot 'sign_manifest.ps1') -Path $outFull
} else {
    Write-Host "  -NoSign: 跳过签名（仅供本地测试）"
}

Write-Host "Manifest ready."
