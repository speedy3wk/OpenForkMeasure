#include "identity.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QSaveFile>
#include <QCryptographicHash>
#ifdef Q_OS_WIN
#include <QScopeGuard>
#include <aclapi.h>
#include <windows.h>
#include <string>
#include <vector>
#endif

#include <openssl/bio.h>
#include <openssl/buffer.h>
#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/params.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <array>
#include <algorithm>
#include <memory>

namespace remote
{
namespace
{

using BioPtr = std::unique_ptr<BIO, decltype(&BIO_free)>;
using KeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using KeyContextPtr = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
using CertificatePtr = std::unique_ptr<X509, decltype(&X509_free)>;
using BigNumberPtr = std::unique_ptr<BIGNUM, decltype(&BN_free)>;
using IntegerPtr = std::unique_ptr<ASN1_INTEGER, decltype(&ASN1_INTEGER_free)>;
using NamePtr = std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)>;

QByteArray bioContents(BIO* bio)
{
    char* data = nullptr;
    const auto size = BIO_get_mem_data(bio, &data);
    return size > 0 ? QByteArray(data, static_cast<qsizetype>(size)) : QByteArray{};
}

#ifdef Q_OS_WIN
bool currentUserSid(std::vector<BYTE>& buffer, PSID& sid)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    const auto closeToken = qScopeGuard([token] { CloseHandle(token); });
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || needed == 0)
        return false;
    buffer.resize(needed);
    if (!GetTokenInformation(token, TokenUser, buffer.data(), needed, &needed))
        return false;
    sid = reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid;
    return sid && IsValidSid(sid);
}

bool setWindowsOwnerOnlyAcl(const QString& path, bool isDirectory)
{
    std::vector<BYTE> sidBuffer;
    PSID userSid = nullptr;
    if (!currentUserSid(sidBuffer, userSid))
        return false;
    EXPLICIT_ACCESSW access{};
    access.grfAccessPermissions = FILE_ALL_ACCESS;
    access.grfAccessMode = SET_ACCESS;
    access.grfInheritance = isDirectory ? (OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE) : NO_INHERITANCE;
    access.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    access.Trustee.TrusteeType = TRUSTEE_IS_USER;
    access.Trustee.ptstrName = reinterpret_cast<LPWSTR>(userSid);
    PACL acl = nullptr;
    if (SetEntriesInAclW(1, &access, nullptr, &acl) != ERROR_SUCCESS || !acl)
        return false;
    const auto freeAcl = qScopeGuard([acl] { LocalFree(acl); });
    auto nativePath = QDir::toNativeSeparators(path).toStdWString();
    return SetNamedSecurityInfoW(nativePath.data(), SE_FILE_OBJECT,
                                 OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION |
                                     PROTECTED_DACL_SECURITY_INFORMATION,
                                 userSid, nullptr, acl, nullptr) == ERROR_SUCCESS;
}

bool hasWindowsOwnerOnlyAcl(const QString& path)
{
    std::vector<BYTE> sidBuffer;
    PSID userSid = nullptr;
    if (!currentUserSid(sidBuffer, userSid))
        return false;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    PSID owner = nullptr;
    PACL dacl = nullptr;
    const auto nativePath = QDir::toNativeSeparators(path).toStdWString();
    if (GetNamedSecurityInfoW(nativePath.c_str(), SE_FILE_OBJECT,
                              OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr, &dacl, nullptr,
                              &descriptor) != ERROR_SUCCESS)
        return false;
    const auto freeDescriptor = qScopeGuard([descriptor] { LocalFree(descriptor); });
    if (!owner || !IsValidSid(owner) || !EqualSid(owner, userSid))
        return false;
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    if (!GetSecurityDescriptorControl(descriptor, &control, &revision) || !(control & SE_DACL_PRESENT) ||
        !(control & SE_DACL_PROTECTED) || !dacl)
        return false;
    ACL_SIZE_INFORMATION sizeInfo{};
    if (!GetAclInformation(dacl, &sizeInfo, sizeof(sizeInfo), AclSizeInformation))
        return false;
    for (DWORD i = 0; i < sizeInfo.AceCount; ++i) {
        LPVOID acePtr = nullptr;
        if (!GetAce(dacl, i, &acePtr) || !acePtr)
            return false;
        const auto* header = reinterpret_cast<const ACE_HEADER*>(acePtr);
        if (header->AceType == ACCESS_ALLOWED_ACE_TYPE) {
            const auto* allowed = reinterpret_cast<const ACCESS_ALLOWED_ACE*>(acePtr);
            auto* aceSid = reinterpret_cast<PSID>(const_cast<DWORD*>(&allowed->SidStart));
            if (!IsValidSid(aceSid) || !EqualSid(aceSid, userSid))
                return false;
        } else if (header->AceType != ACCESS_DENIED_ACE_TYPE) {
            return false;
        }
    }
    return true;
}
#endif

