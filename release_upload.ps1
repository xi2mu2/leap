<#
.SYNOPSIS
    Publish a GitHub Release for the leap project: create (or reuse) the release,
    then upload the installer and the portable zip.

.DESCRIPTION
    Works around three environment quirks that broke earlier attempts:
      1. Asset upload MUST go to uploads.github.com, not api.github.com.
      2. Deleting an asset uses /releases/assets/{id} (no release id in the path).
      3. PowerShell 5.1 mangles non-ASCII JSON bodies; bodies are read from a
         UTF-8 file and sent as UTF-8 bytes.

    The token is never written to disk. Supply it via the GH_TOKEN environment
    variable, or you will be prompted for it.

.PARAMETER Version
    Version to publish, e.g. 2.17.4. Defaults to the contents of VERSION.txt.

.PARAMETER NotesFile
    Optional UTF-8 file used as the release body. Defaults to
    release\notes-v<Version>.md when that file exists.

.PARAMETER Force
    Re-upload assets even when an asset with the same name already exists.

.PARAMETER Draft
    Create / keep the release as a draft.

.EXAMPLE
    $env:GH_TOKEN = "ghp_xxx"
    .\release_upload.ps1
#>
[CmdletBinding()]
param(
    [string]$Version,
    [string]$NotesFile,
    [string]$Repo = "xi2mu2/leap",
    [switch]$Force,
    [switch]$Draft
)

$ErrorActionPreference = "Stop"

# --------------------------------------------------------------- prerequisites
$Root = $PSScriptRoot
if (-not $Root) { $Root = (Get-Location).Path }

if (-not $Version) {
    $versionPath = Join-Path $Root "VERSION.txt"
    if (-not (Test-Path $versionPath)) { throw "VERSION.txt not found under $Root; pass -Version explicitly." }
    $Version = (Get-Content $versionPath -Raw).Trim()
}
if ($Version -notmatch "^\d+\.\d+\.\d+$") { throw "Version [$Version] does not look like x.y.z." }

$Tag        = "v$Version"
$Name       = "leap v$Version"
$ReleaseDir = Join-Path $Root "release"

$Zip   = Join-Path $ReleaseDir "leap-v$Version-win64.zip"
$Setup = Join-Path $ReleaseDir "leap-$Version-setup.exe"

foreach ($f in @($Zip, $Setup)) {
    if (-not (Test-Path $f)) {
        throw ("Missing release artifact: " + $f + [Environment]::NewLine + "Run build_release.bat first.")
    }
}
$Manifest = Join-Path $ReleaseDir "latest.json"
$Sig      = Join-Path $ReleaseDir "latest.json.sig"

# The update manifest and its signature MUST be release assets: clients fetch
# them from /releases/latest/download/latest.json. Uploading them by hand is
# the easiest way to break the update channel.
if (-not (Test-Path $Manifest)) {
    throw ("Missing update manifest: " + $Manifest + [Environment]::NewLine + "Run build_release.bat first.")
}

$Assets = @($Zip, $Setup, $Manifest)
if (Test-Path $Sig) {
    $Assets += $Sig
} else {
    Write-Warning "latest.json.sig is missing - clients will refuse automatic installs for this release."
}

if (-not $NotesFile) {
    $candidate = Join-Path $ReleaseDir "notes-v$Version.md"
    if (Test-Path $candidate) { $NotesFile = $candidate }
}

$Token = $env:GH_TOKEN
if (-not $Token) {
    $secure = Read-Host "GitHub token (classic, public_repo scope)" -AsSecureString
    $bstr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($secure)
    try { $Token = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($bstr) }
    finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($bstr) }
}
if (-not $Token) { throw "No token supplied." }

$Headers = @{
    Authorization = "Bearer $Token"
    Accept        = "application/vnd.github+json"
    "User-Agent"  = "leap-release"
}
$Api = "https://api.github.com/repos/$Repo"

Write-Host "==> Repo    : $Repo"
Write-Host "==> Version : $Version (tag $Tag)"
Write-Host "==> Assets  :"
foreach ($a in $Assets) {
    $len = (Get-Item $a).Length
    Write-Host ("      {0}  ({1:N0} bytes)" -f (Split-Path $a -Leaf), $len)
}

# ------------------------------------------------------------------ token check
try {
    $me = Invoke-WebRequest -Method Get -Uri "https://api.github.com/user" -Headers $Headers -UseBasicParsing
} catch {
    throw "Token rejected: $($_.Exception.Message)"
}
$scopes = $me.Headers["X-OAuth-Scopes"]
$login  = ($me.Content | ConvertFrom-Json).login
Write-Host "==> Auth    : $login (scopes: $scopes)"
if ($scopes -and ($scopes -notmatch "repo")) {
    throw "Token lacks the repo/public_repo scope; it cannot upload release assets."
}

