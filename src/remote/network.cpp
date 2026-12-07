#include "network.h"
#include "identity.h"
#include "tcpreceiver.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <QUuid>
#include <openssl/crypto.h>
#include <utility>

namespace remote
{
namespace
{
constexpr int MAX_CONNECTIONS = 32;

bool secretMatches(const QByteArray& left, const QByteArray& right)
{
    return left.size() == 32 && right.size() == 32 && CRYPTO_memcmp(left.constData(), right.constData(), 32) == 0;
}

QByteArray frame(const QJsonObject& object)
{
    const auto body = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (body.isEmpty() || body.size() > TCPReceiver::MAX_FRAME_SIZE)
        return {};
    const auto header = TCPReceiver::makeHeader(body);
    return QByteArray(header.data(), header.size()) + body;
}
}

const QString Network::MULTICAST_IP = "239.255.42.42";
const QHostAddress Network::MULTICAST_ADDRESS = QHostAddress{Network::MULTICAST_IP};

Network::Network(QObject* parent) : QObject(parent), m_udpSocket(new QUdpSocket(this)), m_tcpServer(nullptr)
{
    connect(m_udpSocket, &QUdpSocket::readyRead, this, &Network::readUDP);
    qRegisterMetaType<QHostAddress>("QHostAddress");
    qRegisterMetaType<remote::Network::responseErrorCallbacks>("remote::Network::responseErrorCallbacks");
}

Network::~Network()
{
    unbindUDP();
    stopTCPServer();
}

void Network::setTcpCallback(tcpCallback callback) noexcept
{
    m_tcpCallback = std::move(callback);
}

bool Network::configureServer(const QSslCertificate& certificate, const QSslKey& key, const QByteArray& secret,
                              quint16 port, const QHostAddress& listenAddress)
{
    if (certificate.isNull() || key.isNull() || secret.size() != 32 || !QSslSocket::supportsSsl()) {
        m_error = tr("TLS identity or pairing secret is unavailable.");
        return false;
    }
    m_certificate = certificate;
    m_privateKey = key;
    m_serverSecret = secret;
    m_listenPort = port;
    m_listenAddress =
        port == 0 && listenAddress == QHostAddress(QHostAddress::AnyIPv4) ? QHostAddress::LocalHost : listenAddress;
    return true;
}

bool Network::replaceServerSecret(const QByteArray& secret)
{
    if (secret.size() != 32)
        return false;
    m_serverSecret = secret;
    if (m_tcpServer) {
        const auto sockets = m_tcpServer->findChildren<QSslSocket*>();
        for (auto* socket : sockets)
            socket->abort();
    }
    return true;
}

void Network::setPeerCredentials(const QByteArray& fingerprint, const QByteArray& secret)
{
    m_peerFingerprint = fingerprint;
    m_peerSecret = secret;
}

QString Network::lastError() const
{
    return m_error;
}
quint16 Network::port() const noexcept
{
    return m_tcpServer && m_tcpServer->isListening() ? m_tcpServer->serverPort() : m_listenPort;
}

bool Network::startTCPServer()
{
    stopTCPServer();
    if (m_certificate.isNull() || m_privateKey.isNull() || m_serverSecret.size() != 32 || !QSslSocket::supportsSsl()) {
        m_error = tr("TLS is not configured.");
        return false;
    }
    if (!m_tcpServer) {
        m_tcpServer = new QSslServer(this);
        m_tcpServer->setHandshakeTimeout(10000);
        m_tcpServer->setMaxPendingConnections(MAX_CONNECTIONS);
        connect(m_tcpServer, &QTcpServer::pendingConnectionAvailable, this, &Network::newTCPConnection);
        connect(m_tcpServer, &QSslServer::startedEncryptionHandshake, this, [this](QSslSocket* socket) {
            socket->setReadBufferSize(TCPReceiver::MAX_FRAME_SIZE + 4);
            if (m_handshakes + m_inFlight >= MAX_CONNECTIONS) {
                socket->abort();
                return;
            }
            ++m_handshakes;
            auto counted = std::make_shared<bool>(true);
            auto release = [this, counted]() {
                if (std::exchange(*counted, false))
                    --m_handshakes;
            };
            connect(socket, &QSslSocket::encrypted, this, release);
            connect(socket, &QObject::destroyed, this, release);
        });
    }
    auto configuration = QSslConfiguration::defaultConfiguration();
    configuration.setProtocol(QSsl::TlsV1_2OrLater);
    configuration.setLocalCertificate(m_certificate);
    configuration.setPrivateKey(m_privateKey);
    configuration.setPeerVerifyMode(QSslSocket::VerifyNone);
    m_tcpServer->setSslConfiguration(configuration);
    if (!m_tcpServer->listen(m_listenAddress, m_listenPort)) {
        m_error = m_tcpServer->errorString();
        return false;
    }
    m_error.clear();
    return true;
}

void Network::stopTCPServer()
{
    if (!m_tcpServer)
        return;
    m_tcpServer->close();
    const auto sockets = m_tcpServer->findChildren<QSslSocket*>();
    for (auto* socket : sockets)
        socket->abort();
}

bool Network::bindUDP()
{
    if (!m_udpSocket->bind(QHostAddress::AnyIPv4, DEFAULT_PORT,
                           QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        m_error = m_udpSocket->errorString();
        return false;
    }
    joinMulticast();
    return true;
}

void Network::joinMulticast()
{
    m_udpSocket->joinMulticastGroup(MULTICAST_ADDRESS);
}
void Network::unbindUDP()
{
    m_udpSocket->close();
}
void Network::readUDP() noexcept
{
    while (m_udpSocket->hasPendingDatagrams()) {
        const auto datagram = m_udpSocket->receiveDatagram(4096);
        emit datagramReceived(datagram.senderAddress(), datagram.senderPort(), datagram.data());
    }
}

bool Network::sendUDP(const QByteArray& data, const QString& host, quint16 port) const noexcept
{
    if (data.size() > 4096)
        return false;
    const QHostAddress destination = host.isEmpty() ? QHostAddress(QHostAddress::Broadcast) : QHostAddress(host);
    return m_udpSocket->writeDatagram(data, destination, port) == data.size();
}

void Network::newTCPConnection()
{
    while (m_tcpServer && m_tcpServer->hasPendingConnections()) {
        auto* socket = qobject_cast<QSslSocket*>(m_tcpServer->nextPendingConnection());
        if (!socket)
            continue;
        if (m_inFlight >= MAX_CONNECTIONS) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        ++m_inFlight;
        connect(socket, &QObject::destroyed, this, [this]() { --m_inFlight; });
        connect(socket, &QSslSocket::disconnected, socket, &QObject::deleteLater);
        auto* receiver = new TCPReceiver(socket);
        connect(receiver, &TCPReceiver::timeOut, socket, &QSslSocket::abort);
        connect(receiver, &TCPReceiver::frameError, socket, &QSslSocket::abort);
        connect(receiver, &TCPReceiver::readyRead, socket, [this, socket, receiver]() {
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(receiver->data(), &error);
            const auto envelope = document.object();
            const auto secret =
                QByteArray::fromBase64(envelope.value("secret").toString().toLatin1(), QByteArray::Base64UrlEncoding);
            const auto id = envelope.value("id").toString();
            if (error.error != QJsonParseError::NoError || !document.isObject() ||
                !secretMatches(secret, m_serverSecret) || id.size() > 64 || QUuid(id).isNull() ||
                !envelope.value("request").isObject() || !m_tcpCallback) {
                socket->abort();
                return;
            }
            const auto request = QJsonDocument(envelope.value("request").toObject()).toJson(QJsonDocument::Compact);
            const auto response = m_tcpCallback(QHostAddress(socket->peerAddress()), QByteArray(request));
            const auto parsed = QJsonDocument::fromJson(response, &error);
            if (error.error != QJsonParseError::NoError || !parsed.isObject()) {
                socket->abort();
                return;
            }
            const auto output = frame({{"id", id}, {"response", parsed.object()}});
            if (output.isEmpty()) {
                socket->abort();
                return;
            }
            socket->write(output);
            socket->disconnectFromHost();
        });
        if (socket->bytesAvailable() > 0)
            receiver->socketReadyRead();
    }
}

void Network::sendTCP(const QByteArray& data, const QString host, quint16 port, responseErrorCallbacks callbacks)
{
    const auto context = std::get<0>(callbacks);
    const auto success = std::get<1>(callbacks);
    const auto failure = std::get<2>(callbacks);
    const auto request = QJsonDocument::fromJson(data);
    if (!context || !request.isObject() || m_peerFingerprint.size() != 32 || m_peerSecret.size() != 32 ||
        m_inFlight >= MAX_CONNECTIONS || !QSslSocket::supportsSsl()) {
        if (context && failure)
            QMetaObject::invokeMethod(context.get(), failure, Qt::QueuedConnection);
        return;
    }
    const auto pin = m_peerFingerprint;
    const auto secret = m_peerSecret;
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto* socket = new QSslSocket(this);
    socket->setReadBufferSize(TCPReceiver::MAX_FRAME_SIZE + 4);
    ++m_inFlight;
    auto completed = std::make_shared<bool>(false);
    auto fail = [context, failure, completed]() {
        if (!std::exchange(*completed, true) && context && failure)
            QMetaObject::invokeMethod(context.get(), failure, Qt::QueuedConnection);
    };
    connect(socket, &QObject::destroyed, this, [this]() { --m_inFlight; });
    connect(socket, &QSslSocket::disconnected, socket, [socket, fail]() {
        fail();
        socket->deleteLater();
    });
    connect(socket, &QSslSocket::errorOccurred, socket, [socket, fail](auto) {
        fail();
        socket->abort();
        socket->deleteLater();
    });
    auto* deadline = new QTimer(socket);
    deadline->setSingleShot(true);
    deadline->setInterval(10000);
    connect(deadline, &QTimer::timeout, socket, [socket, fail]() {
        fail();
        socket->abort();
        socket->deleteLater();
    });
    deadline->start();
    auto* receiver = new TCPReceiver(socket);
    connect(receiver, &TCPReceiver::frameError, socket, [socket, fail]() {
        fail();
        socket->abort();
        socket->deleteLater();
    });
    connect(receiver, &TCPReceiver::readyRead, socket, [socket, receiver, id, context, success, fail, completed]() {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(receiver->data(), &error);
        const auto envelope = document.object();
        if (error.error != QJsonParseError::NoError || !document.isObject() || envelope.value("id").toString() != id ||
            !envelope.value("response").isObject()) {
            fail();
        } else if (!std::exchange(*completed, true) && context && success) {
            const auto response = QJsonDocument(envelope.value("response").toObject()).toJson(QJsonDocument::Compact);
            QMetaObject::invokeMethod(
                context.get(), [success, response]() { success(response); }, Qt::QueuedConnection);
        }
        socket->disconnectFromHost();
    });
    connect(socket, &QSslSocket::encrypted, socket, [socket, request, secret, pin, id, fail]() {
        if (!Identity::matchesFingerprint(socket->peerCertificate(), pin)) {
            fail();
            socket->abort();
            socket->deleteLater();
            return;
        }
        const auto output = frame({{"id", id},
                                   {"secret", QString::fromLatin1(secret.toBase64(QByteArray::Base64UrlEncoding |
                                                                                  QByteArray::OmitTrailingEquals))},
                                   {"request", request.object()}});
        if (output.isEmpty()) {
            fail();
            socket->abort();
            return;
        }
        socket->write(output);
    });
    auto configuration = QSslConfiguration::defaultConfiguration();
    configuration.setProtocol(QSsl::TlsV1_2OrLater);
    configuration.setPeerVerifyMode(QSslSocket::VerifyNone);
    socket->setSslConfiguration(configuration);
    socket->setProxy(QNetworkProxy::NoProxy);
    socket->connectToHostEncrypted(host, port);
}

}