bool restrictToOwner(const QString& path, bool isDirectory)
{
    const auto mode = isDirectory ? (QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)
                                  : (QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (!QFile::setPermissions(path, mode))
        return false;
#ifdef Q_OS_WIN
    return setWindowsOwnerOnlyAcl(path, isDirectory);
#else
    return true;
#endif
}

bool hasUnsafePermissions(const QFile& file, const QString& path)
{
#ifdef Q_OS_WIN
    Q_UNUSED(file);
    return !hasWindowsOwnerOnlyAcl(path);
#else
    Q_UNUSED(path);
    const auto unsafe = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                        QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
    return (file.permissions() & unsafe) != 0;
#endif
}

bool writePrivateFile(const QString& path, const QByteArray& contents)
{
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        file.write(contents) != contents.size() || !file.commit()) {
        return false;
    }
    return restrictToOwner(path, false);
}

bool createFiles(const QString& directory, QString& error)
{
    KeyContextPtr context(EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr), EVP_PKEY_CTX_free);
    unsigned int keyBits = 3072;
    OSSL_PARAM keyParameters[]{OSSL_PARAM_construct_uint(OSSL_PKEY_PARAM_RSA_BITS, &keyBits), OSSL_PARAM_END};
    if (!context || EVP_PKEY_keygen_init(context.get()) <= 0 ||
        EVP_PKEY_CTX_set_params(context.get(), keyParameters) <= 0) {
        error = QStringLiteral("Cannot initialize the RSA identity key generator.");
        return false;
    }
    EVP_PKEY* rawKey = nullptr;
    if (EVP_PKEY_keygen(context.get(), &rawKey) <= 0 || !rawKey) {
        error = QStringLiteral("Cannot generate the TLS identity key.");
        return false;
    }
    KeyPtr key(rawKey, EVP_PKEY_free);

    CertificatePtr certificate(X509_new(), X509_free);
    std::array<unsigned char, 16> serialBytes{};
    if (RAND_bytes(serialBytes.data(), static_cast<int>(serialBytes.size())) != 1) {
        error = QStringLiteral("Cannot create the TLS certificate serial number.");
        return false;
    }
    BigNumberPtr serialNumber(BN_bin2bn(serialBytes.data(), static_cast<int>(serialBytes.size()), nullptr), BN_free);
    IntegerPtr serialInteger(serialNumber ? BN_to_ASN1_INTEGER(serialNumber.get(), nullptr) : nullptr,
                             ASN1_INTEGER_free);
    if (!certificate || !serialInteger || X509_set_version(certificate.get(), 2) != 1 ||
        X509_set_serialNumber(certificate.get(), serialInteger.get()) != 1 ||
        !X509_gmtime_adj(X509_getm_notBefore(certificate.get()), 0) ||
        !X509_gmtime_adj(X509_getm_notAfter(certificate.get()), 60L * 60L * 24L * 365L * 10L) ||
        X509_set_pubkey(certificate.get(), key.get()) != 1) {
        error = QStringLiteral("Cannot initialize the self-signed TLS certificate.");
        return false;
    }

    NamePtr subject(X509_NAME_new(), X509_NAME_free);
    static constexpr unsigned char commonName[] = "OpenForkMeasure Remote";
    if (!subject || X509_NAME_add_entry_by_txt(subject.get(), "CN", MBSTRING_ASC, commonName, -1, -1, 0) != 1 ||
        X509_set_subject_name(certificate.get(), subject.get()) != 1 ||
        X509_set_issuer_name(certificate.get(), subject.get()) != 1 ||
        X509_sign(certificate.get(), key.get(), EVP_sha256()) <= 0) {
        error = QStringLiteral("Cannot sign the self-signed TLS certificate.");
        return false;
    }

    BioPtr keyBio(BIO_new(BIO_s_mem()), BIO_free);
    BioPtr certificateBio(BIO_new(BIO_s_mem()), BIO_free);
    if (!keyBio || !certificateBio ||
        PEM_write_bio_PrivateKey(keyBio.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) != 1 ||
        PEM_write_bio_X509(certificateBio.get(), certificate.get()) != 1) {
        error = QStringLiteral("Cannot encode the TLS identity.");
        return false;
    }

    auto privateKey = bioContents(keyBio.get());
    const auto publicCertificate = bioContents(certificateBio.get());
    const auto privatePath = QDir(directory).filePath(QStringLiteral("remote-identity-key.pem"));
    const auto certificatePath = QDir(directory).filePath(QStringLiteral("remote-identity-cert.pem"));
    const bool saved =
        writePrivateFile(privatePath, privateKey) && writePrivateFile(certificatePath, publicCertificate);
    if (!privateKey.isEmpty())
        OPENSSL_cleanse(privateKey.data(), static_cast<std::size_t>(privateKey.size()));
    BUF_MEM* keyBuffer = nullptr;
    if (BIO_get_mem_ptr(keyBio.get(), &keyBuffer) > 0 && keyBuffer && keyBuffer->data)
        OPENSSL_cleanse(keyBuffer->data, keyBuffer->length);
    if (!saved) {
        QFile::remove(privatePath);
        QFile::remove(certificatePath);
        error = QStringLiteral("Cannot securely save the TLS identity.");
        return false;
    }
    return true;
}

}

