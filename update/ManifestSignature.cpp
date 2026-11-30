#include "update/ManifestSignature.h"

#include "update/UpdatePublicKey.h"

#include <QCryptographicHash>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <bcrypt.h>
#endif

namespace leap::update {
namespace {

// CNG 里 RSA 公钥的二进制布局是固定结构头 + 两个大端整数。
// 结构体和魔术常量在 bcrypt.h 里都有，但值是 ABI 的一部分，写死在这里
// 反而更容易看出字节顺序（指数在前、模数在后）。
constexpr ULONG kRsaPublicMagic = 0x31415352UL; // 'RSA1'

// 把结构头与序列化后的密钥拼成 BCryptImportKeyPair 要的 RSAPUBLICBLOB。
QByteArray buildRsaPublicBlob(const QByteArray& modulus, const QByteArray& exponent) {
    BCRYPT_RSAKEY_BLOB header{};
    header.Magic = kRsaPublicMagic;
    header.BitLength = static_cast<ULONG>(modulus.size() * 8);
    header.cbPublicExp = static_cast<ULONG>(exponent.size());
    header.cbModulus = static_cast<ULONG>(modulus.size());
    header.cbPrime1 = 0;
    header.cbPrime2 = 0;

    QByteArray blob;
    blob.reserve(static_cast<int>(sizeof(header)) + exponent.size() + modulus.size());
    blob.append(reinterpret_cast<const char*>(&header), sizeof(header));
    blob.append(exponent);
    blob.append(modulus);
    return blob;
}

#ifdef Q_OS_WIN

QString describeStatusImpl(LONG status) {
    switch (static_cast<ULONG>(status)) {
    case 0UL:
        return QStringLiteral("成功");
    case 0xC000A000UL: // STATUS_INVALID_SIGNATURE
        return QStringLiteral("签名与清单内容不匹配（清单被改动，或不是用官方私钥签的）");
    case 0xC000000DUL: // STATUS_INVALID_PARAMETER
        return QStringLiteral("签名参数非法（长度或格式不对）");
    case 0xC0000184UL: // STATUS_INVALID_INFO_CLASS
        return QStringLiteral("签名格式不受支持");
    case 0xC00000BBUL: // STATUS_NOT_SUPPORTED
        return QStringLiteral("当前系统不支持该签名算法");
    default:
        break;
    }
    return QStringLiteral("验签失败（NTSTATUS 0x%1）")
        .arg(static_cast<ULONG>(status), 8, 16, QLatin1Char('0'));
}

#endif

} // namespace

QString describeNtStatus(long status) {
#ifdef Q_OS_WIN
    return describeStatusImpl(status);
#else
    return QStringLiteral("验签需要 Windows CNG（NTSTATUS 0x%1）")
        .arg(static_cast<unsigned long>(status), 8, 16, QLatin1Char('0'));
#endif
}

SignatureVerdict verifyWithPublicKey(const QByteArray& payload,
                                     const QByteArray& signature,
                                     const QByteArray& modulus,
                                     const QByteArray& exponent) {
#ifndef Q_OS_WIN
    return {false, QStringLiteral("当前平台不支持清单验签。")};
#else
    if (payload.isEmpty()) {
        return {false, QStringLiteral("清单内容为空，无法验签。")};
    }
    if (signature.isEmpty()) {
        return {false, QStringLiteral("缺少签名，拒绝使用未签名清单。")};
    }
    if (modulus.isEmpty() || exponent.isEmpty()) {
        return {false, QStringLiteral("内置公钥为空，无法验签。")};
    }

    const QByteArray blob = buildRsaPublicBlob(modulus, exponent);

    BCRYPT_ALG_HANDLE alg = nullptr;
    NTSTATUS status = BCryptOpenAlgorithmProvider(&alg, BCRYPT_RSA_ALGORITHM, nullptr, 0);
    if (status < 0) {
        return {false, describeStatusImpl(status)};
    }

    BCRYPT_KEY_HANDLE key = nullptr;
    status = BCryptImportKeyPair(alg, nullptr, BCRYPT_RSAPUBLIC_BLOB, &key,
                                 reinterpret_cast<PUCHAR>(const_cast<char*>(blob.constData())),
                                 static_cast<ULONG>(blob.size()), 0);
    if (status < 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return {false, describeStatusImpl(status)};
    }

    // 先把清单的 SHA-256 算出来，再让 CNG 只做"验证这个哈希的 RSA 签名"。
    // 不让 CNG 自己算哈希，是为了让待验内容与解析用的字节完全一致
    // （一旦中间多一次编码转换，签名就对不上了）。
    const QByteArray digest = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);

    BCRYPT_PKCS1_PADDING_INFO padding{};
    padding.pszAlgId = BCRYPT_SHA256_ALGORITHM;

    status = BCryptVerifySignature(
        key,
        &padding,
        reinterpret_cast<PUCHAR>(const_cast<char*>(digest.constData())),
        static_cast<ULONG>(digest.size()),
        reinterpret_cast<PUCHAR>(const_cast<char*>(signature.constData())),
        static_cast<ULONG>(signature.size()),
        BCRYPT_PAD_PKCS1);

    BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(alg, 0);

    if (status < 0) {
        return {false, describeStatusImpl(status)};
    }
    return {true, QStringLiteral("签名有效")};
#endif
}

SignatureVerdict verifyManifestSignature(const QByteArray& payload,
                                         const QByteArray& signatureBase64) {
    // .sig 文件里可能带行尾换行（编辑器、git 的 autocrlf 都可能加），
    // 直接丢给解码器会让它把换行当非法字符，所以先剥干净。
    QByteArray cleaned;
    cleaned.reserve(signatureBase64.size());
    for (const char ch : signatureBase64) {
        if (ch == '\n' || ch == '\r' || ch == ' ' || ch == '\t') {
            continue;
        }
        cleaned.append(ch);
    }

    const QByteArray::FromBase64Result decoded =
        QByteArray::fromBase64Encoding(cleaned, QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) {
        return {false, QStringLiteral("签名字段不是合法的 Base64。")};
    }

    const QByteArray modulus =
        QByteArray::fromBase64(QByteArray(kUpdatePublicKeyModulusB64));
    const QByteArray exponent =
        QByteArray::fromBase64(QByteArray(kUpdatePublicKeyExponentB64));

    return verifyWithPublicKey(payload, decoded.decoded, modulus, exponent);
}

} // namespace leap::update
