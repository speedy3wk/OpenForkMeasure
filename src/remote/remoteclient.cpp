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
#include "remoteclient.h"
#include "metatype.h"
#include "source/sourcelist.h"
#include "item.h"
#include "remote/items/storeditem.h"
#include "remote/items/inputitem.h"
#include "remote/items/groupitem.h"
#include "remote/identity.h"
#include "report/reportfiles.h"
#include "report/reporttranslator.h"
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QPointer>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <utility>

namespace remote
{

GeneratorSnapshot GeneratorSnapshot::fromVariantMap(const QVariantMap& generator)
{
    GeneratorSnapshot result;
    result.available = generator.contains("enabled");
    result.controlEnabled = generator.value("controlEnabled").toBool();
    result.enabled = generator.value("enabled").toBool();
    result.gain = generator.value("gain").toDouble();
    result.frequency = generator.value("frequency").toInt();
    result.type = generator.value("type").toInt();
    result.types = generator.value("types").toStringList();
    result.duration = generator.value("duration").toDouble();
    result.startFrequency = generator.value("startFrequency").toInt();
    result.endFrequency = generator.value("endFrequency").toInt();
    result.evenPolarity = generator.value("evenPolarity").toBool();
    result.deviceId = generator.value("deviceId").toString();
    for (const auto& entry : generator.value("devices").toList()) {
        const auto map = entry.toMap();
        GeneratorDevice device;
        device.id = map.value("id").toString();
        device.name = map.value("name").toString();
        device.channels = map.value("channels").toStringList();
        result.devices.append(device);
    }
    for (const auto& entry : generator.value("channels").toList())
        result.channels.append(entry.toInt());
    return result;
}

QVariantMap GeneratorSnapshot::toVariantMap() const
{
    QVariantList devices;
    for (const auto& device : this->devices)
        devices.append(QVariantMap{{"id", device.id}, {"name", device.name}, {"channels", device.channels}});
    QVariantList channels;
    for (const int channel : this->channels)
        channels.append(channel);
    return {{"enabled", enabled},
            {"controlEnabled", controlEnabled},
            {"gain", gain},
            {"frequency", frequency},
            {"type", type},
            {"types", types},
            {"duration", duration},
            {"startFrequency", startFrequency},
            {"endFrequency", endFrequency},
            {"evenPolarity", evenPolarity},
            {"deviceId", deviceId},
            {"devices", devices},
            {"channels", channels}};
}

SourceDescription SourceDescription::fromVariantMap(const QVariantMap& source)
{
    SourceDescription result;
    result.rawMap = source;
    result.uuid = source.value("uuid").toString();
    result.name = source.value("name").toString();
    result.color = source.value("color").toString();
    result.kind = source.value("kind").toString();
    result.active = source.value("active").toBool();
    result.selectableInput = source.value("selectableInput", true).toBool();
    result.deviceId = source.value("deviceId").toString();
    result.controls = source.value("controls").toStringList();
    result.types = source.value("types").toStringList();
    result.modes = source.value("modes").toStringList();
    result.transformModes = source.value("transformModes").toStringList();
    result.windows = source.value("windows").toStringList();
    result.inputFilters = source.value("inputFilters").toStringList();
    for (const auto& entry : source.value("orders").toList())
        result.orders.append(entry.toInt());
    result.inputs = source.value("inputs").toStringList();
    result.bands = QJsonArray::fromVariantList(source.value("bands").toList());
    result.operation = source.value("operation").toInt();
    result.count = source.value("count").toInt();
    return result;
}

QJsonObject SourceDescription::data() const
{
    return QJsonObject::fromVariantMap(rawMap);
}

bool SourceDescription::operator==(const SourceDescription& other) const
{
    return rawMap == other.rawMap;
}

WorkspaceSnapshot::WorkspaceSnapshot(QObject* parent) : QObject(parent) {}

void WorkspaceSnapshot::clear()
{
    m_protocolVersion = 0;
    m_jobs.clear();
    for (auto* measurement : std::as_const(m_measurements))
        measurement->deleteLater();
    m_measurements.clear();
    m_profiles.clear();
    m_reportLayouts.clear();
    m_reportLayoutDetails.clear();
    m_metricCatalog.clear();
    m_inputSources.clear();
    m_analysisSources.clear();
    m_inputDevices.clear();
    m_sourceControls.clear();
    m_availableChartTypes.clear();
    m_recordings = {};
    m_workerStatus = {};
    m_workerState.clear();
    m_lastUpdateUtc.clear();
    m_controlEnabled = false;
    m_guidedCaptureWorkflows = false;
    m_profileTemplatesAvailable = false;
    m_eventAudioRecordingAvailable = false;
    m_generator = {};
    emit changed();
}

void WorkspaceSnapshot::updateFromJson(const QJsonObject& snapshot)
{
    m_protocolVersion = snapshot.value("protocolVersion").toInt();

    m_jobs.clear();
    const auto jobs = snapshot.value("jobs").toArray();
    m_jobs.reserve(jobs.size());
    for (const auto& entry : jobs)
        m_jobs.append(workspace::Job::fromVariantMap(entry.toObject().toVariantMap()));

    QHash<QString, workspace::Measurement*> existing;
    existing.reserve(m_measurements.size());
    for (auto* measurement : std::as_const(m_measurements))
        existing.insert(measurement->id(), measurement);
    QList<workspace::Measurement*> nextMeasurements;
    const auto measurements = snapshot.value("measurements").toArray();
    nextMeasurements.reserve(measurements.size());
    for (const auto& entry : measurements) {
        const auto map = entry.toObject().toVariantMap();
        auto* measurement = existing.take(map.value("id").toString());
        if (!measurement)
            measurement = new workspace::Measurement(this);
        measurement->updateFromVariantMap(map);
        nextMeasurements.append(measurement);
    }
    for (auto* obsolete : std::as_const(existing))
        obsolete->deleteLater();
    m_measurements = std::move(nextMeasurements);

    m_profiles.clear();
    const auto profiles = snapshot.value("profiles").toArray();
    m_profiles.reserve(profiles.size());
    for (const auto& entry : profiles)
        m_profiles.append(workspace::Profile::fromVariantMap(entry.toObject().toVariantMap()));

    m_reportLayouts.clear();
    m_reportLayoutDetails.clear();
    const auto layouts = snapshot.value("reportLayouts").toArray();
    m_reportLayouts.reserve(layouts.size());
    for (const auto& entry : layouts) {
        const auto obj = entry.toObject();
        const auto id = obj.value("id").toString();
        m_reportLayouts.append({id, obj.value("name").toString(), obj.value("builtIn").toBool()});
        if (!id.isEmpty())
            m_reportLayoutDetails.insert(id, obj);
    }

    m_metricCatalog.clear();
    const auto metrics = snapshot.value("metricCatalog").toArray();
    m_metricCatalog.reserve(metrics.size());
    for (const auto& entry : metrics) {
        const auto obj = entry.toObject();
        workspace::MetricCatalogEntry metric;
        metric.id = obj.value("id").toString();
        metric.label = obj.value("label").toString();
        metric.unit = obj.value("unit").toString();
        metric.correction = obj.value("correction").toString();
        metric.basis = obj.value("basis").toString();
        metric.customRule = obj.value("customRule").toBool();
        metric.audienceRule = obj.value("audienceRule").toBool();
        metric.recordingAvailable = obj.value("recordingAvailable").toBool();
        metric.observationAvailable = obj.value("observationAvailable").toBool();
        metric.eventTriggerAvailable = obj.value("eventTriggerAvailable").toBool();
        metric.eventTriggerBasis = obj.value("eventTriggerBasis").toString();
        metric.observationBasis = obj.value("observationBasis").toString();
        metric.windowConfiguration = obj.value("windowConfiguration").toString();
        metric.assessmentBasis = obj.value("assessmentBasis").toString();
        for (const auto& value : obj.value("windowOptionsMinutes").toArray())
            metric.windowOptionsMinutes.append(value.toInt());
        m_metricCatalog.append(metric);
    }

    m_inputSources.clear();
    const auto inputSources = snapshot.value("inputSources").toArray();
    m_inputSources.reserve(inputSources.size());
    for (const auto& entry : inputSources) {
        const auto obj = entry.toObject();
        workspace::InputSourceEntry source;
        source.uuid = obj.value("uuid").toString();
        source.name = obj.value("name").toString();
        source.selectableInput = !obj.contains("selectableInput") || obj.value("selectableInput").toBool();
        m_inputSources.append(source);
    }

    m_analysisSources.clear();
    const auto analysisSources = snapshot.value("analysisSources").toArray();
    m_analysisSources.reserve(analysisSources.size());
    for (const auto& entry : analysisSources)
        m_analysisSources.append(SourceDescription::fromVariantMap(entry.toObject().toVariantMap()));
    m_inputDevices.clear();
    const auto inputDevices = snapshot.value("inputDevices").toArray();
    m_inputDevices.reserve(inputDevices.size());
    for (const auto& entry : inputDevices) {
        const auto obj = entry.toObject();
        GeneratorDevice device;
        device.id = obj.value("id").toString();
        device.name = obj.value("name").toString();
        for (const auto& ch : obj.value("channels").toArray())
            device.channels.append(ch.toString());
        m_inputDevices.append(device);
    }
    m_sourceControls.clear();
    for (const auto& entry : snapshot.value("sourceControls").toArray())
        m_sourceControls.append(entry.toString());
    m_availableChartTypes.clear();
    for (const auto& entry : snapshot.value("availableChartTypes").toArray())
        m_availableChartTypes.append(entry.toString());
    m_recordings = workspace::Recordings::fromJsonObject(snapshot.value("recordings").toObject());
    m_workerStatus = workspace::WorkerStatus::fromJson(snapshot.value("workerStatus").toObject());
    m_workerState = snapshot.value("workerState").toString();
    m_lastUpdateUtc = snapshot.value("lastUpdateUtc").toString();
    m_controlEnabled = snapshot.value("controlEnabled").toBool();
    m_guidedCaptureWorkflows = snapshot.value("guidedCaptureWorkflows").toBool();
    m_profileTemplatesAvailable = snapshot.value("profileTemplatesAvailable").toBool();
    m_eventAudioRecordingAvailable = snapshot.value("eventAudioRecordingAvailable").toBool();
    m_generator = GeneratorSnapshot::fromVariantMap(snapshot.value("generator").toObject().toVariantMap());
    emit changed();
}

QQmlListProperty<workspace::Measurement> WorkspaceSnapshot::measurements()
{
    return {this, &m_measurements,
            [](QQmlListProperty<workspace::Measurement>* list) {
                return static_cast<QList<workspace::Measurement*>*>(list->data)->size();
            },
            [](QQmlListProperty<workspace::Measurement>* list, qsizetype index) {
                return static_cast<QList<workspace::Measurement*>*>(list->data)->at(index);
            }};
}

struct Client::ReportDownload {
    QString id;
    QString transferId;
    QString folder;
    QString pdfName;
    QJsonArray files;
    int fileIndex = 0;
    qint64 offset = 0;
    quint64 generation = 0;
    QString targetPath;
    QElapsedTimer waited;
    int pollDelayMs = 300;
    int pollFailures = 0;
    std::unique_ptr<QSaveFile> file;
    std::unique_ptr<QCryptographicHash> hash;
    bool finished = false;
};

namespace
{

// reportStatus is polled after 300 ms, then every 1.5 times longer up to 2 s; three failed polls in a row
// end the transfer.
constexpr int ReportPollMaxMs = 2000;
constexpr int ReportPollFailureLimit = 3;
constexpr int ReportHostMessageLimit = 400;

// The host sends the readable names it chose: <base>.json, <base>.pdf and manifest.json.
bool validReportFileEntry(const QJsonObject& file, const QString& expectedName)
{
    const auto size = file.value("size").toDouble(-1);
    const auto hash = file.value("sha256").toString().toLatin1();
    return file.value("name").toString() == expectedName && size > 0 && size <= 16 * 1024 * 1024 &&
           size == double(qint64(size)) && hash.size() == 64 && QByteArray::fromHex(hash).size() == 32 &&
           QByteArray::fromHex(hash).toHex() == hash;
}

bool validReportFiles(const QJsonArray& files, const QString& folder, QString& pdfName)
{
    if (files.size() != 3 || !report::isSafeFileName(folder))
        return false;
    const auto snapshotName = files.at(0).toObject().value("name").toString();
    pdfName = files.at(1).toObject().value("name").toString();
    const auto base = snapshotName.chopped(qMin<qsizetype>(5, snapshotName.size()));
    return report::isSafeFileName(snapshotName) && snapshotName.endsWith(".json") && snapshotName != "manifest.json" &&
           pdfName == base + ".pdf" && report::isSafeFileName(pdfName) &&
           validReportFileEntry(files.at(0).toObject(), snapshotName) &&
           validReportFileEntry(files.at(1).toObject(), pdfName) &&
           validReportFileEntry(files.at(2).toObject(), "manifest.json");
}

} // namespace

Client::Client(Settings* settings, QObject* parent)
    : QObject(parent), m_network(), m_settings(settings), m_timer(), m_sourceList(nullptr), m_servers(), m_items(),
      m_onRequest(false), m_updateCounter(0), m_needUpdate()
{
    m_workspaceSnapshotView = new WorkspaceSnapshot(this);
    connect(&m_network, &Network::datagramReceived, this, &Client::processData);
    m_timer.setInterval(TIMER_INTERVAL);
    connect(this, &Client::newRemoteItem, this, &Client::appendItem, Qt::QueuedConnection);
    connect(&m_timer, &QTimer::timeout, this, &Client::sendRequests);
    m_retryTimer.setSingleShot(true);
    m_retryTimer.setInterval(3000);
    connect(&m_retryTimer, &QTimer::timeout, this, [this]() {
        if (m_active && !m_pairingCode.isEmpty())
            connectHost(m_peerAddress, m_peerPort, m_pairingCode);
    });
    m_workspaceTimer.setInterval(2000);
    connect(&m_workspaceTimer, &QTimer::timeout, this, &Client::requestWorkspace);
    m_settingsTimer.setInterval(2000);
    connect(&m_settingsTimer, &QTimer::timeout, this, [this]() {
        if (m_connectionState != "connected")
            return;
        const auto items = m_items.values();
        if (items.isEmpty())
            return;
        m_settingsCursor %= items.size();
        const auto item = items.at(m_settingsCursor++);
        if (item && item->serverId() == m_peerId)
            requestChanged(item);
    });
}

Client::~Client()
{
    stop();
    reset();
}

void Client::setSourceList(const std::shared_ptr<SourceList>& list)
{
    m_sourceList = list;
}

bool Client::start()
{
    if (m_active)
        return true;
    if (m_discoveryEnabled && !m_network.bindUDP()) {
        setConnectionState("offline", m_network.lastError());
        return false;
    }
    m_active = true;
    m_timer.start();
    emit activeChanged();
    return true;
}

void Client::stop()
{
    m_timer.stop();
    m_retryTimer.stop();
    m_workspaceTimer.stop();
    m_settingsTimer.stop();
    ++m_connectionGeneration;
    m_network.unbindUDP();
    m_active = false;
    setConnectionState("offline");
    emit activeChanged();
}

bool Client::active() const
{
    return m_active;
}

void Client::setActive(bool state)
{
    if (active() && !state) {
        stop();
    }
    if (!active() && state) {
        start();
    }
}

void Client::reset()
{
    auto restart = m_active;
    stop();

    const auto items = m_items.values();
    for (const auto& item : items) {
        if (item && m_sourceList)
            m_sourceList->removeItem(std::static_pointer_cast<Abstract::Source>(item), true);
    }
    m_items.clear();
    m_needUpdate.clear();

    if (restart) {
        start();
    }
}

void Client::setConnectionState(const QString& state, const QString& error)
{
    if (m_connectionState == state && m_lastError == error)
        return;
    const bool lostConnection = m_connectionState == "connected" && state != "connected";
    m_connectionState = state;
    m_lastError = error;
    if (lostConnection)
        markRecordingCommandsUnknown();
    emit connectionStateChanged();
}

QVariantList Client::hosts() const
{
    QVariantList result;
    for (auto* host : m_hosts)
        result.append(QVariant::fromValue(static_cast<QObject*>(host)));
    return result;
}

QQmlListProperty<Client> Client::hostEntries()
{
    return {this, &m_hosts,
            [](QQmlListProperty<Client>* list) { return static_cast<QList<Client*>*>(list->data)->size(); },
            [](QQmlListProperty<Client>* list, qsizetype index) {
                return static_cast<QList<Client*>*>(list->data)->at(index);
            }};
}

bool Client::loadSavedHosts(const QString& directory)
{
    if (m_hostOwner || !m_hosts.isEmpty() || directory.isEmpty())
        return false;
    m_pairingDirectory = directory;
    QByteArray contents;
    bool exists = false;
    QString error;
    if (!Identity::readPrivateFile(directory, QStringLiteral("client-pairings.json"), contents, exists, error)) {
        setConnectionState("offline", error);
        return false;
    }
    if (!exists)
        return true;
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(contents, &parseError);
    const auto entries = document.array();
    if (parseError.error != QJsonParseError::NoError || !document.isArray() || entries.size() > 8) {
        setConnectionState("offline", tr("Saved remote pairings are invalid."));
        return false;
    }
    QSet<QString> endpoints;
    for (const auto& value : entries) {
        const auto entry = value.toObject();
        const auto host = entry.value("host").toString();
        const auto port = entry.value("port").toInt();
        PairingCode pairing;
        const auto endpoint = host.toCaseFolded() + QLatin1Char(':') + QString::number(port);
        if (!value.isObject() || host.trimmed() != host || host.isEmpty() || host.size() > 255 || port < 1 ||
            port > 65535 || endpoints.contains(endpoint) ||
            !Identity::parsePairingCode(entry.value("code").toString(), pairing)) {
            setConnectionState("offline", tr("Saved remote pairings are invalid."));
            return false;
        }
        endpoints.insert(endpoint);
    }
    for (const auto& value : entries) {
        const auto entry = value.toObject();
        addHost(entry.value("host").toString(), entry.value("port").toInt(), entry.value("code").toString());
        m_hosts.last()->m_authenticatedPairing = true;
    }
    return true;
}

bool Client::persistHosts(Client* excluded)
{
    if (m_pairingDirectory.isEmpty())
        return true;
    QJsonArray entries;
    for (const auto* peer : std::as_const(m_hosts)) {
        if (peer != excluded && peer->m_authenticatedPairing)
            entries.append(
                QJsonObject{{"host", peer->m_peerAddress}, {"port", peer->m_peerPort}, {"code", peer->m_pairingCode}});
    }
    QString error;
    if (!Identity::savePrivateFile(m_pairingDirectory, QStringLiteral("client-pairings.json"),
                                   QJsonDocument(entries).toJson(QJsonDocument::Compact), error)) {
        setConnectionState("offline", error);
        return false;
    }
    return true;
}

void Client::addHost(const QString& host, int port, const QString& pairingCode)
{
    PairingCode pairing;
    if (m_hostOwner || host.trimmed().isEmpty() || port < 1 || port > 65535 ||
        !Identity::parsePairingCode(pairingCode.trimmed(), pairing)) {
        setConnectionState("offline", tr("Enter a host, port and valid pairing code."));
        return;
    }
    for (auto* peer : std::as_const(m_hosts)) {
        if (peer->m_peerAddress.compare(host.trimmed(), Qt::CaseInsensitive) == 0 && peer->m_peerPort == port) {
            if (peer->m_authenticatedPairing && peer->m_pairingCode != pairingCode.trimmed()) {
                setConnectionState("offline", tr("Forget the saved pairing before pairing this host again."));
                return;
            }
            selectHost(peer);
            peer->connectHost(host, port, pairingCode);
            return;
        }
    }
    if (m_hosts.size() >= 8) {
        setConnectionState("offline", tr("The maximum number of remote hosts is connected."));
        return;
    }
    auto* peer = new Client(m_settings, this);
    peer->m_hostOwner = this;
    peer->setDiscoveryEnabled(false);
    peer->setSourceList(m_sourceList);
    m_hosts.append(peer);
    emit hostsChanged();
    selectHost(peer);
    peer->connectHost(host, port, pairingCode);
}

void Client::selectHost(QObject* host)
{
    auto* peer = qobject_cast<Client*>(host);
    if (peer && !m_hosts.contains(peer))
        return;
    if (m_selectedHost == peer)
        return;
    m_selectedHost = peer;
    emit selectedHostChanged();
}

void Client::removeHost(QObject* host)
{
    auto* peer = qobject_cast<Client*>(host);
    if (!peer || !m_hosts.contains(peer) || !persistHosts(peer))
        return;
    m_hosts.removeOne(peer);
    if (m_selectedHost == peer)
        selectHost(m_hosts.isEmpty() ? nullptr : m_hosts.first());
    peer->stop();
    peer->reset();
    peer->deleteLater();
    emit hostsChanged();
}

void Client::disconnectHost(QObject* host)
{
    auto* peer = qobject_cast<Client*>(host);
    if (peer && m_hosts.contains(peer)) {
        peer->stop();
        peer->reset();
        peer->m_workspaceSnapshotView->clear();
        emit peer->workspaceSnapshotChanged();
    }
}

void Client::reconnectHost(QObject* host)
{
    auto* peer = qobject_cast<Client*>(host);
    if (peer && m_hosts.contains(peer))
        peer->connectHost(peer->m_peerAddress, peer->m_peerPort, peer->m_pairingCode);
}

void Client::connectHost(const QString& host, int port, const QString& code)
{
    PairingCode pairing;
    if (host.trimmed().isEmpty() || port < 1 || port > 65535 || !Identity::parsePairingCode(code.trimmed(), pairing)) {
        setConnectionState("offline", tr("Enter a host, port and valid pairing code."));
        return;
    }
    if (!m_active && !start())
        return;
    m_workspaceAge.invalidate();
    if (m_peerAddress != host.trimmed() || m_peerPort != port) {
        m_workspaceSnapshotView->clear();
        emit workspaceSnapshotChanged();
    }
    m_peerAddress = host.trimmed();
    m_peerPort = port;
    m_pairingCode = code.trimmed();
    m_retryTimer.stop();
    const auto generation = ++m_connectionGeneration;
    m_onRequest = false;
    m_workspaceRequest = false;
    for (auto it = m_needUpdate.begin(); it != m_needUpdate.end(); ++it) {
        if (it.value() == ON_UPDATE)
            it.value() = READY_FOR_UPDATE;
    }
    m_network.setPeerCredentials(pairing.fingerprint, pairing.secret);
    setConnectionState("connecting");
    const auto context = std::shared_ptr<QObject>(this, [](QObject*) {});
    Network::responseErrorCallbacks callbacks = {
        context,
        [this, generation](const QByteArray& data) {
            if (generation != m_connectionGeneration || !m_active)
                return;
            const auto response = QJsonDocument::fromJson(data).object();
            const auto id = QUuid(response.value("uuid").toString());
            if (response.value("message").toString() != "hello" ||
                response.value("protocolVersion").toInt() != PROTOCOL_VERSION || id.isNull()) {
                setConnectionState("offline", tr("The peer returned an invalid response."));
                return;
            }
            if (m_hostOwner) {
                for (auto* other : std::as_const(m_hostOwner->m_hosts)) {
                    if (other != this && other->m_peerId == id) {
                        setConnectionState("offline", tr("This server is already connected as another host."));
                        return;
                    }
                }
            }
            if (!m_peerId.isNull() && m_peerId != id && !m_recordingCommands.isEmpty()) {
                m_recordingCommands.clear();
                emit recordingCommandsChanged();
            }
            m_peerId = id;
            m_servers[id] = {QHostAddress(m_peerAddress), m_peerPort};
            m_authenticatedPairing = true;
            if (m_hostOwner && !m_hostOwner->persistHosts())
                setConnectionState("connected", tr("Connected, but the pairing could not be saved securely."));
            else
                setConnectionState("connected");
            m_processingAuthenticated = true;
            processData(QHostAddress(m_peerAddress), m_peerPort, data);
            m_processingAuthenticated = false;
            requestWorkspace();
            m_workspaceTimer.start();
            m_settingsTimer.start();
        },
        [this, generation]() {
            if (generation != m_connectionGeneration || !m_active)
                return;
            setConnectionState("stale", tr("TLS pairing failed or the peer is unreachable."));
            m_retryTimer.start();
        }};
    const auto request = QJsonDocument(QJsonObject{{"message", "hello"}, {"protocolVersion", PROTOCOL_VERSION}})
                             .toJson(QJsonDocument::Compact);
    m_network.sendTCP(request, m_peerAddress, static_cast<quint16>(m_peerPort), callbacks);
}

void Client::requestWorkspace()
{
    if (m_connectionState != "connected" || m_workspaceRequest)
        return;
    m_workspaceRequest = true;
    const auto generation = m_connectionGeneration;
    const auto context = std::shared_ptr<QObject>(this, [](QObject*) {});
    QElapsedTimer requestAge;
    requestAge.start();
    Network::responseErrorCallbacks callbacks{
        context,
        [this, generation, requestAge](const QByteArray& data) {
            if (generation != m_connectionGeneration)
                return;
            m_workspaceRequest = false;
            const auto response = QJsonDocument::fromJson(data).object();
            if (response.value("message").toString() != "workspaceSnapshot" ||
                response.value("protocolVersion").toInt() != PROTOCOL_VERSION)
                return;
            m_workspaceSnapshotView->updateFromJson(response);
            // Count the whole request duration so network latency cannot make old status appear fresh.
            m_workspaceAge = requestAge;
            reconcileRecordingCommands();
            emit workspaceSnapshotChanged();
        },
        [this, generation]() {
            if (generation != m_connectionGeneration)
                return;
            m_workspaceRequest = false;
            setConnectionState("stale", tr("Connection lost; the server recording continues independently."));
            m_retryTimer.start();
        }};
    const auto request =
        QJsonDocument(QJsonObject{{"message", "workspaceSnapshot"}, {"protocolVersion", PROTOCOL_VERSION}})
            .toJson(QJsonDocument::Compact);
    m_network.sendTCP(request, m_peerAddress, static_cast<quint16>(m_peerPort), callbacks);
}

qint64 Client::recordingStatusAgeMs(const QString& measurementId) const
{
    if (m_connectionState != "connected" || !m_workspaceAge.isValid() ||
        m_workspaceSnapshotView->workerState() != QLatin1String("ready"))
        return -1;
    const auto recording = m_workspaceSnapshotView->recordings().forMeasurement(measurementId);
    if (!recording.fresh || !recording.hasStatusAgeMs)
        return -1;
    const auto workerAge = recording.statusAgeMs;
    const auto requestAge = m_workspaceAge.elapsed();
    if (workerAge < 0 || requestAge < 0)
        return -1;
    if (workerAge >= 5000 || requestAge >= 5000)
        return 5000;
    return workerAge + requestAge;
}

QString Client::workspaceCommand(const QString& operation, const QVariantMap& arguments)
{
    if (m_connectionState != "connected" || !m_workspaceSnapshotView->controlEnabled())
        return {};
    const auto measurementId = operation == "startRecording" || operation == "stopRecording"
                                   ? arguments.value("measurementId").toString()
                                   : QString();
    if (!measurementId.isEmpty() && m_recordingCommands.value(measurementId).toMap().value("busy").toBool())
        return {};
    if (operation == "stopRecording") {
        const auto age = recordingStatusAgeMs(measurementId);
        if (age < 0 || age >= 5000)
            return {};
    }
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!measurementId.isEmpty()) {
        m_recordingCommands.insert(measurementId, QVariantMap{{"id", id},
                                                              {"operation", operation},
                                                              {"state", "sending"},
                                                              {"busy", true},
                                                              {"reviewable", false},
                                                              {"message", tr("Sending request...")}});
        emit recordingCommandsChanged();
    }
    const auto generation = m_connectionGeneration;
    const auto context = std::shared_ptr<QObject>(this, [](QObject*) {});
    Network::responseErrorCallbacks callbacks{
        context,
        [this, generation, id, operation, measurementId](const QByteArray& data) {
            if (generation != m_connectionGeneration) {
                const QVariantMap result{{"state", "unknown"}, {"error", tr("Host changed before confirmation.")}};
                finishRecordingCommand(measurementId, id, result);
                emit workspaceCommandFinished(id, result);
                return;
            }
            const auto response = QJsonDocument::fromJson(data).object();
            if (response.value("message") != QJsonValue("workspaceCommandResult") ||
                response.value("protocolVersion").toInt() != PROTOCOL_VERSION ||
                response.value("commandId").toString() != id || response.value("operation").toString() != operation ||
                !QStringList{"pending", "completed", "denied", "rejected"}.contains(
                    response.value("state").toString())) {
                const QVariantMap result{{"state", "unknown"}, {"error", tr("Invalid command response.")}};
                finishRecordingCommand(measurementId, id, result);
                emit workspaceCommandFinished(id, result);
                requestWorkspace();
                return;
            }
            const auto result = response.toVariantMap();
            finishRecordingCommand(measurementId, id, result);
            emit workspaceCommandFinished(id, result);
            requestWorkspace();
        },
        [this, id, measurementId]() {
            const QVariantMap result{
                {"state", "unknown"},
                {"error", tr("Connection lost before confirmation; check the recording status before retrying.")}};
            finishRecordingCommand(measurementId, id, result);
            emit workspaceCommandFinished(id, result);
        }};
    const auto request = QJsonDocument(QJsonObject{{"message", "workspaceCommand"},
                                                   {"protocolVersion", PROTOCOL_VERSION},
                                                   {"commandId", id},
                                                   {"operation", operation},
                                                   {"arguments", QJsonObject::fromVariantMap(arguments)}})
                             .toJson(QJsonDocument::Compact);
    m_network.sendTCP(request, m_peerAddress, static_cast<quint16>(m_peerPort), callbacks);
    return id;
}

