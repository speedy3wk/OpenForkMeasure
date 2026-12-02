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
#ifndef REMOTE_CLIENT_H
#define REMOTE_CLIENT_H

#include <QElapsedTimer>
#include <QObject>
#include <QList>
#include <QQmlListProperty>
#include <QVariantMap>
#include "network.h"
#include "settings.h"
#include "remote/generatorremote.h"
#include "workspace/workspacevalues.h"

class SourceList;
class Generator;
namespace remote
{

class Item;
class GeneratorRemote;

struct GeneratorDevice {
    Q_GADGET
    QML_VALUE_TYPE(generatorDevice)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QStringList channels MEMBER channels FINAL)

public:
    bool operator==(const GeneratorDevice& other) const
    {
        return id == other.id && name == other.name && channels == other.channels;
    }
    bool operator!=(const GeneratorDevice& other) const { return !(*this == other); }

    QString id;
    QString name;
    QStringList channels;
};

struct GeneratorSnapshot {
    Q_GADGET
    QML_VALUE_TYPE(generatorSnapshot)
    QML_UNCREATABLE("Generator state is provided by a remote snapshot")
    Q_PROPERTY(bool available MEMBER available FINAL)
    Q_PROPERTY(bool controlEnabled MEMBER controlEnabled FINAL)
    Q_PROPERTY(bool enabled MEMBER enabled FINAL)
    Q_PROPERTY(double gain MEMBER gain FINAL)
    Q_PROPERTY(int frequency MEMBER frequency FINAL)
    Q_PROPERTY(int type MEMBER type FINAL)
    Q_PROPERTY(QStringList types MEMBER types FINAL)
    Q_PROPERTY(double duration MEMBER duration FINAL)
    Q_PROPERTY(int startFrequency MEMBER startFrequency FINAL)
    Q_PROPERTY(int endFrequency MEMBER endFrequency FINAL)
    Q_PROPERTY(bool evenPolarity MEMBER evenPolarity FINAL)
    Q_PROPERTY(QString deviceId MEMBER deviceId FINAL)
    Q_PROPERTY(QList<remote::GeneratorDevice> devices MEMBER devices FINAL)
    Q_PROPERTY(QList<int> channels MEMBER channels FINAL)

public:
    static GeneratorSnapshot fromVariantMap(const QVariantMap& generator);
    QVariantMap toVariantMap() const;

    bool available = false;
    bool controlEnabled = false;
    bool enabled = false;
    double gain = 0.0;
    int frequency = 0;
    int type = 0;
    QStringList types;
    double duration = 0.0;
    int startFrequency = 0;
    int endFrequency = 0;
    bool evenPolarity = false;
    QString deviceId;
    QList<GeneratorDevice> devices;
    QList<int> channels;
};

struct SourceDescription {
    Q_GADGET
    QML_VALUE_TYPE(remoteSourceDescription)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString uuid MEMBER uuid FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString color MEMBER color FINAL)
    Q_PROPERTY(QString kind MEMBER kind FINAL)
    Q_PROPERTY(bool active MEMBER active FINAL)
    Q_PROPERTY(bool selectableInput MEMBER selectableInput FINAL)
    Q_PROPERTY(QString deviceId MEMBER deviceId FINAL)
    Q_PROPERTY(QStringList controls MEMBER controls FINAL)
    Q_PROPERTY(QStringList types MEMBER types FINAL)
    Q_PROPERTY(QStringList modes MEMBER modes FINAL)
    Q_PROPERTY(QStringList transformModes MEMBER transformModes FINAL)
    Q_PROPERTY(QStringList windows MEMBER windows FINAL)
    Q_PROPERTY(QStringList inputFilters MEMBER inputFilters FINAL)
    Q_PROPERTY(QList<int> orders MEMBER orders FINAL)
    Q_PROPERTY(QStringList inputs MEMBER inputs FINAL)
    Q_PROPERTY(QJsonArray bands MEMBER bands FINAL)
    Q_PROPERTY(int operation MEMBER operation FINAL)
    Q_PROPERTY(int count MEMBER count FINAL)

