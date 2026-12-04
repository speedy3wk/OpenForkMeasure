#ifndef REMOTE_IDENTITY_H
#define REMOTE_IDENTITY_H

#include <QSslCertificate>
#include <QSslKey>

namespace remote
{

struct PairingCode {
    QByteArray fingerprint;
    QByteArray secret;
};

class Identity
{
public:
    static bool loadOrCreate(const QString& directory, QSslCertificate& certificate, QSslKey& privateKey,
                             QString& error);
    static bool hasOwnerOnlyPermissions(const QString& path);
    static QString fingerprint(const QSslCertificate& certificate);
    static bool matchesFingerprint(const QSslCertificate& certificate, const QByteArray& fingerprint);
    static QString createPairingCode(const QSslCertificate& certificate);
    static bool parsePairingCode(const QString& code, PairingCode& pairing);
    static bool readPrivateFile(const QString& directory, const QString& name, QByteArray& contents, bool& exists,
                                QString& error);
    static bool savePrivateFile(const QString& directory, const QString& name, const QByteArray& contents,
                                QString& error);
    static bool loadOrCreatePairingCode(const QString& directory, const QSslCertificate& certificate, QString& code,
                                        QString& error);
    static bool rotatePairingCode(const QString& directory, const QSslCertificate& certificate, QString& code,
                                  QString& error);
};

}

#endif