void Client::markRecordingCommandsUnknown()
{
    bool changed = false;
    for (auto it = m_recordingCommands.begin(); it != m_recordingCommands.end(); ++it) {
        auto command = it.value().toMap();
        if (!command.value("busy").toBool())
            continue;
        command["state"] = "unknown";
        command["reviewable"] = false;
        command["message"] = tr("Connection lost before confirmation; check the recording status before retrying.");
        it.value() = command;
        changed = true;
    }
    if (changed)
        emit recordingCommandsChanged();
}

void Client::finishRecordingCommand(const QString& measurementId, const QString& id, const QVariantMap& response)
{
    auto command = m_recordingCommands.value(measurementId).toMap();
    const auto previousState = command.value("state").toString();
    if (command.value("id").toString() != id ||
        (previousState != "sending" && previousState != "unknown" && previousState != "acknowledged"))
        return;
    const auto state = response.value("state").toString();
    const auto error = response.value("error").toString();
    command["state"] = state;
    command["busy"] = state == "pending" || state == "unknown";
    command["reviewable"] = false;
    command["message"] =
        state == "pending" ? tr("Request queued; awaiting worker confirmation.")
        : state == "unknown"
            ? (error.isEmpty() ? tr("Remote result unknown; check the recording status before retrying.") : error)
        : error.isEmpty() ? state
                          : error;
    m_recordingCommands.insert(measurementId, command);
    emit recordingCommandsChanged();
}

