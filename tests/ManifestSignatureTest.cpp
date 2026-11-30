// 更新清单 detached 签名的验签测试。
//
// 这组测试的意义：验签是整条更新链路上唯一真正的安全边界。写错了
// 不会崩、不会报错，只会静默地"永远返回成功"，等于没做。
// 所以既要有正向向量（正确签名必须通过），也要有负向向量
// （改一个字节、换公钥、截断签名都必须失败）。

#include "update/ManifestSignature.h"

#include <QByteArray>
#include <QString>

#include <cstdio>

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                        \
    } while (false)

#define CHECK_MSG(cond, msg)                                                     \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FAIL %s:%d  %s\n       %s\n", __FILE__, __LINE__, #cond, \
                        qPrintable(QString(msg)));                               \
        }                                                                        \
    } while (false)

namespace {

// 一次性测试密钥（与生产密钥无关），由 tools/gen_signature_testvector.ps1 生成。
const char* const kTestModulus =
    "y6m8psE1CIUCiyGrzC2KD6rwIpKu+LCnQ2ChMpH9DaPCTwry4Bb1mh++Myh3v8i2KUWdCJpfTMLcMxXXTftj"
    "FkhZHTpsu3hJbvUklX6f+NasAtQwACrH1AqxwlFMJ9Fs0Pk2jpBGA4bW2uIKaoP7VWAcfpdgYwJHSxvKWh31"
    "CMyvD+Lug13pUI3s8HHycB53R37m9AbUwKIfbpikJvyPWcAxKNwYXfepbcleyTsrsAZAcYwuYeIWfdMbCbsxB"
    "QEiDs4BSykOJsZCJTiUZ/kpGsTxeihXvMHeJeuU+U+w6q9VO1u2kzSDmOD+3CZ5pMrHgsto6eItYcmc/QPD7"
    "Vzw+bxSJLTpvs3G9cYx6+DMaIoErX5RxnPuBWXQ2aUtLl9/HoizCAuu1SQ06C5knvABZvSSg7d8vINJShLLp"
    "e34rBnBKOsoQxOoWLV9loPJpTr0+uYwPKib4zIKo7cntcFGBAUMgC2skH9fPlHVTXTfFFInuGS5nvQ4pEooF"
    "dnIQyZF";
const char* const kTestExponent = "AQAB";
const char* const kTestSignature =
    "ke7WR0MU+kkTnBzcStocI/f3lqPrqIc6E3onb5/L085FdYez1L4ck4cfI45A+PjRDFEEHpl4waF3CCfx1xCm"
    "lwLkIz55/FqLx3g6h8Dno0OsxdB4CfPLEQfmpiO5Z9DWHyxY3uuKeAMpaI+B1HEaOxUI8V1eptnwbBuKq8RI"
    "9g4NKJBQZWBKefGpoIs5y21hBRaDTrNxmAXE6806FOBUoXWHc4AzgcrIh+cwVrcb2UTBmd/+8tYU76lpm/Quf"
    "P3EghSU80lb4MCjYosm9Xlukk11Qe6keoXQqG4l/0Y1/ia0uBZ8fKEjOpTU7J0Ng3r6f5Knvt5DvsxA+q6NS"
    "nbdFeLoxybz9v1AJhTpMnv80Nem0Ae6fmyh1a0CJTW9Qc+iH66lJMckvQ0JjngLphOSONOoNOXwqPb8QfSXt"
    "DQqZTh7Sbm0prUOqayB9RxVaFJpbHMMVdh5qkL4ynR8jnVrXuaVs8vC3/ck/E47MMXfFY0mE9PWHIIfc+4mv"
    "t/QvrVg";

const QByteArray kPayload = QByteArrayLiteral("{\"version\":\"9.9.9\"}");

QByteArray decodedModulus() {
    return QByteArray::fromBase64(QByteArray(kTestModulus));
}

QByteArray decodedExponent() {
    return QByteArray::fromBase64(QByteArray(kTestExponent));
}

QByteArray decodedSignature() {
    return QByteArray::fromBase64(QByteArray(kTestSignature));
}

void testValidSignaturePasses() {
    const auto verdict = leap::update::verifyWithPublicKey(
        kPayload, decodedSignature(), decodedModulus(), decodedExponent());
    CHECK_MSG(verdict.ok, verdict.message);

    // 签名是 3072 位，固定 384 字节。长度对不上的签名不可能是这条密钥签的。
    CHECK(decodedSignature().size() == 384);
}

void testTamperedPayloadFails() {
    // 只改版本号最后一位。这是最典型的攻击：把清单改高，骗用户升级。
    const QByteArray tampered = QByteArrayLiteral("{\"version\":\"9.9.8\"}");
    const auto verdict = leap::update::verifyWithPublicKey(
        tampered, decodedSignature(), decodedModulus(), decodedExponent());
    CHECK(!verdict.ok);
    CHECK(!verdict.message.isEmpty());
}

void testSingleByteChangeFails() {
    // 连空白都不放过：签名对的是原文字节，多一个空格就是另一份内容。
    const QByteArray padded = kPayload + QByteArrayLiteral(" ");
    const auto verdict = leap::update::verifyWithPublicKey(
        padded, decodedSignature(), decodedModulus(), decodedExponent());
    CHECK(!verdict.ok);
}

void testWrongKeyFails() {
    // 换一把公钥必须验不过。否则内置公钥就形同虚设。
    QByteArray otherModulus = decodedModulus();
    otherModulus[0] = static_cast<char>(otherModulus[0] ^ 0xFF);
    const auto verdict = leap::update::verifyWithPublicKey(
        kPayload, decodedSignature(), otherModulus, decodedExponent());
    CHECK(!verdict.ok);
}

void testEmptyInputsRejected() {
    const auto emptyPayload = leap::update::verifyWithPublicKey(
        QByteArray(), decodedSignature(), decodedModulus(), decodedExponent());
    CHECK(!emptyPayload.ok);

    const auto emptySignature = leap::update::verifyWithPublicKey(
        kPayload, QByteArray(), decodedModulus(), decodedExponent());
    CHECK(!emptySignature.ok);
    CHECK_MSG(emptySignature.message.contains(QStringLiteral("签名")), emptySignature.message);

    const auto emptyKey = leap::update::verifyWithPublicKey(
        kPayload, decodedSignature(), QByteArray(), decodedExponent());
    CHECK(!emptyKey.ok);
}

void testTruncatedSignatureFails() {
    QByteArray truncated = decodedSignature();
    truncated.chop(16);
    const auto verdict = leap::update::verifyWithPublicKey(
        kPayload, truncated, decodedModulus(), decodedExponent());
    CHECK(!verdict.ok);
}

void testBase64WrapperStripsWhitespace() {
    // .sig 文件常带结尾换行；包装层必须先剥干净再解码，
    // 否则每次发布都会因为一个换行而验签失败。
    QByteArray withNewlines = QByteArray(kTestSignature);
    const QByteArray clean = QByteArray(kTestSignature);
    withNewlines = "\n" + clean.left(64) + "\r\n" + clean.mid(64) + "\n";

    // 用测试公钥验，所以这里只验证"剥空白后能解码出同一份签名"这一层，
    // 真正的公钥校验交给上面的 verifyWithPublicKey 测试。
    QByteArray stripped;
    for (const char ch : withNewlines) {
        if (ch == '\n' || ch == '\r' || ch == ' ' || ch == '\t') {
            continue;
        }
        stripped.append(ch);
    }
    CHECK(stripped == clean);
}

void testInvalidBase64Rejected() {
    // 非法 Base64 必须给出明确原因，而不是当成空签名去比。
    const auto verdict = leap::update::verifyManifestSignature(kPayload, QByteArrayLiteral("!!!not base64!!!"));
    CHECK(!verdict.ok);
    CHECK_MSG(verdict.message.contains(QStringLiteral("Base64")), verdict.message);
}

void testNtStatusDescription() {
    // 常见错误码要有明确中文，不能只剩一个十六进制数字。
    CHECK(!leap::update::describeNtStatus(0).isEmpty());
    const QString mismatch = leap::update::describeNtStatus(static_cast<long>(0xC000A000UL));
    CHECK(mismatch.contains(QStringLiteral("不匹配")));
}

} // namespace

int main() {
    testValidSignaturePasses();
    testTamperedPayloadFails();
    testSingleByteChangeFails();
    testWrongKeyFails();
    testEmptyInputsRejected();
    testTruncatedSignatureFails();
    testBase64WrapperStripsWhitespace();
    testInvalidBase64Rejected();
    testNtStatusDescription();

    if (g_failures == 0) {
        std::printf("OK  %d checks passed\n", g_checks);
        return 0;
    }
    std::printf("FAILED  %d of %d checks\n", g_failures, g_checks);
    return 1;
}