public:
    static SourceDescription fromVariantMap(const QVariantMap& source);
    Q_INVOKABLE QJsonObject data() const;
    bool operator==(const SourceDescription& other) const;
    bool operator!=(const SourceDescription& other) const { return !(*this == other); }

    QString uuid;
    QString name;
    QString color;
    QString kind;
    bool active = false;
    bool selectableInput = true;
    QString deviceId;
    QStringList controls;
    QStringList types;
    QStringList modes;
    QStringList transformModes;
    QStringList windows;
    QStringList inputFilters;
    QList<int> orders;
    QStringList inputs;
    QJsonArray bands;
    int operation = 0;
    int count = 0;
    QVariantMap rawMap;
};

//! Typed QML view of the latest server workspace snapshot.
class WorkspaceSnapshot : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Workspace snapshots are provided by a remote client")

    Q_PROPERTY(int protocolVersion READ protocolVersion NOTIFY changed FINAL)
    Q_PROPERTY(QList<workspace::Job> jobs READ jobs NOTIFY changed FINAL)
    Q_PROPERTY(QQmlListProperty<workspace::Measurement> measurements READ measurements NOTIFY changed FINAL)
    Q_PROPERTY(QList<workspace::Profile> profiles READ profiles NOTIFY changed FINAL)
    Q_PROPERTY(QList<workspace::ReportLayoutEntry> reportLayouts READ reportLayouts NOTIFY changed FINAL)
    Q_PROPERTY(QList<workspace::MetricCatalogEntry> metricCatalog READ metricCatalog NOTIFY changed FINAL)
    Q_PROPERTY(QList<workspace::InputSourceEntry> inputSources READ inputSources NOTIFY changed FINAL)
    Q_PROPERTY(QList<remote::SourceDescription> analysisSources READ analysisSources NOTIFY changed FINAL)
    Q_PROPERTY(QList<remote::GeneratorDevice> inputDevices READ inputDevices NOTIFY changed FINAL)
    Q_PROPERTY(QStringList sourceControls READ sourceControls NOTIFY changed FINAL)
    Q_PROPERTY(QStringList availableChartTypes READ availableChartTypes NOTIFY changed FINAL)
    Q_PROPERTY(workspace::Recordings recordings READ recordings NOTIFY changed FINAL)
    Q_PROPERTY(workspace::WorkerStatus workerStatus READ workerStatus NOTIFY changed FINAL)
    Q_PROPERTY(ConnectionState::State workerState READ workerStateValue NOTIFY changed FINAL)
    Q_PROPERTY(QString lastUpdateUtc READ lastUpdateUtc NOTIFY changed FINAL)
    Q_PROPERTY(bool controlEnabled READ controlEnabled NOTIFY changed FINAL)
    Q_PROPERTY(bool guidedCaptureWorkflows READ guidedCaptureWorkflows NOTIFY changed FINAL)
    Q_PROPERTY(bool profileTemplatesAvailable READ profileTemplatesAvailable NOTIFY changed FINAL)
    Q_PROPERTY(bool eventAudioRecordingAvailable READ eventAudioRecordingAvailable NOTIFY changed FINAL)
    Q_PROPERTY(remote::GeneratorSnapshot generator READ generator NOTIFY changed FINAL)