void Client::reconcileRecordingCommands()
{
    const auto& recordings = m_workspaceSnapshotView->recordings();
    QSet<QString> measurements;
    for (const auto* measurement : m_workspaceSnapshotView->measurementObjects())
        measurements.insert(measurement->id());
    const bool workerReady = m_workspaceSnapshotView->workerState() == QLatin1String("ready");
    bool changed = false;
    for (auto it = m_recordingCommands.begin(); it != m_recordingCommands.end();) {
        auto command = it.value().toMap();
        if (!command.value("busy").toBool() && !measurements.contains(it.key())) {
            it = m_recordingCommands.erase(it);
            changed = true;
            continue;
        }
        const auto previous = command;
        const auto state = command.value("state").toString();
        if (state != "pending" && state != "unknown" && state != "acknowledged") {
            ++it;
            continue;
        }
        const auto recording = recordings.forMeasurement(it.key());
        const auto& workerState = recording.state;
        const auto& pending = recording.pendingCommand;
        const auto recordingAge = recordingStatusAgeMs(it.key());
        if (state == "pending" && !workerReady) {
            command["state"] = "unknown";
            command["reviewable"] = false;
            command["message"] =
                tr("Worker connection lost before confirmation; check the recording status before retrying.");
        } else if (workerReady && recordingAge >= 0 && recordingAge < 5000 && !workerState.isEmpty() &&
                   workerState != "starting" &&
                   (command.value("operation").toString() != "stopRecording" || workerState != "recording")) {
            command["state"] = "confirmed";
            command["busy"] = false;
            command["reviewable"] = false;
            command["message"] = tr("Worker status: %1").arg(workerState);
        } else if (state == "pending" && workerReady && pending.isEmpty() && !recording.lastError.isEmpty()) {
            command["state"] = "failed";
            command["busy"] = false;
            command["message"] = recording.lastError;
        } else if (state == "unknown") {
            command["reviewable"] = workerReady && pending != "measurement-start" && pending != "measurement-stop";
        }
        if (command != previous) {
            it.value() = command;
            changed = true;
        }
        ++it;
    }
    if (changed)
        emit recordingCommandsChanged();
}

