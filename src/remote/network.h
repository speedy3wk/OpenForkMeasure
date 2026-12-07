/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#ifndef REMOTE_NETWORK_H
#define REMOTE_NETWORK_H

#include <QObject>
#include <QtNetwork>

#include <QDebug>

namespace remote
{

inline constexpr int PROTOCOL_VERSION = 2;

class TCPReceiver;

class Network : public QObject
{
    Q_OBJECT

public:
    explicit Network(QObject* parent = nullptr);
    ~Network();
    static const int DEFAULT_PORT = 49007;
    static const QString MULTICAST_IP;
    static const QHostAddress MULTICAST_ADDRESS;

    typedef const std::function<void(const QByteArray&)> responseCallback;
    typedef const std::function<void()> errorCallback;
    typedef std::function<TCPReceiver*(void)> createTCPReceiver;
    typedef std::function<QByteArray(const QHostAddress&&, const QByteArray&&)> tcpCallback;
    typedef std::tuple<const std::shared_ptr<QObject>, responseCallback, errorCallback> responseErrorCallbacks;

    quint16 port() const noexcept;
    void setTcpCallback(tcpCallback callback) noexcept;
    void setTcpReceiver(createTCPReceiver receiverCreator) noexcept;
    bool configureServer(const QSslCertificate& certificate, const QSslKey& key, const QByteArray& secret,
                         quint16 port = DEFAULT_PORT,
                         const QHostAddress& listenAddress = QHostAddress(QHostAddress::AnyIPv4));
    bool replaceServerSecret(const QByteArray& secret);
    void setPeerCredentials(const QByteArray& fingerprint, const QByteArray& secret);
    QString lastError() const;

public slots:
    bool startTCPServer();
    void stopTCPServer();

    bool bindUDP();
    void joinMulticast();
    void unbindUDP();

    bool sendUDP(const QByteArray& data, const QString& host = QString(), quint16 port = DEFAULT_PORT) const noexcept;
    void sendTCP(const QByteArray& data, const QString host, quint16 port,
                 remote::Network::responseErrorCallbacks callbacks);

    void readUDP() noexcept;

signals:
    void datagramReceived(QHostAddress senderAddress, int senderPort, const QByteArray&);

protected slots:
    void newTCPConnection();

private:
    QUdpSocket* m_udpSocket;
    QSslServer* m_tcpServer;
    tcpCallback m_tcpCallback;
    QSslCertificate m_certificate;
    QSslKey m_privateKey;
    QByteArray m_serverSecret;
    QByteArray m_peerFingerprint;
    QByteArray m_peerSecret;
    quint16 m_listenPort = DEFAULT_PORT;
    QHostAddress m_listenAddress{QHostAddress::AnyIPv4};
    QString m_error;
    int m_inFlight = 0;
    int m_handshakes = 0;
};

} // namespace remote

#endif // REMOTE_NETWORK_H