bool Identity::loadOrCreate(const QString& directory, QSslCertificate& certificate, QSslKey& privateKey, QString& error)
{
    QDir dir;
    if (!dir.mkpath(directory)) {
        error = QStringLiteral("Cannot create the remote identity directory.");
        return false;
    }
    if (!restrictToOwner(directory, true)) {
        error = QStringLiteral("Cannot secure the remote identity directory.");
        return false;
    }

    const auto privatePath = QDir(directory).filePath(QStringLiteral("remote-identity-key.pem"));
    const auto certificatePath = QDir(directory).filePath(QStringLiteral("remote-identity-cert.pem"));
    QFile privateFile(privatePath);
    QFile certificateFile(certificatePath);
    if (privateFile.exists() != certificateFile.exists()) {
        QFile::remove(privatePath);
        QFile::remove(certificatePath);
    }
    if (!privateFile.exists()) {
        if (!createFiles(directory, error))
            return false;
    }

    QFile keyCheck(privatePath);
    if (!keyCheck.open(QIODevice::ReadOnly) || hasUnsafePermissions(keyCheck, privatePath)) {
        error = QStringLiteral("The saved TLS private key has unsafe permissions.");
        return false;
    }
    auto keyPem = keyCheck.readAll();
    keyCheck.close();
    if (!certificateFile.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("Cannot read the saved TLS certificate.");
        return false;
    }
    const auto certificatePem = certificateFile.readAll();
    certificateFile.close();

    certificate = QSslCertificate(certificatePem, QSsl::Pem);
    privateKey = QSslKey(keyPem, QSsl::Rsa, QSsl::Pem, QSsl::PrivateKey);
    if (!keyPem.isEmpty())
        OPENSSL_cleanse(keyPem.data(), static_cast<std::size_t>(keyPem.size()));
    if (certificate.isNull() || privateKey.isNull()) {
        error = QStringLiteral("The saved TLS identity is invalid.");
        return false;
    }
    return true;
}

bool Identity::hasOwnerOnlyPermissions(const QString& path)
{
    QFile file(path);
    if (!file.exists())
        return false;
    return !hasUnsafePermissions(file, path);
}

QString Identity::fingerprint(const QSslCertificate& certificate)
{
    if (certificate.isNull())
        return {};
    return QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex());
}