bool Client::acknowledgeUnknownRecordingCommand(const QString& measurementId)
{
    auto command = m_recordingCommands.value(measurementId).toMap();
    if (command.value("state").toString() != "unknown" || !command.value("reviewable").toBool() ||
        m_connectionState != "connected" || !m_workspaceAge.isValid() || m_workspaceAge.elapsed() >= 5000 ||
        m_workspaceSnapshotView->workerState() != QLatin1String("ready"))
        return false;
    command["state"] = "acknowledged";
    command["busy"] = false;
    command["reviewable"] = false;
    command["message"] = tr("Previous request unconfirmed. Verify the recording status before retrying.");
    m_recordingCommands.insert(measurementId, command);
    emit recordingCommandsChanged();
    return true;
}

QString Client::recordingTimeline(const QString& measurementId, const QString& measurementPointId, double fromSeconds,
                                  double toSeconds)
{
    if (m_connectionState != "connected" || QUuid(measurementId).isNull() || QUuid(measurementPointId).isNull() ||
        !std::isfinite(fromSeconds) || !std::isfinite(toSeconds) || fromSeconds < 0 || toSeconds <= fromSeconds)
        return {};
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto generation = m_connectionGeneration;
    const auto context = std::shared_ptr<QObject>(this, [](QObject*) {});
    Network::responseErrorCallbacks callbacks{
        context,
        [this, generation, id, measurementId, measurementPointId](const QByteArray& data) {
            const auto response = QJsonDocument::fromJson(data).object();
            if (generation != m_connectionGeneration || response.value("message") != QJsonValue("timelineResult") ||
                response.value("protocolVersion").toInt() != PROTOCOL_VERSION ||
                response.value("requestId").toString() != id ||
                response.value("measurementId").toString() != measurementId ||
                response.value("measurementPointId").toString() != measurementPointId ||
                !response.value("result").isObject()) {
                emit recordingTimelineFinished(id, {{"error", tr("Invalid timeline response.")}});
                return;
            }
            emit recordingTimelineFinished(id, response.value("result").toObject().toVariantMap());
        },
        [this, id]() { emit recordingTimelineFinished(id, {{"error", tr("Timeline request failed.")}}); }};
    const auto request = QJsonDocument(QJsonObject{{"message", "recordingTimeline"},
                                                   {"protocolVersion", PROTOCOL_VERSION},
                                                   {"requestId", id},
                                                   {"measurementId", measurementId},
                                                   {"measurementPointId", measurementPointId},
                                                   {"fromSeconds", fromSeconds},
                                                   {"toSeconds", toSeconds}})
                             .toJson(QJsonDocument::Compact);
    m_network.sendTCP(request, m_peerAddress, static_cast<quint16>(m_peerPort), callbacks);
    return id;
}