public:
    explicit WorkspaceSnapshot(QObject* parent = nullptr);
    void updateFromJson(const QJsonObject& snapshot);
    void clear();

    int protocolVersion() const { return m_protocolVersion; }
    const QList<workspace::Job>& jobs() const { return m_jobs; }
    QQmlListProperty<workspace::Measurement> measurements();
    const QList<workspace::Measurement*>& measurementObjects() const { return m_measurements; }
    const QList<workspace::Profile>& profiles() const { return m_profiles; }
    const QList<workspace::ReportLayoutEntry>& reportLayouts() const { return m_reportLayouts; }
    QJsonObject reportLayoutJson(const QString& layoutId) const { return m_reportLayoutDetails.value(layoutId); }
    const QList<workspace::MetricCatalogEntry>& metricCatalog() const { return m_metricCatalog; }
    const QList<workspace::InputSourceEntry>& inputSources() const { return m_inputSources; }
    const QList<SourceDescription>& analysisSources() const { return m_analysisSources; }
    const QList<GeneratorDevice>& inputDevices() const { return m_inputDevices; }
    const QStringList& sourceControls() const { return m_sourceControls; }
    const QStringList& availableChartTypes() const { return m_availableChartTypes; }
    const workspace::Recordings& recordings() const { return m_recordings; }
    const workspace::WorkerStatus& workerStatus() const { return m_workerStatus; }
    const QString& workerState() const { return m_workerState; }
    ConnectionState::State workerStateValue() const { return ConnectionState::fromString(m_workerState); }
    const QString& lastUpdateUtc() const { return m_lastUpdateUtc; }
    bool controlEnabled() const { return m_controlEnabled; }
    bool guidedCaptureWorkflows() const { return m_guidedCaptureWorkflows; }
    bool profileTemplatesAvailable() const { return m_profileTemplatesAvailable; }
    bool eventAudioRecordingAvailable() const { return m_eventAudioRecordingAvailable; }
    const GeneratorSnapshot& generator() const { return m_generator; }

signals:
    void changed();

private:
    int m_protocolVersion = 0;
    QList<workspace::Job> m_jobs;
    QList<workspace::Measurement*> m_measurements;
    QList<workspace::Profile> m_profiles;
    QList<workspace::ReportLayoutEntry> m_reportLayouts;
    QHash<QString, QJsonObject> m_reportLayoutDetails;
    QList<workspace::MetricCatalogEntry> m_metricCatalog;
    QList<workspace::InputSourceEntry> m_inputSources;
    QList<SourceDescription> m_analysisSources;
    QList<GeneratorDevice> m_inputDevices;
    QStringList m_sourceControls;
    QStringList m_availableChartTypes;
    workspace::Recordings m_recordings;
    workspace::WorkerStatus m_workerStatus;
    QString m_workerState;
    QString m_lastUpdateUtc;
    bool m_controlEnabled = false;
    bool m_guidedCaptureWorkflows = false;
    bool m_profileTemplatesAvailable = false;
    bool m_eventAudioRecordingAvailable = false;
    GeneratorSnapshot m_generator;
};

class Client : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QStringList generatorsList READ generatorsList NOTIFY generatorsListChanged FINAL)
    Q_PROPERTY(
        SharedGeneratorRemote controlledGenerator READ controlledGenerator NOTIFY controlledGeneratorChanged FINAL)
    Q_PROPERTY(ConnectionState::State connectionState READ connectionStateValue NOTIFY connectionStateChanged FINAL)
    Q_PROPERTY(QString connectionStateName READ connectionState NOTIFY connectionStateChanged FINAL)
    Q_PROPERTY(QString lastError READ lastError NOTIFY connectionStateChanged)
    Q_PROPERTY(QString discoveredHosts READ discoveredHosts NOTIFY discoveredHostsChanged)
    Q_PROPERTY(
        remote::WorkspaceSnapshot* workspaceSnapshot READ workspaceSnapshotView NOTIFY workspaceSnapshotChanged FINAL)
    Q_PROPERTY(workspace::RecordingCommands recordingCommands READ recordingCommands NOTIFY recordingCommandsChanged)
    Q_PROPERTY(QString peerHost READ peerHost NOTIFY connectionStateChanged FINAL)
    Q_PROPERTY(int peerPort READ peerPort NOTIFY connectionStateChanged FINAL)
    Q_PROPERTY(QString serverId READ serverId NOTIFY connectionStateChanged)
    Q_PROPERTY(QQmlListProperty<remote::Client> hosts READ hostEntries NOTIFY hostsChanged FINAL)
    Q_PROPERTY(QObject* selectedHost READ selectedHost NOTIFY selectedHostChanged)

    const static int TIMER_INTERVAL = 250;