# --------------------------------------------------------- find or create release
Write-Host "==> Looking for an existing release..."
$existing = $null
try {
    $rels = Invoke-RestMethod -Method Get -Uri "$Api/releases?per_page=100" -Headers $Headers
    $existing = $rels | Where-Object { $_.tag_name -eq $Tag } | Select-Object -First 1
} catch {
    throw "Could not list releases: $($_.Exception.Message)"
}

$bodyText = $null
if ($NotesFile) {
    if (-not (Test-Path $NotesFile)) { throw "Notes file not found: $NotesFile" }
    $bodyText = [System.IO.File]::ReadAllText((Resolve-Path $NotesFile), [System.Text.Encoding]::UTF8)
    Write-Host "==> Notes   : $NotesFile ($($bodyText.Length) chars)"
} else {
    Write-Host "==> Notes   : none (body left unchanged)"
}

if ($existing) {
    $Release = $existing
    Write-Host "==> Release : existing #$($Release.id) ($($Release.assets.Count) assets)"
    if ($bodyText) {
        $patchJson  = @{ body = $bodyText } | ConvertTo-Json
        $patchBytes = [System.Text.Encoding]::UTF8.GetBytes($patchJson)
        Invoke-RestMethod -Method Patch -Uri "$Api/releases/$($Release.id)" -Headers $Headers -Body $patchBytes -ContentType "application/json; charset=utf-8" | Out-Null
        Write-Host "      body updated (UTF-8)"
    }
    if ($Draft -and (-not $Release.draft)) {
        $d2 = [System.Text.Encoding]::UTF8.GetBytes((@{ draft = $true } | ConvertTo-Json))
        Invoke-RestMethod -Method Patch -Uri "$Api/releases/$($Release.id)" -Headers $Headers -Body $d2 -ContentType "application/json; charset=utf-8" | Out-Null
        Write-Host "      marked as draft"
    }
} else {
    Write-Host "==> Release : creating a new one"
    $payload = @{
        tag_name     = $Tag
        name         = $Name
        draft        = [bool]$Draft
        prerelease   = $false
    }
    if ($bodyText) { $payload.body = $bodyText } else { $payload.generate_release_notes = $true }
    $json  = $payload | ConvertTo-Json
    $bytes = [System.Text.Encoding]::UTF8.GetBytes($json)
    $Release = Invoke-RestMethod -Method Post -Uri "$Api/releases" -Headers $Headers -Body $bytes -ContentType "application/json; charset=utf-8"
    Write-Host "      created #$($Release.id)"
}

$ReleaseId  = $Release.id
$UploadBase = "https://uploads.github.com/repos/$Repo/releases/$ReleaseId/assets"

# ---------------------------------------------------------------------- upload
Write-Host "==> Uploading assets..."
$current = Invoke-RestMethod -Method Get -Uri "$Api/releases/$ReleaseId/assets" -Headers $Headers
$failed  = @()

foreach ($asset in $Assets) {
    $leaf = Split-Path $asset -Leaf
    $hit  = $current | Where-Object { $_.name -eq $leaf } | Select-Object -First 1

    if ($hit -and (-not $Force)) {
        Write-Host ("    skip  {0} (already uploaded, {1:N0} bytes)" -f $leaf, $hit.size)
        continue
    }
    if ($hit -and $Force) {
        Write-Host ("    del   {0} (replacing)" -f $leaf)
        Invoke-RestMethod -Method Delete -Uri "$Api/releases/assets/$($hit.id)" -Headers $Headers | Out-Null
        Start-Sleep -Milliseconds 500
    }

    $size = (Get-Item $asset).Length
    Write-Host ("    up    {0} ({1:N0} bytes)..." -f $leaf, $size) -NoNewline
    try {
        $url = $UploadBase + "?name=" + $leaf
        $res = Invoke-RestMethod -Method Post -Uri $url -Headers $Headers -InFile $asset -ContentType "application/octet-stream" -TimeoutSec 1800
        Write-Host (" OK  id={0} size={1:N0}" -f $res.id, $res.size)
    } catch {
        Write-Host (" FAILED: " + $_.Exception.Message)
        $failed += $leaf
    }
}

# --------------------------------------------------------------------- summary
Write-Host ""
Write-Host "==> Release summary"
$final = Invoke-RestMethod -Method Get -Uri "$Api/releases/$ReleaseId" -Headers $Headers
Write-Host ("    {0}  [{1}]  draft={2}" -f $final.name, $final.tag_name, $final.draft)
foreach ($f in $final.assets) {
    Write-Host ("      - {0}  {1:N0} bytes" -f $f.name, $f.size)
}
Write-Host ("    URL: " + $final.html_url)

if ($failed.Count -gt 0) {
    Write-Host ""
    Write-Host ("    FAILED assets: " + ($failed -join ", "))
    exit 1
}
Write-Host ""
Write-Host "Done."
