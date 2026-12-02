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
#include <optional>
#include "network.h"
#include "audio/deviceinfo.h"
#include "shared/source_shared.h"
#include "source/group.h"

class SourceList;
class InputSource;
class Generator;
namespace workspace
{
class Workspace;
}
namespace worker
{
class WorkerClient;
}

namespace remote
{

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
    explicit Server(std::shared_ptr<Generator> generator, QObject* parent = nullptr);
    ~Server();

    void setSourceList(const std::shared_ptr<SourceList>& list);
    void setWorkspaceServices(workspace::Workspace* workspace, worker::WorkerClient* worker);
    void setReportStorageDirectory(const QString& directory) { m_reportDirectory = directory; }
    //! How long a report transfer stays without a request from its peer; every request renews it.
    void setReportTransferLifetime(qint64 milliseconds) { m_reportLifetimeMs = milliseconds; }
    void setIdentityDirectory(const QString& directory)
    {
        if (!m_active)
            m_identityDirectory = directory;
    }
    void setListenPort(quint16 port);
    void setDeviceListProvider(std::function<audio::DeviceInfo::List()> provider)
    {
        m_deviceListProvider = std::move(provider);
    }
    quint16 listenPort() const { return m_network.port(); }
    //! Configured port, also while the server is stopped.
    int port() const { return m_listenPort; }
    void setPort(int port);
    Q_INVOKABLE bool revokePairings();

    bool start();
    void stop();

    bool active() const;
    void setActive(bool state);

    QByteArray tcpCallback(const QHostAddress&& address, const QByteArray&& data);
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
    QJsonObject prepareMessage(const QString& message) const;
    void sourceNotify(const Shared::Source& source, const QString& message, const QJsonValue& data = {});
    void sendMulticast(const QByteArray& data);
    void setLastConnected(const QString& lastConnected);
    void connectSourceList(SourceList* list, const Shared::Source& group = {});
    struct CommandOutcome;