public:
    explicit Client(Settings* settings, QObject* parent = nullptr);
    ~Client();
    void setSourceList(const std::shared_ptr<SourceList>& list);
    void setDiscoveryEnabled(bool enabled) { m_discoveryEnabled = enabled; }
    bool loadSavedHosts(const QString& directory);

    bool start();
    void stop();

    bool active() const;
    void setActive(bool state);

    Q_INVOKABLE void reset();
    Q_INVOKABLE void connectHost(const QString& host, int port, const QString& pairingCode);
    Q_INVOKABLE void addHost(const QString& host, int port, const QString& pairingCode);
    Q_INVOKABLE void selectHost(QObject* host);
    Q_INVOKABLE void removeHost(QObject* host);
    Q_INVOKABLE void disconnectHost(QObject* host);
    Q_INVOKABLE void reconnectHost(QObject* host);
    Q_INVOKABLE QString workspaceCommand(const QString& operation, const QVariantMap& arguments);
    Q_INVOKABLE bool acknowledgeUnknownRecordingCommand(const QString& measurementId);
    Q_INVOKABLE qint64 recordingStatusAgeMs(const QString& measurementId) const;
    Q_INVOKABLE QString recordingTimeline(const QString& measurementId, const QString& measurementPointId,
                                          double fromSeconds, double toSeconds);
    Q_INVOKABLE QString exportReport(const QString& measurementId, const QUrl& directory, const QString& language,
                                     bool recorded, const QString& layoutId = QStringLiteral("default"));
    // Ends the export `requestId` of exportReport: reportExportFinished answers with an error, the host is
    // told to release the transfer and no file is kept. False when the request is unknown or finished.
    Q_INVOKABLE bool cancelReportExport(const QString& requestId);
    //! The longest an export may stay pending on the host before the client gives up (default 10 minutes).
    void setReportWaitLimit(qint64 milliseconds) { m_reportWaitLimitMs = milliseconds; }
    QString connectionState() const { return m_connectionState; }
    ConnectionState::State connectionStateValue() const { return ConnectionState::fromString(m_connectionState); }
    QString lastError() const { return m_lastError; }
    QString discoveredHosts() const { return m_discoveredHosts; }
    WorkspaceSnapshot* workspaceSnapshotView() const { return m_workspaceSnapshotView; }
    workspace::RecordingCommands recordingCommands() const
    {
        return workspace::RecordingCommands::fromVariantMap(m_recordingCommands);
    }
    //! The raw map the protocol works with; QML uses the typed property above.
    const QVariantMap& rawRecordingCommands() const { return m_recordingCommands; }
    QString peerHost() const { return m_peerAddress; }
    int peerPort() const { return m_peerPort; }
    QString serverId() const { return m_peerId.toString(QUuid::WithoutBraces); }
    QVariantList hosts() const;
    QQmlListProperty<Client> hostEntries();
    QObject* selectedHost() const { return m_selectedHost; }

    QStringList generatorsList() const;
    Q_INVOKABLE void selectGenerator(const QString& name);

    SharedGeneratorRemote controlledGenerator() const;
    void setControlledGenerator(const SharedGeneratorRemote& newControlledGenerator);

public slots:
    void processData(QHostAddress senderAddress, int senderPort, const QByteArray& data);

signals:
    void activeChanged();
    void dataError(const QUuid& server, const QUuid& source, const bool deactivate);
    void dataReceived(const QUuid& server, const QUuid& source, QJsonArray data, QJsonArray timeData);
    void newRemoteItem(const QUuid& serverId, const QUuid& sourceId, const QString& objectName, const QString& host,
                       const QUuid groupId);
    void generatorsListChanged();
    void controlledGeneratorChanged();
    void connectionStateChanged();
    void discoveredHostsChanged();
    void workspaceSnapshotChanged();
    void recordingCommandsChanged();
    void hostsChanged();
    void selectedHostChanged();
    void workspaceCommandFinished(const QString& commandId, const QVariantMap& response);
    void recordingTimelineFinished(const QString& requestId, const QVariantMap& result);
    void reportExportFinished(const QString& requestId, const QVariantMap& result);