QString Client::exportReport(const QString& measurementId, const QUrl& directory, const QString& language,
                             bool recorded, const QString& layoutId)
{
    const QFileInfo target(directory.toLocalFile());
    if (m_connectionState != "connected" || QUuid(measurementId).isNull() || !directory.isLocalFile() ||
        directory.hasQuery() || directory.hasFragment() || !target.isAbsolute() || !target.isDir() ||
        !report::isAvailableLanguage(language) || layoutId.isEmpty())
        return {};
    const auto download = std::make_shared<ReportDownload>();
    download->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    download->generation = m_connectionGeneration;
    download->targetPath = target.canonicalFilePath();
    download->waited.start();
    m_reportDownloads.insert(download->id, download);
    const auto context = std::shared_ptr<QObject>(this, [](QObject*) {});
    Network::responseErrorCallbacks callbacks{
        context,
        [this, download](const QByteArray& data) {
            const auto response = QJsonDocument::fromJson(data).object();
            const auto transferId = QUuid(response.value("transferId").toString());
            if (download->finished) {
                if (download->generation == m_connectionGeneration && !transferId.isNull())
                    endReportTransfer(transferId.toString(QUuid::WithoutBraces));
                return;
            }
            if (download->generation != m_connectionGeneration)
                return finishReport(download, tr("Host changed during report transfer."));
            if (response.value("message") == QJsonValue("error") && !response.value("string").toString().isEmpty())
                return finishReport(download, response.value("string").toString().left(ReportHostMessageLimit));
            if (response.value("message") != QJsonValue("reportBegin") ||
                response.value("protocolVersion").toInt() != PROTOCOL_VERSION ||
                response.value("state") != QJsonValue("pending") || transferId.isNull())
                return finishReport(download, tr("The server did not provide a valid report."));
            download->transferId = transferId.toString(QUuid::WithoutBraces);
            scheduleReportPoll(download);
        },
        [this, download]() { finishReport(download, tr("Report request failed or connection was lost.")); }};
    const auto request = QJsonDocument(QJsonObject{{"message", "reportBegin"},
                                                   {"protocolVersion", PROTOCOL_VERSION},
                                                   {"measurementId", measurementId},
                                                   {"language", language},
                                                   {"recorded", recorded},
                                                   {"layoutId", layoutId}})
                             .toJson(QJsonDocument::Compact);
    m_network.sendTCP(request, m_peerAddress, static_cast<quint16>(m_peerPort), callbacks);
    return download->id;
}

bool Client::cancelReportExport(const QString& requestId)
{
    const auto download = m_reportDownloads.value(requestId);
    if (!download || download->finished)
        return false;
    finishReport(download, tr("The report export was cancelled."));
    return true;
}

void Client::scheduleReportPoll(const std::shared_ptr<ReportDownload>& download)
{
    QTimer::singleShot(download->pollDelayMs, this, [this, download]() { pollReport(download); });
    download->pollDelayMs = std::min(ReportPollMaxMs, download->pollDelayMs * 3 / 2);
}