bool Identity::matchesFingerprint(const QSslCertificate& certificate, const QByteArray& fingerprint)
{
    const auto actual = certificate.isNull() ? QByteArray{} : certificate.digest(QCryptographicHash::Sha256);
    return actual.size() == fingerprint.size() && !actual.isEmpty() &&
           CRYPTO_memcmp(actual.constData(), fingerprint.constData(), static_cast<std::size_t>(actual.size())) == 0;
}

QString Identity::createPairingCode(const QSslCertificate& certificate)
{
    if (certificate.isNull())
        return {};
    QByteArray secret(32, Qt::Uninitialized);
    if (RAND_bytes(reinterpret_cast<unsigned char*>(secret.data()), static_cast<int>(secret.size())) != 1)
        return {};
    return fingerprint(certificate) + QLatin1Char('.') +
           QString::fromLatin1(secret.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

bool Identity::parsePairingCode(const QString& code, PairingCode& pairing)
{
    const auto separator = code.indexOf(QLatin1Char('.'));
    if (separator != 64 || code.indexOf(QLatin1Char('.'), separator + 1) >= 0)
        return false;
    const auto fingerprint = code.left(separator).toLatin1();
    const auto encodedSecret = code.mid(separator + 1).toLatin1();
    const auto secret = QByteArray::fromBase64(encodedSecret, QByteArray::Base64UrlEncoding);
    const bool invalidFingerprint = std::any_of(fingerprint.cbegin(), fingerprint.cend(), [](char c) {
        return !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    });
    if (fingerprint.size() != 64 || secret.size() != 32 ||
        secret.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) != encodedSecret ||
        invalidFingerprint)
        return false;
    pairing.fingerprint = QByteArray::fromHex(fingerprint);
    pairing.secret = secret;
    return pairing.fingerprint.size() == 32;
}

bool Identity::readPrivateFile(const QString& directory, const QString& name, QByteArray& contents, bool& exists,
                               QString& error)
{
    const auto path = QDir(directory).filePath(name);
    const QFileInfo info(path);
    exists = info.exists() || info.isSymLink();
    contents.clear();
    if (!exists)
        return true;
    QFile file(path);
    if (info.isSymLink() || !info.isFile() || info.size() > 16384 || !file.open(QIODevice::ReadOnly) ||
        hasUnsafePermissions(file, path)) {
        error = QStringLiteral("Saved remote credentials are inaccessible or have unsafe permissions.");
        return false;
    }
    contents = file.readAll();
    return true;
}

bool Identity::savePrivateFile(const QString& directory, const QString& name, const QByteArray& contents,
                               QString& error)
{
    if (!QDir().mkpath(directory) || !restrictToOwner(directory, true) ||
        QFileInfo(QDir(directory).filePath(name)).isSymLink() ||
        !writePrivateFile(QDir(directory).filePath(name), contents)) {
        error = QStringLiteral("Cannot securely save remote credentials.");
        return false;
    }
    return true;
}

bool Identity::loadOrCreatePairingCode(const QString& directory, const QSslCertificate& certificate, QString& code,
                                       QString& error)
{
    QByteArray contents;
    bool exists = false;
    if (!readPrivateFile(directory, QStringLiteral("server-pairing"), contents, exists, error))
        return false;
    if (!exists)
        return rotatePairingCode(directory, certificate, code, error);
    code = QString::fromLatin1(contents);
    PairingCode pairing;
    if (!parsePairingCode(code, pairing) || !matchesFingerprint(certificate, pairing.fingerprint)) {
        code.clear();
        error =
            QStringLiteral("Saved pairing credentials do not match the TLS identity; explicit re-pairing is required.");
        return false;
    }
    return true;
}

bool Identity::rotatePairingCode(const QString& directory, const QSslCertificate& certificate, QString& code,
                                 QString& error)
{
    const auto replacement = createPairingCode(certificate);
    PairingCode pairing;
    if (!parsePairingCode(replacement, pairing) ||
        !savePrivateFile(directory, QStringLiteral("server-pairing"), replacement.toLatin1(), error))
        return false;
    code = replacement;
    return true;
}

}
