# 为 latest.json 生成 detached 签名（latest.json.sig）。
#
# 签名原文是 latest.json 的**字节内容**（不做任何规范化、不重排 JSON），
# 所以生成清单与签名之间不能有任何会改动文件的操作（比如编辑器另存、
# PowerShell 重定向追加换行）。build_release.bat 里是先写文件、再对同一个
# 文件签名，顺序不能反。
#
# 用法：powershell -NoProfile -ExecutionPolicy Bypass -File tools\sign_manifest.ps1 -Path release\latest.json
#
# 输出：同目录 latest.json.sig，内容是 Base64 单行（无换行）。
#
# 为什么要 detached 签名而不是把签名塞进 JSON 里：塞进 JSON 就得先有 JSON
# 再算签名，签名又改 JSON，循环依赖；detached 签名对整份文件生效，
# 连未知字段、字段顺序都被保护住了。

param(
    [Parameter(Mandatory = $true)][string]$Path,
    [string]$KeyPath = ''
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
if (-not $root) { $root = (Get-Location).Path }
if ([string]::IsNullOrEmpty($KeyPath)) {
    $KeyPath = Join-Path $root '.release-key\manifest-key.xml'
}

if (-not (Test-Path $Path))    { throw "清单文件不存在：$Path" }
if (-not (Test-Path $KeyPath)) { throw "私钥不存在：$KeyPath（先跑 tools\gen_signing_key.ps1）" }

$rsa = [System.Security.Cryptography.RSA]::Create()
$rsa.FromXmlString([System.IO.File]::ReadAllText($KeyPath))

$bytes = [System.IO.File]::ReadAllBytes($Path)
$sig = $rsa.SignData(
    $bytes,
    [System.Security.Cryptography.HashAlgorithmName]::SHA256,
    [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)

$sigPath = "$Path.sig"
[System.IO.File]::WriteAllText($sigPath, [Convert]::ToBase64String($sig), (New-Object System.Text.UTF8Encoding($false)))

Write-Host ("签名完成：{0}（{1} 字节原文 → {2} 字节签名）" -f $sigPath, $bytes.Length, $sig.Length)