// Asks the host whether the export of the transfer finished; a pending answer schedules the next poll.
void Client::pollReport(const std::shared_ptr<ReportDownload>& download)
{
    if (download->finished)
        return;
    if (download->generation != m_connectionGeneration || m_connectionState != "connected")
        return finishReport(download, tr("Connection lost during report transfer."));
    if (download->waited.hasExpired(m_reportWaitLimitMs))
        return finishReport(download, tr("The host did not finish the report in time."));
    const auto context = std::shared_ptr<QObject>(this, [](QObject*) {});
    Network::responseErrorCallbacks callbacks{
        context,
        [this, download](const QByteArray& data) {
            if (download->finished)
                return;
            if (download->generation != m_connectionGeneration)
                return finishReport(download, tr("Host changed during report transfer."));
            const auto response = QJsonDocument::fromJson(data).object();
            const auto state = response.value("state").toString();
            if (response.value("message") != QJsonValue("reportStatus") ||
                response.value("protocolVersion").toInt() != PROTOCOL_VERSION ||
                response.value("transferId").toString() != download->transferId)
                return finishReport(download, tr("The server did not provide a valid report."));
            download->pollFailures = 0;
            if (state == "pending")
                return scheduleReportPoll(download);
            if (state == "failed") {
                const auto error = response.value("error").toString().left(ReportHostMessageLimit);
                return finishReport(download, error.isEmpty() ? tr("The host could not export the report.") : error);
            }
            if (state != "ready")
                return finishReport(download, tr("The server did not provide a valid report."));
            startReportDownload(download, response);
        },
        [this, download]() {
            if (download->finished)
                return;
            if (++download->pollFailures >= ReportPollFailureLimit)
                return finishReport(download, tr("Report request failed or connection was lost."));
            scheduleReportPoll(download);
        }};
    const auto request = QJsonDocument(QJsonObject{{"message", "reportStatus"},
                                                   {"protocolVersion", PROTOCOL_VERSION},
                                                   {"transferId", download->transferId}})
                             .toJson(QJsonDocument::Compact);
    m_network.sendTCP(request, m_peerAddress, static_cast<quint16>(m_peerPort), callbacks);
}

void Client::startReportDownload(const std::shared_ptr<ReportDownload>& download, const QJsonObject& status)
{
    const auto reportId = QUuid(status.value("reportId").toString());
    const auto files = status.value("files").toArray();
    const auto folderName = status.value("folder").toString();
    if (reportId.isNull() || !validReportFiles(files, folderName, download->pdfName))
        return finishReport(download, tr("The server did not provide a valid report."));
    download->files = files;
    download->folder = report::claimUniqueDirectory(download->targetPath, folderName,
                                                    [](const QString& path) { return QDir().mkdir(path); });
    if (download->folder.isEmpty())
        return finishReport(download, tr("Cannot create the selected report directory."));
    requestReportChunk(download);
}

void Client::endReportTransfer(const QString& transferId)
{
    const auto context = std::shared_ptr<QObject>(this, [](QObject*) {});
    Network::responseErrorCallbacks callbacks{context, [](const QByteArray&) {}, []() {}};
    const auto request =
        QJsonDocument(
            QJsonObject{{"message", "reportEnd"}, {"protocolVersion", PROTOCOL_VERSION}, {"transferId", transferId}})
            .toJson(QJsonDocument::Compact);
    m_network.sendTCP(request, m_peerAddress, static_cast<quint16>(m_peerPort), callbacks);
}

void Client::finishReport(const std::shared_ptr<ReportDownload>& download, const QString& error)
{
    if (std::exchange(download->finished, true))
        return;
    m_reportDownloads.remove(download->id);
    download->file.reset();
    if (!error.isEmpty() && !download->folder.isEmpty())
        QDir(download->folder).removeRecursively();
    if (!download->transferId.isEmpty() && download->generation == m_connectionGeneration)
        endReportTransfer(download->transferId);
    emit reportExportFinished(
        download->id,
        !error.isEmpty()
            ? QVariantMap{{"error", error}}
            : QVariantMap{{"directory", QUrl::fromLocalFile(download->folder)},
                          {"pdf", QUrl::fromLocalFile(QDir(download->folder).filePath(download->pdfName))}});
}

void Client::requestReportChunk(const std::shared_ptr<ReportDownload>& download)
{
    if (download->generation != m_connectionGeneration || m_connectionState != "connected")
        return finishReport(download, tr("Connection lost during report transfer."));
    if (download->fileIndex >= download->files.size())
        return finishReport(download);
    const auto metadata = download->files.at(download->fileIndex).toObject();
    const auto name = metadata.value("name").toString();
    const auto size = qint64(metadata.value("size").toDouble());
    if (!download->file) {
        download->file = std::make_unique<QSaveFile>(QDir(download->folder).filePath(name));
        download->file->setDirectWriteFallback(false);
        download->hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
        if (!download->file->open(QIODevice::WriteOnly))
            return finishReport(download, tr("Cannot write the report in the selected directory."));
    }
    const auto offset = download->offset;
    const auto context = std::shared_ptr<QObject>(this, [](QObject*) {});
    Network::responseErrorCallbacks callbacks{
        context,
        [this, download, name, size, offset, metadata](const QByteArray& data) {
            if (download->generation != m_connectionGeneration)
                return finishReport(download, tr("Host changed during report transfer."));
            const auto response = QJsonDocument::fromJson(data).object();
            const auto encoded = response.value("data").toString().toLatin1();
            const auto bytes = QByteArray::fromBase64(encoded, QByteArray::AbortOnBase64DecodingErrors);
            if (response.value("message") != QJsonValue("reportChunk") ||
                response.value("protocolVersion").toInt() != PROTOCOL_VERSION ||
                response.value("transferId").toString() != download->transferId ||
                response.value("name").toString() != name || response.value("offset") != QJsonValue(double(offset)) ||
                bytes.isEmpty() || bytes.size() > 64 * 1024 || offset + bytes.size() > size ||
                bytes.toBase64() != encoded)
                return finishReport(download, tr("The server returned an invalid report chunk."));
            if (download->file->write(bytes) != bytes.size())
                return finishReport(download, tr("Cannot write the report chunk."));
            download->hash->addData(bytes);
            download->offset += bytes.size();
            if (download->offset == size) {
                if (download->hash->result().toHex() != metadata.value("sha256").toString().toLatin1() ||
                    !download->file->commit())
                    return finishReport(download, tr("The report hash did not match or the file could not be saved."));
                download->file.reset();
                download->hash.reset();
                download->offset = 0;
                ++download->fileIndex;
            }
            requestReportChunk(download);
        },
        [this, download]() { finishReport(download, tr("Report transfer failed or connection was lost.")); }};
    const auto request = QJsonDocument(QJsonObject{{"message", "reportChunk"},
                                                   {"protocolVersion", PROTOCOL_VERSION},
                                                   {"transferId", download->transferId},
                                                   {"name", name},
                                                   {"offset", double(offset)}})
                             .toJson(QJsonDocument::Compact);
    m_network.sendTCP(request, m_peerAddress, static_cast<quint16>(m_peerPort), callbacks);
}

QStringList Client::generatorsList() const
{
    QStringList list;
    list << "Local";
    for (auto&& generator : m_generators) {
        if (generator) {
            list << generator->host();
        }
    }
    return list;
}

void Client::selectGenerator(const QString& name)
{
    for (auto&& generator : m_generators) {
        if (generator && (generator->host() == name)) {
            setControlledGenerator(generator);
            return;
        }
    }
    setControlledGenerator({});
}

void Client::sendRequests()
{
    if (m_onRequest || !m_sourceList || m_connectionState != "connected") {
        return;
    }
    for (const auto& item : m_items)
        requestUpdate(item);
    auto guard = m_sourceList->lock();
    std::shared_ptr<Item> updateItem;
    UpdateKey minUpdate = READY_FOR_UPDATE;
    SourceKey minUpdateKey;

    for (auto& key : m_needUpdate.keys()) {
        auto item = m_items.value(key, nullptr);
        auto updateValue = m_needUpdate.value(key, READY_FOR_UPDATE);

        if (item && item->serverId() == m_peerId && item->active() && updateValue < minUpdate) {
            minUpdateKey = key;
            minUpdate = updateValue;
            updateItem = item;
        }
    }

    if (updateItem) {
        m_needUpdate[minUpdateKey] = ON_UPDATE;
        m_onRequest = true;
        requestData(updateItem);
    }
}

