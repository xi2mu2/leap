# 生成「更新清单」的 RSA-3072 签名密钥。
#
# 只跑一次。生成两样东西：
#   .release-key\manifest-key.xml   私钥（绝不入库、绝不外发、必须备份）
#   update\UpdatePublicKey.h        公钥（编进程序，用来验签）
#
# 私钥丢了就再也签不出能被老版本接受的更新清单；私钥泄露则任何人都能
# 伪造更新包。这两点都是不可逆的，所以私钥必须离线备份。
#
# 用法：powershell -NoProfile -ExecutionPolicy Bypass -File tools\gen_signing_key.ps1
#       加 -Force 覆盖已有密钥（会让所有旧版本无法验证新清单，慎用）。

param([switch]$Force)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
if (-not $root) { $root = (Get-Location).Path }

$keyDir  = Join-Path $root '.release-key'
$keyFile = Join-Path $keyDir 'manifest-key.xml'
$hdrFile = Join-Path $root 'update\UpdatePublicKey.h'

if ((Test-Path $keyFile) -and -not $Force) {
    Write-Host "私钥已存在：$keyFile"
    Write-Host "要重新生成请加 -Force（会让所有已发布版本无法验证新清单）。"
    exit 1
}

New-Item -ItemType Directory -Force -Path $keyDir | Out-Null

$rsa = [System.Security.Cryptography.RSA]::Create(3072)
$xml = $rsa.ToXmlString($true)
[System.IO.File]::WriteAllText($keyFile, $xml, (New-Object System.Text.UTF8Encoding($false)))

# 私钥文件收紧到仅当前用户可读，避免同机其他账户直接读走。
$acl = Get-Acl $keyFile
$acl.SetAccessRuleProtection($true, $false)
$rule = New-Object System.Security.AccessControl.FileSystemAccessRule(
    [System.Security.Principal.WindowsIdentity]::GetCurrent().Name,
    'FullControl', 'Allow')
$acl.AddAccessRule($rule)
Set-Acl -Path $keyFile -AclObject $acl

$params   = $rsa.ExportParameters($false)
$modulus  = [Convert]::ToBase64String($params.Modulus)   # 384 字节，大端
$exponent = [Convert]::ToBase64String($params.Exponent)  # 3 字节，大端 65537

$header = @"
#pragma once

// 由 tools/gen_signing_key.ps1 生成，不要手改。
//
// 更新清单的签名公钥（RSA-3072 / SHA-256 / PKCS#1 v1.5）。
// 私钥在 .release-key/ 下，不入库。这里只放公钥，改它等于换信任根：
// 一旦重新生成密钥，所有已发布的旧版本都无法验证新清单。

namespace leap::update {

// Base64 编码的大端字节串，与 BCrypt 的 RSAPUBLICBLOB 布局一致。
inline constexpr const char* kUpdatePublicKeyModulusB64 =
    "$modulus";
inline constexpr const char* kUpdatePublicKeyExponentB64 = "$exponent";

} // namespace leap::update
"@

[System.IO.File]::WriteAllText($hdrFile, $header, (New-Object System.Text.UTF8Encoding($false)))

Remove-Item $keyFile.Replace('.xml', '.pub.xml') -ErrorAction SilentlyContinue

Write-Host "私钥：$keyFile"
Write-Host "公钥：$hdrFile"
Write-Host "模长：$($params.Modulus.Length) 字节，指数：$([BitConverter]::ToString($params.Exponent))"
Write-Host ""
Write-Host "立刻备份私钥。丢失后无法为已发布版本签发更新。"