private slots:
    void sendRequests();
    void requestUpdate(const std::shared_ptr<Item>& item);
    void sendCommand(const std::shared_ptr<Item>& item, QString command, QVariant arg);
    void appendItem(const QUuid& serverId, const QUuid& sourceId, const QString& objectName, const QString& host,
                    const QUuid groupId = {});

private:
    std::shared_ptr<Item> addItem(const QUuid& serverId, const QUuid& sourceId, const QString& objectName,
                                  const QString& host, const QUuid groupId = {});
    void requestChanged(const std::shared_ptr<Item>& item);
    void requestGenearatorChanged(const SharedGeneratorRemote& genearator);
    void requestData(const std::shared_ptr<Item>& item);

    template <typename ItemType> void sendUpdate(const std::shared_ptr<ItemType>& item, QString propertyName);
    template <typename ItemType>
    void requestSource(const std::shared_ptr<ItemType>& item, const QString& message,
                       Network::responseCallback callback, Network::errorCallback errorCallback = 0,
                       QJsonObject itemData = {});

    Network m_network;
    Settings* m_settings;
    QTimer m_timer;
    std::shared_ptr<SourceList> m_sourceList;
    using SourceKey = QPair<QUuid, QUuid>;
    QMap<QUuid, std::pair<QHostAddress, int>> m_servers;
    QMap<SourceKey, std::shared_ptr<Item>> m_items;

    QMap<QUuid, SharedGeneratorRemote> m_generators;
    SharedGeneratorRemote m_controlledGenerator;

    std::atomic<bool> m_onRequest;
    typedef unsigned long UpdateKey;
    const UpdateKey READY_FOR_UPDATE = std::numeric_limits<UpdateKey>::max();
    const UpdateKey ON_UPDATE = READY_FOR_UPDATE - 1;
    std::atomic<UpdateKey> m_updateCounter;
    QMap<SourceKey, UpdateKey> m_needUpdate;
    QString m_connectionState = "offline";
    QString m_lastError;
    QString m_discoveredHosts;
    bool m_active = false;
    bool m_discoveryEnabled = true;
    QString m_peerAddress;
    QString m_pairingCode;
    int m_peerPort = 0;
    QUuid m_peerId;
    quint64 m_connectionGeneration = 0;
    QTimer m_retryTimer;
    QTimer m_workspaceTimer;
    QTimer m_settingsTimer;
    int m_settingsCursor = 0;
    WorkspaceSnapshot* m_workspaceSnapshotView = nullptr;
    QVariantMap m_recordingCommands;
    QElapsedTimer m_workspaceAge;
    bool m_workspaceRequest = false;
    void requestWorkspace();
    void markRecordingCommandsUnknown();
    void finishRecordingCommand(const QString& measurementId, const QString& id, const QVariantMap& response);
    void reconcileRecordingCommands();
    struct ReportDownload;
    void scheduleReportPoll(const std::shared_ptr<ReportDownload>& download);
    void pollReport(const std::shared_ptr<ReportDownload>& download);
    void startReportDownload(const std::shared_ptr<ReportDownload>& download, const QJsonObject& status);
    void endReportTransfer(const QString& transferId);
    void requestReportChunk(const std::shared_ptr<ReportDownload>& download);
    void finishReport(const std::shared_ptr<ReportDownload>& download, const QString& error = {});
    QHash<QString, std::shared_ptr<ReportDownload>> m_reportDownloads;
    qint64 m_reportWaitLimitMs = 10 * 60 * 1000;
    bool m_processingAuthenticated = false;
    QList<Client*> m_hosts;
    Client* m_selectedHost = nullptr;
    Client* m_hostOwner = nullptr;
    QString m_pairingDirectory;
    bool m_authenticatedPairing = false;
    bool persistHosts(Client* excluded = nullptr);
    void setConnectionState(const QString& state, const QString& error = {});
};

} // namespace remote

#endif // REMOTE_CLIENT_H
