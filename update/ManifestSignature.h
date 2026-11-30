#pragma once

#include <QByteArray>
#include <QString>

namespace leap::update {

// 更新清单的 detached 签名校验（RSA-3072 / SHA-256 / PKCS#1 v1.5）。
//
// 为什么要验签：检查更新和下载更新都走公网 HTTP，任何能篡改这条链路的人
// （代理、DNS 投毒、被劫持的镜像）都可以塞一份写着更高版本号的清单，
// 把用户引到一个自己控制的安装包上。清单不签名，等于把所有人的更新通道
// 交给网络中间人。签名用的是编译进程序的公钥，攻击者改不了。
//
// 用 Windows 自带 BCrypt 而不是自带加密库：RSA 验签是最容易写错密码学
// 细节的地方（填充、字节序、长度校验），CNG 的实现在系统里、经过长期
// 审计，比自己糊一份大数运算安全得多，也不用引第三方依赖。
struct SignatureVerdict {
    bool ok = false;
    QString message;   // ok=false 时给出人类可读原因
};

// payload 是 latest.json 的原始字节，signatureBase64 是 .sig 文件的全部内容
// （允许带空白与换行，会先剥掉）。公钥固定用 update/UpdatePublicKey.h 里
// 编译进去的那一把。
SignatureVerdict verifyManifestSignature(const QByteArray& payload,
                                         const QByteArray& signatureBase64);

// 同上，但显式传入公钥。测试用它跑已知答案向量，生产代码用上一版。
// modulus / exponent 都是大端无符号字节串。
SignatureVerdict verifyWithPublicKey(const QByteArray& payload,
                                     const QByteArray& signature,
                                     const QByteArray& modulus,
                                     const QByteArray& exponent);

// 把 BCrypt 的 NTSTATUS 翻成可读文字，日志与界面都用它。
QString describeNtStatus(long status);

} // namespace leap::update