    QByteArray workspaceCommand(const QJsonObject& message);
    void rememberCommandResult(const QUuid& id, const QByteArray& request, const QByteArray& response);
    void runWorkspaceOperation(const QString& operation, const QJsonObject& args, CommandOutcome& out);
    void commandSetGenerator(const QJsonObject& args, CommandOutcome& out);
    QString generatorChangeBlocker(const QJsonObject& args) const;
    void setGeneratorDevice(const QString& deviceId, CommandOutcome& out);
    void setGeneratorChannels(const QJsonArray& requested, CommandOutcome& out);
    void setGeneratorSweep(const QJsonObject& sweep, CommandOutcome& out);
    bool applyGeneratorValue(const QString& field, const QJsonValue& value);
    void commandSetSource(const QJsonObject& args, CommandOutcome& out);
    Shared::Source sourceSettingTarget(const QJsonObject& args, const QUuid& sourceId) const;
    bool frozenByPreparation(const QUuid& sourceId) const;
    QString sourceChangeBlocker(const QJsonObject& args, const Shared::Source& target, bool frozen) const;
    void applySourceSetting(const Shared::Source& target, const QString& field, const QJsonValue& value,
                            CommandOutcome& out);
    std::optional<bool> applyUnionSetting(const Shared::Source& target, const QString& field, const QJsonValue& value,
                                          CommandOutcome& out);
    std::optional<bool> applyWindowingSetting(const Shared::Source& target, const QString& field,
                                              const QJsonValue& value, CommandOutcome& out);
    bool applyInputSetting(const std::shared_ptr<InputSource>& source, const QString& field, const QJsonValue& value);
    bool storeSourceCopy(Abstract::Source& source);
    void commandCreateJob(const QJsonObject& args, CommandOutcome& out);
    void commandSaveProfile(const QJsonObject& args, CommandOutcome& out);
    void commandAddPoint(const QJsonObject& args, CommandOutcome& out);
    void commandPrepareMeasurement(const QJsonObject& args, CommandOutcome& out);
    void commandCaptureCheck(const QJsonObject& args, CommandOutcome& out);
    void commandCapturedCheck(const QString& operation, const QJsonObject& args, CommandOutcome& out);
    void recordCapturedCheck(const QJsonObject& args, const QString& checkId, const QString& directory, bool post,
                             CommandOutcome& out);
    QString latestCheckId(const QString& measurementPointId) const;
    void commandSetLocationEnabled(const QJsonObject& args, CommandOutcome& out);
    void commandCaptureLocation(const QJsonObject& args, CommandOutcome& out);
    void commandLocationCheck(const QString& operation, const QJsonObject& args, CommandOutcome& out);
    bool locationCapturesReady(const QStringList& captureIds, const QString& measurementPointId) const;
    void startCheckRecording(const QVariantMap& request, const QString& measurementPointId, const QString& phase,
                             CommandOutcome& out);
    void forgetCheck(const QString& checkId);
    void commandPrepareRecording(const QJsonObject& args, CommandOutcome& out);
    void commandStartRecording(const QJsonObject& args, CommandOutcome& out);
    void commandStopRecording(const QJsonObject& args, CommandOutcome& out);
    void commandImportRecordedMeasurement(const QJsonObject& args, CommandOutcome& out);
    QByteArray prepareWorkspaceSnapshot();
    QByteArray workspaceSnapshotReply();
    QJsonArray reportLayoutsJson() const;
    QSet<QString> syncObservedRecordings();
    QJsonObject recordingSnapshots(const QSet<QString>& knownMeasurements) const;
    QJsonObject generatorSnapshot(const QJsonArray& outputDevices) const;
    QByteArray recordingTimelineReply(const QJsonObject& request);
    QByteArray helloReply();
    QByteArray sourceRequest(const QString& message, const QJsonObject& request);
    // One report export of the host, from reportBegin to reportEnd or expiry. A transfer is Pending while the
    // Workspace stages the export and Ready or Failed once it answered; `released` marks a pending transfer
    // the peer ended, which only waits for the export to finish and removes its folder then.
    struct ReportTransfer {
        enum class State { Pending, Ready, Failed };
        State state = State::Pending;
        QString requestId;
        QString directory;
        QString reportId;
        QString folder;
        QString error;
        QJsonArray files;
        qint64 expiresAt = 0;
        bool released = false;
    };
    QByteArray reportRequest(const QJsonObject& message);
    QByteArray reportBeginReply(const QJsonObject& message);
    QString reportBeginProblem(const QJsonObject& message);
    QString startReportExport(const QJsonObject& message, QString& error);
    QByteArray reportStatusReply(const QUuid& transferId, ReportTransfer& transfer);
    QByteArray reportChunkReply(const QJsonObject& message, const QString& kind, const QUuid& transferId,
                                ReportTransfer& transfer);
    void reportExportFinished(const QString& requestId, const QVariantMap& result);
    QHash<QUuid, ReportTransfer>::iterator releaseReportTransfer(QHash<QUuid, ReportTransfer>::iterator transfer);
    void clearExpiredReports(bool all = false);
    void releaseStoppedChecks(const QString& measurementPointId, const QString& phase, const QString& keepId = {});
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
    workspace::Workspace* m_workspace = nullptr;
    worker::WorkerClient* m_worker = nullptr;
    bool m_defaultJobEnsured = false;
    QSet<QString> m_observedMeasurements;
    QHash<QString, QVariantMap> m_acousticChecks;
    QHash<QUuid, QPair<QByteArray, QByteArray>> m_commandResults;
    QList<QUuid> m_commandOrder;
    QHash<QUuid, ReportTransfer> m_reportTransfers;
    QMetaObject::Connection m_reportExportConnection;
    QString m_reportDirectory;
    qint64 m_reportLifetimeMs = 10 * 60 * 1000;
    QString m_identityDirectory;
    quint16 m_listenPort = Network::DEFAULT_PORT;
    std::function<audio::DeviceInfo::List()> m_deviceListProvider;
};

} // namespace remote

#endif // REMOTE_SERVER_H
