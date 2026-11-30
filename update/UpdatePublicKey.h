#pragma once

// 由 tools/gen_signing_key.ps1 生成，不要手改。
//
// 更新清单的签名公钥（RSA-3072 / SHA-256 / PKCS#1 v1.5）。
// 私钥在 .release-key/ 下，不入库。这里只放公钥，改它等于换信任根：
// 一旦重新生成密钥，所有已发布的旧版本都无法验证新清单。

namespace leap::update {

// Base64 编码的大端字节串，与 BCrypt 的 RSAPUBLICBLOB 布局一致。
inline constexpr const char* kUpdatePublicKeyModulusB64 =
    "raNSGsF3jpBebMOWJJtGunpVCizwu/kr0YQzX+p9BE9oqm+ySE9UFCD4vabBXiKAV9MRyklbVslPhKtyUJtG2VjOcSmaqBOpIPCXHROdVxTnSAQ0XgKg5uPBolbD8DWnVFjHdYrjv7zXmA1AL4XbUIrvXfTh7/cHp7DcrlKLvSL6st0ohKdqj596qjjLg1tRJPedq/3CwAOUAE1xMF4HOX8n9aJLPzLCqWsyqnjTnDmOqZ/LyUH31WIhhW6CIG/XnkuQ6dlF1B4yYpKCSKwxlm4VCm58g4TgLOgUu1EbDE08bWsySW2obDDW4tNgBKnLqB+S+X0EsheNNOdvJW0Jgq18FzVMR59jtiupiLs4Jjxxg46iyBPoVQI8CYWiMnfqDdZOaoGKOhJy8lfiIE8f1vUic3IOAzR/aTWleTOgIQG9Pkjh+i6E2oVGAExf0g03QPCyReqlJr3hjTNjyg8zvb+tVrRjYxGq3FxHb/FcfFIvqCgYx5NazXgnE7TqG/h5";
inline constexpr const char* kUpdatePublicKeyExponentB64 = "AQAB";

} // namespace leap::update