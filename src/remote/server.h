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
#ifndef REMOTE_SERVER_H
#define REMOTE_SERVER_H

#include <QObject>
#include <QJsonArray>
#include <functional>
#include "network.h"
#include "audio/deviceinfo.h"
#include "shared/source_shared.h"
#include "source/group.h"

class SourceList;
class Generator;
namespace workspace { class Workspace; }
namespace worker { class WorkerClient; }

namespace remote {

class Server : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QString lastConnected READ lastConnected NOTIFY lastConnectedChanged)
    Q_PROPERTY(bool generatorEnable READ generatorEnable WRITE setGeneratorEnable NOTIFY generatorEnableChanged)
    Q_PROPERTY(bool controlEnabled READ controlEnabled WRITE setControlEnabled NOTIFY controlEnabledChanged)
    Q_PROPERTY(QString pairingCode READ pairingCode NOTIFY pairingCodeChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    //! Port the server listens on. Writable only while the server is stopped.
    Q_PROPERTY(int port READ port WRITE setPort NOTIFY portChanged)
    const static int TIMER_INTERVAL = 1000;

public:
    explicit Server(std::shared_ptr<Generator> generator, QObject *parent = nullptr);
    ~Server();

    void setSourceList(const std::shared_ptr<SourceList> &list);
    void setWorkspaceServices(workspace::Workspace *workspace, worker::WorkerClient *worker);
    void setReportStorageDirectory(const QString &directory) { m_reportDirectory = directory; }
    void setIdentityDirectory(const QString &directory) { if (!m_active) m_identityDirectory = directory; }
    void setListenPort(quint16 port);
    void setDeviceListProvider(std::function<audio::DeviceInfo::List()> provider) { m_deviceListProvider = std::move(provider); }
    quint16 listenPort() const { return m_network.port(); }
    //! Configured port, also while the server is stopped.
    int port() const { return m_listenPort; }
    void setPort(int port);
    Q_INVOKABLE bool revokePairings();

    bool start();
    void stop();

    bool active() const;
    void setActive(bool state);

    QByteArray tcpCallback(const QHostAddress &&address, const QByteArray &&data);
    QString lastConnected() const;

    bool generatorEnable() const;
    void setGeneratorEnable(bool newGeneratorEnable);
    bool controlEnabled() const { return m_controlEnabled; }
    void setControlEnabled(bool enabled);
    QString pairingCode() const { return m_pairingCode; }
    QString lastError() const { return m_error; }

signals:
    void activeChanged();
    void lastConnectedChanged();
    void generatorEnableChanged();
    void controlEnabledChanged();
    void pairingCodeChanged();
    void lastErrorChanged();
    void portChanged();

public slots:
    void sendSouceNotify();
    void sendGeneratorNotify();

private slots:
    void sendHello();

private:
    QJsonObject prepareMessage(const QString &message) const;
    void sourceNotify(const Shared::Source &source, const QString &message, const QJsonValue &data = {});
    void sendMulticast(const QByteArray &data);
    void setLastConnected(const QString &lastConnected);
    void connectSourceList(SourceList *list, const Shared::Source &group = {});
    QByteArray workspaceCommand(const QJsonObject &message);
    QByteArray reportRequest(const QJsonObject &message);
    void clearExpiredReports(bool all = false);
    void releaseStoppedChecks(const QString &measurementPointId, const QString &phase, const QString &keepId = {});
    audio::DeviceInfo::List devices() const;

    QUuid m_uuid;
    QTimer m_timer;
    QString m_lastConnected;
    Network m_network;
    std::shared_ptr<SourceList> m_sourceList;
    std::shared_ptr<Generator> m_generator;
    bool m_generatorEnable;
    bool m_controlEnabled = false;
    bool m_active = false;
    QString m_pairingCode;
    QString m_error;
    workspace::Workspace *m_workspace = nullptr;
    worker::WorkerClient *m_worker = nullptr;
    bool m_defaultJobEnsured = false;
    QSet<QString> m_observedMeasurements;
    QHash<QString, QVariantMap> m_acousticChecks;
    QHash<QUuid, QPair<QByteArray, QByteArray>> m_commandResults;
    QList<QUuid> m_commandOrder;
    struct ReportTransfer { QString directory; QJsonArray files; qint64 expiresAt; };
    QHash<QUuid, ReportTransfer> m_reportTransfers;
    QString m_reportDirectory;
    QString m_identityDirectory;
    quint16 m_listenPort = Network::DEFAULT_PORT;
    std::function<audio::DeviceInfo::List()> m_deviceListProvider;
};

} // namespace remote

#endif // REMOTE_SERVER_H