void Client::sendCommand(const std::shared_ptr<Item>& item, QString command, QVariant arg)
{
    Network::responseCallback onAnswer = [](const QByteArray&) {};

    if (item) {
        QJsonObject object;
        object["name"] = command;

        switch (metaTypeId(arg)) {
        case QMetaType::UnknownType:
            break;
        case QMetaType::Float:
        case QMetaType::Double:
            object["argType"] = "float";
            object["argValue"] = arg.toFloat();
            break;

        default:
            qDebug() << "unknown type: " << arg.typeName();
        }
        requestSource(item, "command", onAnswer, {}, object);
    }
}

void Client::appendItem(const QUuid& serverId, const QUuid& sourceId, const QString& objectName, const QString& host,
                        const QUuid groupId)
{
    auto item = addItem(serverId, sourceId, objectName, host, groupId);
    requestChanged(item);
    requestUpdate(item);
}

std::shared_ptr<Item> Client::addItem(const QUuid& serverId, const QUuid& sourceId, const QString& objectName,
                                      const QString& host, const QUuid groupId)
{
    std::shared_ptr<Item> item;
    if (objectName == "Input") {
        item = std::make_shared<remote::InputItem>();
    } else if (objectName == "Stored") {
        item = std::make_shared<remote::StoredItem>();
    } else if (objectName == "Group") {
        item = std::make_shared<remote::GroupItem>();
    } else {
        item = std::make_shared<remote::Item>();
    }
    item->setServerId(serverId);
    item->setSourceId(sourceId);
    item->setHost(host);

    connect(this, &Client::dataError, item.get(), &Item::dataError);
    connect(this, &Client::dataReceived, item.get(), &Item::dataReceived);

    connect(item.get(), &Item::updateData, this, [=]() { requestUpdate(item); });
    connect(item.get(), &Item::localChanged, this, [=](QString propertyName) { sendUpdate(item, propertyName); });
    connect(item.get(), &Item::sendCommand, this, [=](QString name, QVariant arg) { sendCommand(item, name, arg); });
    connect(
        item.get(), &Item::beforeDestroy, this,
        [=]() {
            const SourceKey key{serverId, sourceId};
            m_items.remove(key);
            m_needUpdate.remove(key);
        },
        Qt::DirectConnection);

    item->connectProperties();
    SourceList* targetSource = m_sourceList.get();
    if (!groupId.isNull()) {
        auto groupItem = std::dynamic_pointer_cast<remote::GroupItem>(m_items.value({serverId, groupId}, nullptr));
        if (groupItem) {
            targetSource = groupItem->sourceList();
        }
    }
    targetSource->appendItem(Shared::Source{item});
    m_items[{serverId, sourceId}] = item;

    return item;
}

template <typename ItemType> void Client::sendUpdate(const std::shared_ptr<ItemType>& item, QString propertyName)
{
    Network::responseCallback onAnswer = [](const QByteArray&) {};

    if (item) {
        requestSource(item, "update", onAnswer, {}, item->metaJsonObject(propertyName));
    }
}

void Client::processData(QHostAddress senderAddress, [[maybe_unused]] int senderPort, const QByteArray& data)
{
    auto document = QJsonDocument::fromJson(data);
    if (document.isNull() || !document.isObject() || document.object().value("api").toString() != "OpenForkMeasure" ||
        document.object().value("protocolVersion").toInt() != PROTOCOL_VERSION) {
        return;
    }
    auto serverId = QUuid::fromString(document["uuid"].toString());
    auto time = document["time"].toString();
    auto host = document["host"].toString();
    Q_UNUSED(time)

    if (document["message"].toString() == "hello") {
        auto port = document["port"].toInt();
        if (!m_processingAuthenticated) {
            if (port > 0 && port <= 65535) {
                const auto discovered = senderAddress.toString() + ":" + QString::number(port);
                if (m_discoveredHosts != discovered) {
                    m_discoveredHosts = discovered;
                    emit discoveredHostsChanged();
                }
            }
            return;
        }
        m_servers[serverId] = {senderAddress, port};

        if (document["sources"].isArray()) {
            auto sources = document["sources"].toArray();
            for (int i = 0; i < sources.count(); i++) {
                auto sourceObject = sources[i].toObject();
                auto sourceUuid = QUuid::fromString(sourceObject["uuid"].toString());
                auto sourceObjectName = sourceObject["objectName"].toString();

                if (m_items.find({serverId, sourceUuid}) == m_items.end()) {
                    appendItem(serverId, sourceUuid, sourceObjectName, host);
                }
            }
        }

        auto generatorUuid = QUuid::fromString(document["generator"].toString());
        if (!generatorUuid.isNull()) {
            if (m_generators.find(serverId) == m_generators.end()) {
                auto generator = std::make_shared<GeneratorRemote>(this);
                generator->setServerId(serverId);
                generator->setSourceId(generatorUuid);
                generator->setHost(host);

                connect(this, &Client::dataError, generator.get(), &GeneratorRemote::dataError);

                connect(generator.get(), &GeneratorRemote::localChanged, this,
                        [=](QString propertyName) { sendUpdate(generator, propertyName); });

                generator->connectProperties();
                m_generators[serverId] = generator;
                emit generatorsListChanged();
            } else {
                m_generators[serverId]->setState(GeneratorRemote::AVAILABLE);
            }
        } else if (m_generators.find(serverId) != m_generators.end()) {
            m_generators.remove(serverId);
            emit generatorsListChanged();
        }

        return;
    }

    if (!m_processingAuthenticated)
        return;

    if (!document["source"].toString().isNull()) {
        auto sourceId = QUuid::fromString(document["source"].toString());
        auto message = document["message"].toString();
        const SourceKey key{serverId, sourceId};
        auto item = m_items.value(key, nullptr);
        if (!m_sourceList) {
            return;
        }

        if (message == "added" && !item) {
            auto data = document["data"].toObject();
            auto groupUuid = QUuid::fromString(data["group"].toString());
            item = addItem(serverId, sourceId, document["objectName"].toString(), host, groupUuid);
            requestChanged(item);
            requestUpdate(item);
        }

        if (item && message == "removed") {
            m_sourceList->removeItem(item->uuid());
            m_items[key] = nullptr;
            m_needUpdate[key] = READY_FOR_UPDATE;
        }

        if (item && message == "changed") {
            requestChanged(item);
        }

        if (item && message == "readyRead") {
            requestUpdate(item);
        }

        if (item && message == "levels") {
            item->setLevels(document["data"].toObject());
        }
        return;
    }

    if (document["message"].toString() == "generator_changed") {
        if (m_generators.find(serverId) != m_generators.end()) {
            requestGenearatorChanged(m_generators[serverId]);
        }
    }
}

void Client::requestUpdate(const std::shared_ptr<Item>& item)
{
    if (item && item->active()) {
        const SourceKey key{item->serverId(), item->sourceId()};
        if (m_needUpdate.value(key, READY_FOR_UPDATE) == READY_FOR_UPDATE) {
            m_needUpdate[key] = ++m_updateCounter;
        }
    }
}

