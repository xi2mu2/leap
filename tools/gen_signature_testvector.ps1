# 生成验签单元测试用的已知答案向量（只跑一次，输出贴进测试文件）。
#
# 用一把一次性的测试密钥，与生产密钥无关：生产密钥永远不进仓库，
# 而测试需要"一份签名 + 对应公钥"才能离线验证验签逻辑本身没写错。
#
# 用法：powershell -NoProfile -ExecutionPolicy Bypass -File tools\gen_signature_testvector.ps1

$ErrorActionPreference = 'Stop'

$payload  = '{"version":"9.9.9"}'
$tampered = '{"version":"9.9.8"}'

$rsa = [System.Security.Cryptography.RSA]::Create(3072)
$bytes = [System.Text.Encoding]::UTF8.GetBytes($payload)
$sig = $rsa.SignData($bytes,
    [System.Security.Cryptography.HashAlgorithmName]::SHA256,
    [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)

$p = $rsa.ExportParameters($false)

"PAYLOAD    = $payload"
"TAMPERED   = $tampered"
"MODULUS_B64  = $([Convert]::ToBase64String($p.Modulus))"
"EXPONENT_B64 = $([Convert]::ToBase64String($p.Exponent))"
"SIGNATURE_B64 = $([Convert]::ToBase64String($sig))"
"SIG_LEN    = $($sig.Length)"