void Client::requestChanged(const std::shared_ptr<Item>& item)
{
    const auto generation = m_connectionGeneration;
    Network::responseCallback onAnswer = [item, this, generation](const QByteArray& data) {
        auto document = QJsonDocument::fromJson(data).object();
        if (generation != m_connectionGeneration || document.value("message") != QJsonValue("sourceSettings") ||
            document.value("protocolVersion").toInt() != PROTOCOL_VERSION ||
            QUuid(document.value("uuid").toString()) != item->sourceId())
            return;
        item->setEventSilence(true);
        item->setOriginalActive(document["active"].toBool());

        auto metaObject = item->metaObject();
        for (auto& field : document.keys()) {
            if (field == "objectName" || field == "active") {
                continue;
            }

            if (field == "sources") {
                if (auto groupItem = std::dynamic_pointer_cast<GroupItem>(item)) {
                    auto sources = document["sources"].toArray();
                    for (int i = 0; i < sources.count(); i++) {
                        auto sourceObject = sources[i].toObject();
                        auto sourceUuid = QUuid::fromString(sourceObject["uuid"].toString());
                        auto sourceObjectName = sourceObject["objectName"].toString();
                        if (m_items.find({groupItem->serverId(), sourceUuid}) == m_items.end()) {
                            emit newRemoteItem(groupItem->serverId(), sourceUuid, sourceObjectName, groupItem->host(),
                                               groupItem->sourceId());
                        }
                    }
                }
            }

            auto index = metaObject->indexOfProperty(field.toStdString().c_str());
            if (index == -1) {
                continue;
            }
            auto property = metaObject->property(index);

            switch (metaTypeId(property)) {
            case QMetaType::Bool:
                property.write(item.get(), document[field].toBool());
                break;

            case QMetaType::UInt:
            case QMetaType::Int:
            case QMetaType::Long:
                property.write(item.get(), document[field].toInt());
                break;


            case QMetaType::Float:
            case QMetaType::Double:
                property.write(item.get(), document[field].toDouble());
                break;

            case QMetaType::QString:
                property.write(item.get(), document[field].toString());
                break;

            case QMetaType::QColor: {
                auto colorObject = document[field].toObject();
                QColor color(colorObject["red"].toInt(0), colorObject["green"].toInt(0), colorObject["blue"].toInt(0),
                             colorObject["alpha"].toInt(1));
                property.write(item.get(), color);
                break;
            }
            case QMetaType::User: {
                property.write(item.get(), document[field].toInt());
                break;
            }
            default:;
            }
        }

        item->setEventSilence(false);
    };
    requestSource(item, "requestChanged", onAnswer, {});
}

void Client::requestGenearatorChanged(const SharedGeneratorRemote& genearator)
{
    Network::responseCallback onAnswer = [genearator](const QByteArray& data) {
        auto document = QJsonDocument::fromJson(data).object();
        genearator->setEventSilence(true);

        auto metaObject = genearator->metaObject();
        for (auto& field : document.keys()) {
            if (field == "objectName") {
                continue;
            }

            auto index = metaObject->indexOfProperty(field.toStdString().c_str());
            if (index == -1) {
                continue;
            }
            auto property = metaObject->property(index);

            switch (metaTypeId(property)) {
            case QMetaType::Bool:
                property.write(genearator.get(), document[field].toBool());
                break;

            case QMetaType::UInt:
            case QMetaType::Int:
            case QMetaType::Long:
                property.write(genearator.get(), document[field].toInt());
                break;


            case QMetaType::Float:
            case QMetaType::Double:
                property.write(genearator.get(), document[field].toDouble());
                break;

            case QMetaType::QString:
                property.write(genearator.get(), document[field].toString());
                break;

            case QMetaType::QColor: {
                auto colorObject = document[field].toObject();
                QColor color(colorObject["red"].toInt(0), colorObject["green"].toInt(0), colorObject["blue"].toInt(0),
                             colorObject["alpha"].toInt(1));
                property.write(genearator.get(), color);
                break;
            }
            case QMetaType::User: {
                property.write(genearator.get(), document[field].toInt());
                break;
            }
            default:;
            }
        }

        genearator->setEventSilence(false);
    };
    requestSource(genearator, "requestChanged", onAnswer, {});
}

void Client::requestData(const std::shared_ptr<Item>& item)
{
    if (!item) {
        return;
    }
    const SourceKey key{item->serverId(), item->sourceId()};
    const auto generation = m_connectionGeneration;
    Network::responseCallback onAnswer = [this, key, item, generation](const QByteArray& data) {
        if (generation != m_connectionGeneration)
            return;
        auto document = QJsonDocument::fromJson(data);
        if (document.isObject() && document["message"].toString() == "sourceData" &&
            QUuid(document["uuid"].toString()) == item->sourceId() && document["ftdata"].isArray() &&
            document["timeData"].isArray() && document["levels"].isObject()) {
            auto frequencyData = document["ftdata"].toArray();
            auto timeData = document["timeData"].toArray();
            item->setLevels(document["levels"].toObject());
            if (const auto inputSource = std::dynamic_pointer_cast<InputItem>(item)) {
                inputSource->setLiveObservation(document["liveObservation"].toObject().toVariantMap());
                inputSource->setLiveLeq(document["liveLeq"].toObject());
                inputSource->setLiveLeqWindows(document["liveLeqWindows"].toObject());
                inputSource->setTimeZoneId(document["timeZone"].toString().toUtf8());
                const auto rate = document["sampleRate"].toDouble(-1);
                const auto delta = document["estimatedDelta"].toDouble(std::numeric_limits<double>::quiet_NaN());
                if (rate >= 0 && rate <= 10000000 && rate == std::floor(rate) && std::isfinite(delta) &&
                    delta >= std::numeric_limits<int>::min() && delta <= std::numeric_limits<int>::max() &&
                    delta == std::floor(delta)) {
                    inputSource->setSampleRate(static_cast<unsigned>(rate));
                    inputSource->setTimeline(document["timeline"].toArray(), static_cast<unsigned>(rate));
                    inputSource->setEstimatedDelta(static_cast<long>(delta));
                }
            }
            emit dataReceived(key.first, key.second, frequencyData, timeData);
            m_needUpdate[key] = READY_FOR_UPDATE;
        } else {
            emit dataError(key.first, key.second, false);
            m_needUpdate[key] = READY_FOR_UPDATE;
        }
        m_onRequest = false;
    };
    Network::errorCallback onError = [this, key, generation]() {
        if (generation != m_connectionGeneration)
            return;

        emit dataError(key.first, key.second, false);
        setConnectionState("stale", tr("Connection lost; the server recording continues independently."));
        m_retryTimer.start();
        m_needUpdate[key] = READY_FOR_UPDATE;
        m_onRequest = false;
    };
    requestSource(item, "requestData", onAnswer, onError);
}

template <typename ItemType>
void Client::requestSource(const std::shared_ptr<ItemType>& item, const QString& message,
                           Network::responseCallback callback, Network::errorCallback errorCallback,
                           QJsonObject itemData)
{
    if (item->serverId() != m_peerId || m_peerAddress.isEmpty() || m_peerPort <= 0) {
        if (errorCallback)
            errorCallback();
        return;
    }

    QJsonObject object;
    object["name"] = "OpenForkMeasure";
    object["version"] = APP_GIT_VERSION;
    object["protocolVersion"] = PROTOCOL_VERSION;
    object["message"] = message;
    object["uuid"] = item->sourceId().toString();
    object["objectName"] = item->objectName();
    object["data"] = itemData;

    QJsonDocument document(std::move(object));
    auto data = document.toJson(QJsonDocument::JsonFormat::Compact);
    const auto serverId = item->serverId();
    const auto sourceId = item->sourceId();
    Network::errorCallback onError = [this, serverId, sourceId]() { emit dataError(serverId, sourceId, true); };

    // The item context may outlive this client, so queued answers must not reach a destroyed client.
    const QPointer<Client> self(this);
    Network::responseCallback guardedCallback = [self, callback](const QByteArray& answer) {
        if (self && callback)
            callback(answer);
    };
    Network::errorCallback guardedError = [self, failure = errorCallback ? errorCallback : onError]() {
        if (self && failure)
            failure();
    };
    Network::responseErrorCallbacks callbacks = {item, guardedCallback, guardedError};
    QMetaObject::invokeMethod(&m_network, "sendTCP", Qt::QueuedConnection, Q_ARG(QByteArray, std::move(data)),
                              Q_ARG(QString, m_peerAddress), Q_ARG(quint16, static_cast<quint16>(m_peerPort)),
                              Q_ARG(remote::Network::responseErrorCallbacks, callbacks));
}

SharedGeneratorRemote Client::controlledGenerator() const
{
    return m_controlledGenerator;
}

void Client::setControlledGenerator(const SharedGeneratorRemote& newControlledGenerator)
{
    if (m_controlledGenerator == newControlledGenerator)
        return;
    m_controlledGenerator = newControlledGenerator;
    emit controlledGeneratorChanged();
}

} // namespace remote
