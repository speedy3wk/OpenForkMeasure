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
#include "source/sourcelist.h"
#include "generator.h"
#include "meta/metabase.h"
#include "remote/server.h"
#include "common/timelineintervaljson.h"
#include "common/workingfolder.h"
#include "remote/item.h"
#include "remote/metatype.h"
#include "remote/identity.h"
#include "source/inputsource.h"
#include "source/union.h"
#include "source/filtersource.h"
#include "source/sourcewindowing.h"
#include "source/standardline.h"
#include "source/equalizer.h"
#include "audio/client.h"
#include "workspace/workspace.h"
#include "report/reporttranslator.h"
#include "worker/workerclient.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QDateTime>
#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <QSet>
#include <optional>

namespace remote
{
audio::DeviceInfo::List Server::devices() const
{
    return m_deviceListProvider ? m_deviceListProvider() : audio::Client::getInstance()->getDeviceList();
}

namespace
{

bool safeSourceLink(const Shared::Source& target, const Shared::Source& candidate)
{
    if (!candidate)
        return true;
    constexpr int maxGraphSteps = 8192;
    QVector<QPair<Shared::Source, bool>> pending{{candidate, false}};
    QSet<const Abstract::Source*> visiting, visited;
    int steps = 0;
    while (!pending.isEmpty()) {
        if (++steps > maxGraphSteps)
            return false;
        const auto frame = pending.takeLast();
        const auto node = frame.first;
        if (!node)
            continue;
        if (frame.second) {
            visiting.remove(node.get());
            visited.insert(node.get());
            continue;
        }
        if (node == target || visiting.contains(node.get()))
            return false;
        if (visited.contains(node.get()))
            continue;
        visiting.insert(node.get());
        pending.append({node, true});
        if (const auto composite = std::dynamic_pointer_cast<Union>(node)) {
            for (const auto& input : composite->sources()) {
                if (pending.size() >= maxGraphSteps)
                    return false;
                pending.append({input, false});
            }
        } else if (const auto window = std::dynamic_pointer_cast<Windowing>(node)) {
            pending.append({window->source(), false});
        }
    }

    // Union::setSource also walks Union-only paths without deduplication.
    // Bound that existing walk before calling it, including shared DAG paths.
    if (std::dynamic_pointer_cast<Union>(target)) {
        QVector<Shared::Source> unions{candidate};
        steps = 0;
        while (!unions.isEmpty()) {
            if (++steps > maxGraphSteps)
                return false;
            const auto node = unions.takeLast();
            if (const auto composite = std::dynamic_pointer_cast<Union>(node)) {
                for (const auto& input : composite->sources()) {
                    if (++steps > maxGraphSteps)
                        return false;
                    if (std::dynamic_pointer_cast<Union>(input)) {
                        if (unions.size() >= maxGraphSteps)
                            return false;
                        unions.append(input);
                    }
                }
            }
        }
    }
    return true;
}

QJsonValue withoutLocalPaths(const QJsonValue& value)
{
    if (value.isArray()) {
        QJsonArray cleaned;
        for (const auto& entry : value.toArray())
            cleaned.append(withoutLocalPaths(entry));
        return cleaned;
    }
    if (!value.isObject())
        return value;
    QJsonObject cleaned;
    const auto object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        const auto key = it.key().toLower();
        if (key == "directory" || key.endsWith("path") || key == "filename")
            continue;
        cleaned.insert(it.key(), withoutLocalPaths(it.value()));
    }
    return cleaned;
}

QJsonValue encodeLevel(double value)
{
    if (value == -std::numeric_limits<double>::infinity())
        return QStringLiteral("-inf");
    return std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

QJsonObject liveLevels(const InputSource& inputSource)
{
    QJsonObject curves;
    for (const auto curve : Weighting::allCurves) {
        QJsonObject windows;
        for (const auto& time : math::Leq::availableTimes()) {
            const auto value = inputSource.liveLeq(curve, time);
            windows.insert(time, QJsonObject{{"db", encodeLevel(value.db)},
                                             {"seconds", value.seconds},
                                             {"complete", value.complete},
                                             {"windowStartUtcMs", value.windowStartUtcMs},
                                             {"windowEndUtcMs", value.windowEndUtcMs},
                                             {"sampleUtcMs", value.sampleUtcMs},
                                             {"minimumEndDb", encodeLevel(value.minimumEndDb)},
                                             {"projectedEndDb", encodeLevel(value.projectedEndDb)},
                                             {"windowDb", encodeLevel(value.windowDb)},
                                             {"windowSeconds", value.windowSeconds},
                                             {"windowCovered", value.windowCovered},
                                             {"windowValid", value.windowValid},
                                             {"windowComplete", value.windowComplete}});
        }
        curves.insert(Weighting::curveName(curve), windows);
    }
    return curves;
}

// The source timeline is the same interval the recording archive stores, so a
// remote view can draw the level history without a second format.
QJsonArray liveTimeline(const InputSource& inputSource)
{
    QJsonArray intervals;
    const auto timeline = inputSource.timelineSnapshot();
    if (timeline->intervals.empty())
        return intervals;
    const bool curves = timeline->curves.size() == timeline->intervals.size();
    for (std::size_t i = 0; i < timeline->intervals.size(); ++i) {
        const auto& interval = timeline->intervals[i];
        intervals.append(curves ? common::timelineIntervalToJson(interval, timeline->sampleRate, timeline->curves[i])
                                : common::timelineIntervalToJson(interval, timeline->sampleRate));
    }
    return intervals;
}

QJsonObject liveLeqWindows(const InputSource& inputSource)
{
    QJsonObject curves;
    for (const auto curve : Weighting::allCurves) {
        QJsonObject windows;
        for (const auto minutes : math::Leq::supportedWindowMinutes) {
            const auto value = inputSource.liveLeqWindow(curve, minutes);
            windows.insert(QString::number(minutes), QJsonObject{{"windowStartUtcMs", value.windowStartUtcMs},
                                                                 {"windowEndUtcMs", value.windowEndUtcMs},
                                                                 {"sampleUtcMs", value.sampleUtcMs},
                                                                 {"minimumEndDb", encodeLevel(value.minimumEndDb)},
                                                                 {"projectedEndDb", encodeLevel(value.projectedEndDb)},
                                                                 {"windowDb", encodeLevel(value.windowDb)},
                                                                 {"windowSeconds", value.windowSeconds},
                                                                 {"windowCovered", value.windowCovered},
                                                                 {"windowValid", value.windowValid},
                                                                 {"windowComplete", value.windowComplete}});
        }
        curves.insert(Weighting::curveName(curve), windows);
    }
    return curves;
}

}

Server::Server(std::shared_ptr<Generator> generator, QObject* parent)
    : QObject(parent), m_uuid(QUuid::createUuid()), m_network(), m_sourceList(nullptr), m_generator(generator),
      m_generatorEnable(false)
{
    m_timer.setInterval(TIMER_INTERVAL);
    connect(&m_timer, &QTimer::timeout, this, &Server::sendHello);

    m_network.setTcpCallback([this](const QHostAddress&& address, const QByteArray&& data) -> QByteArray {
        return tcpCallback(std::move(address), std::move(data));
    });

    for (int i = 0; m_generator && i < m_generator->metaObject()->propertyCount(); ++i) {
        auto property = m_generator->metaObject()->property(i);
        auto signal = property.notifySignal();
        auto revision = property.revision();
        auto normalizedSignature = QMetaObject::normalizedSignature("sendGeneratorNotify()");
        auto slotId = metaObject()->indexOfMethod(normalizedSignature);
        if (signal.isValid() && revision != NO_API_REVISION) {
            connect(m_generator.get(), signal, this, metaObject()->method(slotId));
        }
    }
}

Server::~Server()
{
    stop();
}

void Server::setSourceList(const std::shared_ptr<SourceList>& list)
{
    m_sourceList = list;
    if (!m_sourceList) {
        return;
    }
    connectSourceList(list.get());
}

void Server::setWorkspaceServices(workspace::Workspace* workspace, worker::WorkerClient* worker)
{
    QObject::disconnect(m_reportExportConnection);
    m_workspace = workspace;
    m_worker = worker;
    m_defaultJobEnsured = false;
    if (m_workspace)
        m_reportExportConnection =
            connect(m_workspace, &workspace::Workspace::reportExportFinished, this, &Server::reportExportFinished);
}

void Server::connectSourceList(SourceList* list, const Shared::Source& group)
{
    QJsonObject groupJson;
    if (group) {
        groupJson["group"] = group.uuid().toString();
    }

    auto onAdded = [this, group, groupJson](const Shared::Source& source) {
        if (!source || std::dynamic_pointer_cast<remote::Item>(source)) {
            return;
        }

        sourceNotify(source, "added", groupJson);

        for (int i = 0; i < source->metaObject()->propertyCount(); ++i) {
            auto property = source->metaObject()->property(i);
            auto signal = property.notifySignal();
            auto revision = property.revision();
            auto normalizedSignature = QMetaObject::normalizedSignature("sendSouceNotify()");
            auto slotId = metaObject()->indexOfMethod(normalizedSignature);
            if (signal.isValid() && revision != NO_API_REVISION) {
                connect(source.get(), signal, this, metaObject()->method(slotId));
            }
        }

        if (auto group = std::dynamic_pointer_cast<Source::Group>(source)) {
            connectSourceList(group->sourceList(), source);
        }
    };

    for (const auto& source : *list) {
        onAdded(source);
    }

    connect(list, &SourceList::postItemAppended, this, onAdded);
    connect(list, &SourceList::preItemRemoved, this, [this, list, groupJson](auto uuid) {
        auto source = list->getByUUid(uuid);
        if (source) {
            sourceNotify(source, "removed", groupJson);
            source->disconnect(this);
        }
    });
}

bool Server::generatorEnable() const
{
    return m_generatorEnable;
}

void Server::setGeneratorEnable(bool newGeneratorEnable)
{
    if (m_generatorEnable == newGeneratorEnable)
        return;
    m_generatorEnable = newGeneratorEnable;
    emit generatorEnableChanged();
}

bool Server::start()
{
    if (m_active)
        return true;
    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    const auto appData = workingfolder::dataDirectory();
    if (appData.isEmpty()) {
        m_error = tr("The private application data directory is unavailable.");
        emit lastErrorChanged();
        return false;
    }
    const auto directory = m_identityDirectory.isEmpty() ? QDir(appData).filePath("remote") : m_identityDirectory;
    if (!Identity::loadOrCreate(directory, certificate, privateKey, error)) {
        m_error = error;
        emit lastErrorChanged();
        return false;
    }
    PairingCode pairing;
    if (!Identity::loadOrCreatePairingCode(directory, certificate, m_pairingCode, error) ||
        !Identity::parsePairingCode(m_pairingCode, pairing) ||
        !m_network.configureServer(certificate, privateKey, pairing.secret, m_listenPort) ||
        !m_network.startTCPServer()) {
        m_error = !error.isEmpty()                  ? error
                  : m_network.lastError().isEmpty() ? tr("Could not create secure pairing credentials.")
                                                    : m_network.lastError();
        m_pairingCode.clear();
        emit lastErrorChanged();
        emit pairingCodeChanged();
        return false;
    }
    m_uuid = QUuid::fromRfc4122(certificate.digest(QCryptographicHash::Sha256).left(16));
    m_error.clear();
    m_active = true;
    m_timer.start();
    sendHello();
    emit pairingCodeChanged();
    emit lastErrorChanged();
    emit activeChanged();
    return true;
}

bool Server::revokePairings()
{
    const auto appData = workingfolder::dataDirectory();
    const auto directory = m_identityDirectory.isEmpty() ? QDir(appData).filePath("remote") : m_identityDirectory;
    QSslCertificate certificate;
    QSslKey key;
    QString error;
    QString replacement;
    PairingCode pairing;
    if ((m_identityDirectory.isEmpty() && appData.isEmpty()) ||
        !Identity::loadOrCreate(directory, certificate, key, error) ||
        !Identity::rotatePairingCode(directory, certificate, replacement, error) ||
        !Identity::parsePairingCode(replacement, pairing) ||
        (m_active && !m_network.replaceServerSecret(pairing.secret))) {
        m_error = error.isEmpty() ? tr("Could not revoke remote pairings.") : error;
        emit lastErrorChanged();
        return false;
    }
    m_pairingCode = m_active ? replacement : QString();
    m_error.clear();
    emit pairingCodeChanged();
    emit lastErrorChanged();
    return true;
}

void Server::stop()
{
    if (!m_active)
        return;
    m_timer.stop();
    m_network.stopTCPServer();
    if (m_worker) {
        for (const auto& measurement : std::as_const(m_observedMeasurements))
            m_worker->releaseRecording(measurement, QStringLiteral("remote-server"));
    }
    m_observedMeasurements.clear();
    m_active = false;
    setControlEnabled(false);
    setGeneratorEnable(false);
    m_commandResults.clear();
    m_commandOrder.clear();
    clearExpiredReports(true);
    m_pairingCode.clear();
    emit pairingCodeChanged();
    emit activeChanged();
}

bool Server::active() const
{
    return m_active;
}

void Server::setControlEnabled(bool enabled)
{
    if (m_controlEnabled == enabled)
        return;
    m_controlEnabled = enabled;
    if (!enabled)
        setGeneratorEnable(false);
    emit controlEnabledChanged();
}

void Server::setListenPort(quint16 port)
{
    if (m_active || port == m_listenPort)
        return;
    m_listenPort = port;
    emit portChanged();
}

void Server::setPort(int port)
{
    if (port >= 1 && port <= 65535)
        setListenPort(static_cast<quint16>(port));
}

void Server::setActive(bool state)
{
    if (active() && !state) {
        stop();
    }
    if (!active() && state) {
        start();
    }
}

QString Server::lastConnected() const
{
    return m_lastConnected;
}

void Server::sendSouceNotify()
{
    auto sender = QObject::sender();
    if (!sender)
        return;

    auto metaObject = sender->metaObject();
    if (!metaObject)
        return;

    QString signalName = metaObject->method(QObject::senderSignalIndex()).name();

    auto source = dynamic_cast<Abstract::Source*>(QObject::sender());
    if (source && m_sourceList) {
        auto shared = m_sourceList->getByUUid(source->uuid());
        sourceNotify(shared, "changed");
    }
}

void Server::sendGeneratorNotify() {}

void Server::setLastConnected(const QString& lastConnected)
{
    if (m_lastConnected != lastConnected) {
        m_lastConnected = lastConnected;
        emit lastConnectedChanged();
    }
}

QHash<QUuid, Server::ReportTransfer>::iterator
Server::releaseReportTransfer(QHash<QUuid, ReportTransfer>::iterator transfer)
{
    if (transfer->state == ReportTransfer::State::Pending) {
        transfer->released = true;
        return ++transfer;
    }
    if (!transfer->directory.isEmpty())
        QDir(transfer->directory).removeRecursively();
    return m_reportTransfers.erase(transfer);
}

void Server::clearExpiredReports(bool all)
{
    const auto now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_reportTransfers.begin(); it != m_reportTransfers.end();) {
        if ((all || it->expiresAt <= now) && !it->released)
            it = releaseReportTransfer(it);
        else
            ++it;
    }
}

namespace
{

constexpr qint64 maxReportFileSize = 16 * 1024 * 1024;
constexpr qint64 reportChunkSize = 64 * 1024;

QByteArray reportReply(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QByteArray reportErrorReply(const QString& text)
{
    return reportReply({{"message", "error"}, {"string", text}});
}

bool describeReportFiles(const QString& directory, const QStringList& names, QJsonArray& files)
{
    for (const auto& name : names) {
        QFile file(QDir(directory).filePath(name));
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || file.size() < 0 || file.size() > maxReportFileSize ||
            !hash.addData(&file))
            return false;
        files.append(QJsonObject{
            {"name", name}, {"size", double(file.size())}, {"sha256", QString::fromLatin1(hash.result().toHex())}});
    }
    return true;
}

} // namespace

QString Server::reportBeginProblem(const QJsonObject& message)
{
    if (!m_workspace || (!m_workspace->ready() && !m_workspace->initialize()))
        return tr("Workspace unavailable.");
    if (message.contains("includeEventAudio") || message.contains("eventClips"))
        return tr("Event-audio export is available only on the measurement host.");
    if (m_reportTransfers.size() >= 4)
        return tr("Too many active report transfers.");
    if (m_workspace->reportExportRunning())
        return tr("The host is busy with another report export. Try again when it has finished.");
    const auto measurementId = message.value("measurementId").toString();
    const auto language = message.value("language").toString();
    const auto layoutId = message.value("layoutId");
    if (QUuid(measurementId).isNull() || !message.value("recorded").isBool() ||
        !report::isAvailableLanguage(language) || (message.contains("layoutId") && !layoutId.isString()))
        return tr("Invalid report request.");
    return {};
}

QString Server::startReportExport(const QJsonObject& message, QString& error)
{
    const auto measurementId = message.value("measurementId").toString();
    const auto language = message.value("language").toString();
    const auto root = m_reportDirectory.isEmpty() ? QDir(workingfolder::dataDirectory()).filePath("remote-reports")
                                                  : m_reportDirectory;
    if (!QDir().mkpath(root)) {
        error = tr("Cannot create report storage.");
        return {};
    }
    const auto target = QUrl::fromLocalFile(QFileInfo(root).absoluteFilePath());
    const auto requestId = m_workspace->exportReportAsync(
        measurementId, target, language, message.value("recorded").toBool(), {}, message.value("layoutId").toString());
    if (requestId.isEmpty())
        error = m_workspace->lastError();
    return requestId;
}

QByteArray Server::reportBeginReply(const QJsonObject& message)
{
    const auto problem = reportBeginProblem(message);
    if (!problem.isEmpty())
        return reportErrorReply(problem);
    QString exportError;
    const auto requestId = startReportExport(message, exportError);
    if (requestId.isEmpty())
        return reportErrorReply(exportError);
    const auto transferId = QUuid::createUuid();
    ReportTransfer transfer;
    transfer.requestId = requestId;
    transfer.expiresAt = QDateTime::currentMSecsSinceEpoch() + m_reportLifetimeMs;
    m_reportTransfers.insert(transferId, transfer);
    return reportReply({{"message", "reportBegin"},
                        {"protocolVersion", PROTOCOL_VERSION},
                        {"transferId", transferId.toString(QUuid::WithoutBraces)},
                        {"state", "pending"}});
}

// Answers the Workspace's reply of a started export: the transfer becomes Ready with the files of the
// published folder, or Failed. The folder of a transfer the peer already ended is removed.
void Server::reportExportFinished(const QString& requestId, const QVariantMap& result)
{
    auto it = m_reportTransfers.begin();
    while (it != m_reportTransfers.end() && it->requestId != requestId)
        ++it;
    if (it == m_reportTransfers.end())
        return;
    const auto directory = result.value("directory").toUrl().toLocalFile();
    auto failure = result.value("error").toString();
    if (failure.isEmpty() && directory.isEmpty())
        failure = tr("The report could not be exported.");
    QJsonArray files;
    const auto reportId = QUuid(result.value("reportId").toString());
    if (failure.isEmpty()) {
        const QStringList names{QFileInfo(result.value("snapshot").toUrl().toLocalFile()).fileName(),
                                QFileInfo(result.value("pdf").toUrl().toLocalFile()).fileName(), "manifest.json"};
        if (!describeReportFiles(directory, names, files))
            failure = tr("The original report could not be read within transfer limits.");
        else if (reportId.isNull())
            failure = tr("The report identifier is invalid.");
    }
    if (!failure.isEmpty() && !directory.isEmpty())
        QDir(directory).removeRecursively();
    if (it->released) {
        if (failure.isEmpty())
            QDir(directory).removeRecursively();
        m_reportTransfers.erase(it);
        return;
    }
    if (!failure.isEmpty()) {
        it->state = ReportTransfer::State::Failed;
        it->error = failure;
    } else {
        it->state = ReportTransfer::State::Ready;
        it->directory = directory;
        it->reportId = reportId.toString(QUuid::WithoutBraces);
        it->folder = QFileInfo(directory).fileName();
        it->files = files;
    }
    it->expiresAt = QDateTime::currentMSecsSinceEpoch() + m_reportLifetimeMs;
}

QByteArray Server::reportStatusReply(const QUuid& transferId, ReportTransfer& transfer)
{
    transfer.expiresAt = QDateTime::currentMSecsSinceEpoch() + m_reportLifetimeMs;
    QJsonObject reply{{"message", "reportStatus"},
                      {"protocolVersion", PROTOCOL_VERSION},
                      {"transferId", transferId.toString(QUuid::WithoutBraces)}};
    switch (transfer.state) {
    case ReportTransfer::State::Pending:
        reply["state"] = "pending";
        break;
    case ReportTransfer::State::Failed:
        reply["state"] = "failed";
        reply["error"] = transfer.error;
        break;
    case ReportTransfer::State::Ready:
        reply["state"] = "ready";
        reply["reportId"] = transfer.reportId;
        reply["folder"] = transfer.folder;
        reply["files"] = transfer.files;
        break;
    }
    return reportReply(reply);
}

QByteArray Server::reportChunkReply(const QJsonObject& message, const QString& kind, const QUuid& transferId,
                                    ReportTransfer& transfer)
{
    const auto name = message.value("name").toString();
    const auto offsetValue = message.value("offset");
    const auto rawOffset = offsetValue.toDouble(-1);
    if (!offsetValue.isDouble() || rawOffset < 0 || rawOffset > maxReportFileSize)
        return reportErrorReply(tr("Invalid report chunk."));
    const auto offset = static_cast<qint64>(rawOffset);
    QJsonObject fileInfo;
    for (const auto& entry : transfer.files) {
        if (entry.toObject().value("name").toString() == name)
            fileInfo = entry.toObject();
    }
    if (kind != "reportChunk" || fileInfo.isEmpty() || rawOffset != double(offset) ||
        offset >= qint64(fileInfo.value("size").toDouble()))
        return reportErrorReply(tr("Invalid report chunk."));
    QFile file(QDir(transfer.directory).filePath(name));
    if (!file.open(QIODevice::ReadOnly) || !file.seek(offset))
        return reportErrorReply(tr("The original report is unavailable."));
    const auto bytes = file.read(reportChunkSize);
    if (bytes.isEmpty())
        return reportErrorReply(tr("The original report is incomplete."));
    transfer.expiresAt = QDateTime::currentMSecsSinceEpoch() + m_reportLifetimeMs;
    return reportReply({{"message", "reportChunk"},
                        {"protocolVersion", PROTOCOL_VERSION},
                        {"transferId", transferId.toString(QUuid::WithoutBraces)},
                        {"name", name},
                        {"offset", double(offset)},
                        {"data", QString::fromLatin1(bytes.toBase64())}});
}

QByteArray Server::reportRequest(const QJsonObject& message)
{
    const auto kind = message.value("message").toString();
    clearExpiredReports();
    if (kind == "reportBegin")
        return reportBeginReply(message);
    const auto transferId = QUuid(message.value("transferId").toString());
    auto it = m_reportTransfers.find(transferId);
    if (it == m_reportTransfers.end() || it->released)
        return reportErrorReply(tr("The report transfer has expired."));
    if (kind == "reportEnd") {
        releaseReportTransfer(it);
        return reportReply({{"message", "reportEnd"}, {"protocolVersion", PROTOCOL_VERSION}});
    }
    if (kind == "reportStatus")
        return reportStatusReply(transferId, it.value());
    if (it->state != ReportTransfer::State::Ready)
        return reportErrorReply(tr("The report is not ready."));
    return reportChunkReply(message, kind, transferId, it.value());
}

void Server::releaseStoppedChecks(const QString& measurementPointId, const QString& phase, const QString& keepId)
{
    for (auto it = m_acousticChecks.begin(); it != m_acousticChecks.end();) {
        const auto recording = m_worker->recordingFor(it.key());
        if (it.key() != keepId && it.value().value("measurementPointId").toString() == measurementPointId &&
            it.value().value("phase").toString() == phase && recording.value("fresh").toBool() &&
            (recording.value("state") == "stopped" || recording.value("state") == "failed")) {
            m_worker->releaseRecording(it.key(), QStringLiteral("remote-server"));
            m_observedMeasurements.remove(it.key());
            it = m_acousticChecks.erase(it);
        } else {
            ++it;
        }
    }
}

namespace
{

QString argString(const QJsonObject& args, const char* key)
{
    return args.value(QLatin1String(key)).toString();
}

bool confirmed(const QJsonObject& args)
{
    return args.value("confirmed") == QJsonValue(true);
}

bool integerIn(const QJsonValue& value, qsizetype low, qsizetype high)
{
    return value.isDouble() && value.toDouble() == double(value.toInt()) && value.toInt() >= low &&
           value.toInt() <= high;
}

bool realIn(const QJsonValue& value, double low, double high)
{
    return value.isDouble() && std::isfinite(value.toDouble()) && value.toDouble() >= low && value.toDouble() <= high;
}

QByteArray commandReply(const QUuid& id, const QString& operation, const QString& state, const QString& error = {},
                        const QVariantMap& result = {})
{
    return QJsonDocument(QJsonObject{{"message", "workspaceCommandResult"},
                                     {"protocolVersion", PROTOCOL_VERSION},
                                     {"commandId", id.toString(QUuid::WithoutBraces)},
                                     {"operation", operation},
                                     {"state", state},
                                     {"error", error},
                                     {"result", withoutLocalPaths(QJsonObject::fromVariantMap(result))}})
        .toJson(QJsonDocument::Compact);
}

bool linkableSource(const Shared::Source& target, const Shared::Source& candidate)
{
    return candidate && !std::dynamic_pointer_cast<remote::Item>(candidate) &&
           !std::dynamic_pointer_cast<Source::Group>(candidate) && safeSourceLink(target, candidate);
}

std::optional<bool> applyCommonSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    if (field == "name" && value.isString() && !value.toString().trimmed().isEmpty() &&
        value.toString().size() <= 200) {
        if (const auto filter = std::dynamic_pointer_cast<FilterSource>(target))
            filter->setAutoName(false);
        if (const auto composite = std::dynamic_pointer_cast<Union>(target))
            composite->setAutoName(false);
        target->setName(value.toString().trimmed());
        return true;
    }
    if (field == "color" && value.isString() && QColor(value.toString()).isValid()) {
        target->setColor(QColor(value.toString()));
        return true;
    }
    if (field == "active" && value.isBool()) {
        target->setActive(value.toBool());
        return true;
    }
    return std::nullopt;
}

std::optional<bool> applyStoredSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const auto stored = std::dynamic_pointer_cast<Stored>(target);
    if (!stored)
        return std::nullopt;
    if (field == "notes" && value.isString() && value.toString().size() <= 4096)
        stored->setNotes(value.toString());
    else if (field == "polarity" && value.isBool())
        stored->setPolarity(value.toBool());
    else if (field == "inverse" && value.isBool())
        stored->setInverse(value.toBool());
    else if (field == "ignoreCoherence" && value.isBool())
        stored->setIgnoreCoherence(value.toBool());
    else if (field == "gain" && realIn(value, -30, 30))
        stored->setGain(float(value.toDouble()));
    else if (field == "delay" && realIn(value, -100, 100))
        stored->setDelay(float(value.toDouble()));
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applyFilterSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const auto filter = std::dynamic_pointer_cast<FilterSource>(target);
    if (!filter)
        return std::nullopt;
    if (field == "type" && integerIn(value, 0, filter->getAvailableTypes().size() - 1))
        filter->setType(static_cast<Meta::Filter::Type>(value.toInt()));
    else if (field == "mode" && !filter->limited() && integerIn(value, 0, filter->getAvailableModes().size() - 1))
        filter->setMode(static_cast<Meta::Input::Mode>(value.toInt()));
    else if (field == "order" && integerIn(value, 1, 10) && filter->getAvailableOrders().contains(value.toInt()))
        filter->setOrder(value.toInt());
    else if (field == "cornerFrequency" && realIn(value, 1, 96000))
        filter->setCornerFrequency(float(value.toDouble()));
    else if (field == "gain" && filter->isGainAvailable() && realIn(value, -90, 90))
        filter->setGain(float(value.toDouble()));
    else if (field == "q" && filter->isQAvailable() && realIn(value, 0.1, 20))
        filter->setQ(float(value.toDouble()));
    else if (field == "delay" && !filter->limited() && realIn(value, -100, 100))
        filter->setDelay(float(value.toDouble()));
    else if (field == "polarity" && !filter->limited() && value.isBool())
        filter->setPolarity(value.toBool());
    else if (field == "autoName" && value.isBool())
        filter->setAutoName(value.toBool());
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applyUnionParameter(const std::shared_ptr<Union>& composite, const QString& field,
                                        const QJsonValue& value)
{
    if (field == "operation" && integerIn(value, 0, 6)) {
        composite->setOperation(static_cast<Union::Operation>(value.toInt()));
        if (value.toInt() == int(Union::Apply))
            composite->setType(Union::Vector);
    } else if (field == "type" && composite->operation() != Union::Apply && integerIn(value, 0, 3)) {
        composite->setType(static_cast<Union::Type>(value.toInt()));
    } else if (field == "count" && integerIn(value, 2, 10)) {
        composite->setCount(value.toInt());
    } else if (field == "autoName" && value.isBool()) {
        composite->setAutoName(value.toBool());
    } else {
        return std::nullopt;
    }
    return true;
}

std::optional<bool> applyWindowingParameter(const std::shared_ptr<Windowing>& window, const QString& field,
                                            const QJsonValue& value)
{
    if (field == "domain" && integerIn(value, 0, 1))
        window->setDomain(static_cast<Meta::Windowing::SourceDomain>(value.toInt()));
    else if (field == "mode" && integerIn(value, 0, window->domain() == Meta::Windowing::Frequency ? 8 : 11))
        window->setMode(static_cast<Meta::Windowing::Mode>(value.toInt()));
    else if (field == "window" && integerIn(value, 0, window->getAvailableWindowTypes().size() - 1))
        window->setWindowFunctionType(static_cast<WindowFunction::Type>(value.toInt()));
    else if (field == "wide" && realIn(value, 0.1, 10000))
        window->setWide(float(value.toDouble()));
    else if (field == "offset" && realIn(value, -2000, 2000))
        window->setOffset(float(value.toDouble()));
    else if (field == "minFrequency" && realIn(value, 0, window->maxFrequency()))
        window->setMinFrequency(float(value.toDouble()));
    else if (field == "maxFrequency" && realIn(value, window->minFrequency(), 96000))
        window->setMaxFrequency(float(value.toDouble()));
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applyStandardSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const auto standard = std::dynamic_pointer_cast<StandardLine>(target);
    if (!standard)
        return std::nullopt;
    if (field == "mode" && integerIn(value, 0, standard->getAvailableModes().size() - 1))
        standard->setMode(value.toInt());
    else if (field == "transformMode" && integerIn(value, 0, standard->getAvailableTransformModes().size() - 1))
        standard->setTransformMode(static_cast<Meta::Input::Mode>(value.toInt()));
    else if (field == "loudness" && realIn(value, 20, 100))
        standard->setLoudness(float(value.toDouble()));
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applyEqualizerSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(target);
    if (!equalizer)
        return std::nullopt;
    if (field == "mode" && integerIn(value, 0, equalizer->getAvailableModes().size() - 1))
        equalizer->setMode(static_cast<Meta::Input::Mode>(value.toInt()));
    else if (field == "size" && integerIn(value, 1, 32))
        equalizer->setSize(value.toInt());
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applySampleRateSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const bool hasSampleRate = std::dynamic_pointer_cast<FilterSource>(target) ||
                               std::dynamic_pointer_cast<StandardLine>(target) ||
                               std::dynamic_pointer_cast<Source::Equalizer>(target);
    if (!hasSampleRate || field != "sampleRate" || !integerIn(value, 44100, 192000) ||
        !(value.toInt() == 44100 || value.toInt() == 48000 || value.toInt() == 96000 || value.toInt() == 192000))
        return std::nullopt;
    target->setSampleRate(value.toInt());
    return true;
}

bool applyInputParameter(InputSource& source, const QString& field, const QJsonValue& value)
{
    if (field == "polarity" && value.isBool()) {
        source.setPolarity(value.toBool());
    } else if (field == "gain" && realIn(value, -90, 90)) {
        source.setGain(float(value.toDouble()));
        return source.configurationError().isEmpty();
    } else if (field == "offset" && realIn(value, -90, 90)) {
        source.setOffset(float(value.toDouble()));
    } else if (field == "delay" && integerIn(value, -96000, 96000)) {
        source.setDelay(value.toInt());
    } else if (field == "average" && integerIn(value, 1, 100)) {
        source.setAverage(value.toInt());
    } else if (field == "mode" && integerIn(value, 0, source.getAvailableModes().size() - 1)) {
        source.setMode(QVariant(value.toInt()));
    } else if (field == "averageType" && integerIn(value, 0, 2)) {
        source.setAverageType(QVariant(value.toInt()));
    } else if (field == "levelResponse" && integerIn(value, 0, 1)) {
        source.setLevelResponse(QVariant(value.toInt()));
    } else if (field == "filtersFrequency" && integerIn(value, 0, 2)) {
        source.setFiltersFrequency(QVariant(value.toInt()));
    } else if (field == "window" && integerIn(value, 0, source.getAvailableWindowTypes().size() - 1)) {
        source.setWindowFunctionType(QVariant(value.toInt()));
    } else if (field == "inputFilter" && integerIn(value, 0, source.getAvailableInputFilters().size() - 1)) {
        source.setInputFilter(QVariant(value.toInt()));
    } else if (field == "calibration" && value.isBool() && (!value.toBool() || source.calibrationLoaded())) {
        source.setCalibration(value.toBool());
    } else if (field == "resetAverage" && value.isNull()) {
        source.resetAverage();
    } else if (field == "autoGain94" && value.isNull()) {
        const auto proposed = 94.0 - 140.0 - source.level(Weighting::A, Meter::Slow) + source.gain();
        if (!std::isfinite(proposed) || proposed < -90 || proposed > 90)
            return false;
        source.setGain(float(proposed));
        return source.configurationError().isEmpty();
    } else {
        return false;
    }
    return true;
}

QJsonArray deviceChannelsJson(const audio::DeviceInfo::List& devices, bool input)
{
    QJsonArray described;
    for (const auto& device : devices) {
        const auto channels = input ? device.inputChannels() : device.outputChannels();
        if (!channels.isEmpty())
            described.append(QJsonObject{
                {"id", device.id()}, {"name", device.name()}, {"channels", QJsonArray::fromStringList(channels)}});
    }
    return described;
}

QJsonObject describeInputSource(const std::shared_ptr<InputSource>& inputSource)
{
    return QJsonObject{{"uuid", inputSource->uuid().toString(QUuid::WithoutBraces)},
                       {"name", inputSource->name()},
                       {"color", inputSource->color().name(QColor::HexArgb)},
                       {"kind", "input"},
                       {"active", inputSource->active()},
                       {"gain", inputSource->gain()},
                       {"offset", inputSource->offset()},
                       {"polarity", inputSource->polarity()},
                       {"delay", inputSource->delay()},
                       {"average", int(inputSource->average())},
                       {"averageType", int(inputSource->averageType())},
                       {"mode", int(inputSource->mode())},
                       {"levelResponse", int(inputSource->levelResponse())},
                       {"filtersFrequency", int(inputSource->filtersFrequency())},
                       {"window", int(inputSource->windowFunctionType())},
                       {"inputFilter", int(inputSource->inputFilter())},
                       {"modes", QJsonArray::fromStringList(inputSource->getAvailableModes())},
                       {"windows", QJsonArray::fromStringList(inputSource->getAvailableWindowTypes())},
                       {"inputFilters", QJsonArray::fromStringList(inputSource->getAvailableInputFilters())},
                       {"deviceId", inputSource->deviceId()},
                       {"dataChanel", int(inputSource->dataChanel())},
                       {"referenceChanel", int(inputSource->referenceChanel())},
                       {"calibration", inputSource->calibration()},
                       {"calibrationLoaded", inputSource->calibrationLoaded()},
                       {"controls", QJsonArray{"name",
                                               "color",
                                               "active",
                                               "polarity",
                                               "gain",
                                               "offset",
                                               "delay",
                                               "average",
                                               "averageType",
                                               "levelResponse",
                                               "filtersFrequency",
                                               "mode",
                                               "window",
                                               "inputFilter",
                                               "deviceId",
                                               "dataChanel",
                                               "referenceChanel",
                                               "calibration",
                                               "resetAverage",
                                               "autoGain94",
                                               "store"}},
                       {"calibrationFileControl", false},
                       {"archiveFileControl", false}};
}

void describeStoredSource(QJsonObject& description, const std::shared_ptr<Stored>& stored)
{
    description["kind"] = "stored";
    description["gain"] = stored->gain();
    description["delay"] = stored->delay();
    description["notes"] = stored->notes();
    description["polarity"] = stored->polarity();
    description["inverse"] = stored->inverse();
    description["ignoreCoherence"] = stored->ignoreCoherence();
    description["controls"] =
        QJsonArray{"name", "color", "active", "gain", "delay", "notes", "polarity", "inverse", "ignoreCoherence"};
}

void describeFilterSource(QJsonObject& description, const std::shared_ptr<FilterSource>& filter)
{
    description["kind"] = "filter";
    description["type"] = int(filter->type());
    description["types"] = QJsonArray::fromStringList(filter->getAvailableTypes());
    description["mode"] = int(filter->mode());
    description["modes"] = QJsonArray::fromStringList(filter->getAvailableModes());
    description["order"] = int(filter->order());
    const auto orders = filter->getAvailableOrders();
    QJsonArray orderArray;
    for (const int order : orders)
        orderArray.append(order);
    description["orders"] = orderArray;
    description["cornerFrequency"] = filter->cornerFrequency();
    description["gain"] = filter->gain();
    description["q"] = filter->q();
    description["delay"] = filter->delay();
    description["polarity"] = filter->polarity();
    description["autoName"] = filter->autoName();
    description["sampleRate"] = int(filter->sampleRate());
    description["limited"] = filter->limited();
    description["qAvailable"] = filter->isQAvailable();
    description["gainAvailable"] = filter->isGainAvailable();
    description["controls"] =
        QJsonArray{"name", "color", "active", "type",     "mode",     "order",      "cornerFrequency",
                   "gain", "q",     "delay",  "polarity", "autoName", "sampleRate", "store"};
}

void describeUnionSource(QJsonObject& description, const std::shared_ptr<Union>& composite)
{
    description["kind"] = "union";
    description["operation"] = int(composite->operation());
    description["type"] = int(composite->type());
    description["count"] = composite->count();
    description["autoName"] = composite->autoName();
    QJsonArray inputs;
    for (int i = 0; i < composite->count(); ++i)
        inputs.append(composite->getSourceId(i).toString(QUuid::WithoutBraces));
    description["inputs"] = inputs;
    description["controls"] =
        QJsonArray{"name", "color", "active", "operation", "type", "count", "autoName", "input", "store"};
}

void describeWindowingSource(QJsonObject& description, const std::shared_ptr<Windowing>& window)
{
    description["kind"] = "windowing";
    description["domain"] = int(window->domain());
    description["mode"] = int(window->mode());
    description["modes"] = QJsonArray::fromStringList(window->getAvailableModes());
    description["window"] = int(window->windowFunctionType());
    description["windows"] = QJsonArray::fromStringList(window->getAvailableWindowTypes());
    description["wide"] = window->wide();
    description["offset"] = window->offset();
    description["minFrequency"] = window->minFrequency();
    description["maxFrequency"] = window->maxFrequency();
    description["input"] = window->sourceId().toString(QUuid::WithoutBraces);
    description["controls"] = QJsonArray{"name", "color",  "active",       "domain",       "mode",  "window",
                                         "wide", "offset", "minFrequency", "maxFrequency", "input", "store"};
}

void describeStandardSource(QJsonObject& description, const std::shared_ptr<StandardLine>& standard)
{
    description["kind"] = "standard";
    description["mode"] = int(standard->mode());
    description["modes"] = QJsonArray::fromStringList(standard->getAvailableModes());
    description["transformMode"] = int(standard->transformMode());
    description["transformModes"] = QJsonArray::fromStringList(standard->getAvailableTransformModes());
    description["loudness"] = standard->loudness();
    description["sampleRate"] = int(standard->sampleRate());
    description["controls"] = QJsonArray{"name", "color", "active", "mode", "transformMode", "loudness", "sampleRate"};
}

void describeEqualizerSource(QJsonObject& description, const std::shared_ptr<Source::Equalizer>& equalizer)
{
    description["kind"] = "equalizer";
    description["mode"] = int(equalizer->mode());
    description["modes"] = QJsonArray::fromStringList(equalizer->getAvailableModes());
    description["size"] = int(equalizer->size());
    description["sampleRate"] = int(equalizer->sampleRate());
    QJsonArray bands;
    for (unsigned i = 0; i < equalizer->size(); ++i) {
        const auto band = std::dynamic_pointer_cast<FilterSource>(equalizer->sourceList()->get_ref(i));
        if (!band)
            continue;
        QJsonArray bandOrders;
        for (const int order : band->getAvailableOrders())
            bandOrders.append(order);
        bands.append(QJsonObject{{"name", band->name()},
                                 {"color", band->color().name(QColor::HexArgb)},
                                 {"active", band->active()},
                                 {"type", int(band->type())},
                                 {"types", QJsonArray::fromStringList(band->getAvailableTypes())},
                                 {"order", int(band->order())},
                                 {"orders", bandOrders},
                                 {"cornerFrequency", band->cornerFrequency()},
                                 {"gain", band->gain()},
                                 {"q", band->q()},
                                 {"gainAvailable", band->isGainAvailable()},
                                 {"qAvailable", band->isQAvailable()},
                                 {"autoName", band->autoName()}});
    }
    description["bands"] = bands;
    description["controls"] = QJsonArray{"name", "color", "active", "mode", "size", "sampleRate", "band"};
}

QJsonObject describeSource(const Shared::Source& source)
{
    if (auto inputSource = std::dynamic_pointer_cast<InputSource>(source))
        return describeInputSource(inputSource);
    QJsonObject description{{"uuid", source->uuid().toString(QUuid::WithoutBraces)},
                            {"name", source->name()},
                            {"color", source->color().name(QColor::HexArgb)},
                            {"active", source->active()},
                            {"kind", "basic"},
                            {"controls", QJsonArray{"name", "color", "active"}},
                            {"archiveFileControl", false}};
    if (auto stored = std::dynamic_pointer_cast<Stored>(source))
        describeStoredSource(description, stored);
    else if (auto filter = std::dynamic_pointer_cast<FilterSource>(source))
        describeFilterSource(description, filter);
    else if (auto composite = std::dynamic_pointer_cast<Union>(source))
        describeUnionSource(description, composite);
    else if (auto window = std::dynamic_pointer_cast<Windowing>(source))
        describeWindowingSource(description, window);
    else if (auto standard = std::dynamic_pointer_cast<StandardLine>(source))
        describeStandardSource(description, standard);
    else if (auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(source))
        describeEqualizerSource(description, equalizer);
    return description;
}

void collectSourceDescriptions(SourceList* list, QJsonArray& inputSources, QJsonArray& analysisSources)
{
    for (const auto& source : *list) {
        if (!source || std::dynamic_pointer_cast<remote::Item>(source))
            continue;
        auto description = describeSource(source);
        if (std::dynamic_pointer_cast<InputSource>(source))
            inputSources.append(description);
        description["selectableInput"] = !std::dynamic_pointer_cast<Source::Group>(source);
        analysisSources.append(description);
        if (auto group = std::dynamic_pointer_cast<Source::Group>(source))
            collectSourceDescriptions(group->sourceList(), inputSources, analysisSources);
    }
}

QJsonObject apiMessage(const QString& message)
{
    QJsonObject object;
    object["api"] = "OpenForkMeasure";
    object["version"] = APP_GIT_VERSION;
    object["protocolVersion"] = PROTOCOL_VERSION;
    object["message"] = message;
    return object;
}

void addSourceProperties(QJsonObject& object, QObject* target, const Shared::Source& source)
{
    for (int i = 0; i < target->metaObject()->propertyCount(); ++i) {
        auto property = target->metaObject()->property(i);

        switch (metaTypeId(property)) {
        case QMetaType::Bool:
            object[property.name()] = property.read(target).toBool();
            break;

        case QMetaType::UInt:
        case QMetaType::Int:
        case QMetaType::Long:
            object[property.name()] = property.read(target).toInt();
            break;

        case QMetaType::Float:
            object[property.name()] = property.read(target).toFloat();
            break;

        case QMetaType::Double:
            object[property.name()] = property.read(target).toDouble();
            break;

        case QMetaType::QString:
            object[property.name()] = property.read(target).toString();
            break;

        case QMetaType::QColor: {
            QJsonObject color;
            if (source) {
                color["red"] = source->color().red();
                color["green"] = source->color().green();
                color["blue"] = source->color().blue();
                color["alpha"] = source->color().alpha();
            }
            object[property.name()] = color;
            break;
        }
        case QMetaType::User: {
            object[property.name()] = property.read(target).toInt();
        }
        default:;
        }
    }
}

QByteArray sourceSettingsReply(const QUuid& sourceId, QObject* target, const Shared::Source& source)
{
    auto object = apiMessage("sourceSettings");
    object["uuid"] = sourceId.toString();
    addSourceProperties(object, target, source);

    if (auto group = std::dynamic_pointer_cast<Source::Group>(source)) {
        QJsonArray subSources{};
        for (const auto& subSource : *group->sourceList()) {
            if (source && !std::dynamic_pointer_cast<remote::Item>(subSource)) {
                QJsonObject subSourceObject;
                subSourceObject["uuid"] = subSource->uuid().toString();
                subSourceObject["objectName"] = subSource->objectName();
                subSources.push_back(subSourceObject);
            }
        }

        object["sources"] = subSources;
    }
    return QJsonDocument(std::move(object)).toJson(QJsonDocument::JsonFormat::Compact);
}

QByteArray sourceDataReply(const Shared::Source& source)
{
    auto object = apiMessage("sourceData");
    object["uuid"] = source->uuid().toString();
    object["levels"] = source->levels();
    if (const auto inputSource = std::dynamic_pointer_cast<InputSource>(source)) {
        object["liveObservation"] = inputSource->liveObservation();
        object["liveLeq"] = liveLevels(*inputSource);
        object["liveLeqWindows"] = liveLeqWindows(*inputSource);
        object["timeline"] = liveTimeline(*inputSource);
        object["timeZone"] = QString::fromUtf8(QTimeZone::systemTimeZoneId());
        object["estimatedDelta"] = double(inputSource->estimatedDelta());
        object["sampleRate"] = double(inputSource->sampleRate());
    }

    QJsonArray ftdata;
    QJsonArray ftcell = {0, 0, 0, 0, 0, 0, 0};
    source->lock();
    for (unsigned int i = 0; i < source->frequencyDomainSize(); ++i) {
        ftcell[0] = static_cast<double>(source->frequency(i));
        ftcell[1] = static_cast<double>(source->module(i));
        ftcell[2] = static_cast<double>(source->magnitudeRaw(i));
        ftcell[3] = static_cast<double>(source->phase(i).arg());
        ftcell[4] = static_cast<double>(source->coherence(i));
        ftcell[5] = static_cast<double>(source->peakSquared(i));
        ftcell[6] = static_cast<double>(source->meanSquared(i));

        ftdata.append(ftcell);
    }
    object["ftdata"] = std::move(ftdata);

    QJsonArray timeData;
    QJsonArray timeCell = {0, 0};
    for (unsigned int i = 0; i < source->timeDomainSize(); ++i) {
        timeCell[0] = source->impulseTime(i);
        timeCell[1] = source->impulseValue(i);

        timeData.append(timeCell);
    }
    object["timeData"] = std::move(timeData);
    source->unlock();

    return QJsonDocument(std::move(object)).toJson(QJsonDocument::JsonFormat::Compact);
}

QByteArray sourceNotFoundReply()
{
    auto object = apiMessage("error");
    object["string"] = "source not found";
    return QJsonDocument(std::move(object)).toJson(QJsonDocument::JsonFormat::Compact);
}

QByteArray errorReply(const QString& text)
{
    return QJsonDocument(QJsonObject{{"message", "error"}, {"string", text}}).toJson(QJsonDocument::Compact);
}

} // namespace

struct Server::CommandOutcome {
    bool ok = false;
    bool pending = false;
    QVariantMap result;
    QString error;
};

QString Server::generatorChangeBlocker(const QJsonObject& args) const
{
    if (!m_generatorEnable || !m_generator)
        return tr("The server has not granted generator control.");
    if (!confirmed(args))
        return tr("Generator changes require explicit confirmation.");
    const auto statusTime = QDateTime::fromString(m_worker->lastUpdateUtc(), Qt::ISODateWithMs);
    if (m_worker->connectionState() != "ready" || !m_worker->status().contains("activeMeasurements") ||
        !statusTime.isValid() || statusTime.msecsTo(QDateTime::currentDateTimeUtc()) > 5000)
        return tr("A current worker status is required for generator changes.");
    if (m_worker->status().value("activeMeasurements").toInt() != 0)
        return tr("Generator changes are unavailable during an active recording.");
    return {};
}

void Server::setGeneratorDevice(const QString& deviceId, CommandOutcome& out)
{
    bool found = false;
    for (const auto& device : devices())
        found |= device.id() == deviceId && !device.outputChannels().isEmpty();
    if (!found) {
        out.error = tr("Select an available host output device.");
        return;
    }
    m_generator->setDeviceId(deviceId);
    out.ok = out.pending = true;
}

void Server::setGeneratorChannels(const QJsonArray& requested, CommandOutcome& out)
{
    QStringList names;
    for (const auto& device : devices())
        if (device.id() == m_generator->deviceId() && !device.outputChannels().isEmpty())
            names = device.outputChannels();
    QSet<int> channels;
    bool valid = !names.isEmpty() && requested.size() <= names.size();
    for (const auto& channel : requested) {
        const int index = channel.toInt(-1);
        if (!channel.isDouble() || channel.toDouble() != index || index < 0 || index >= names.size() ||
            channels.contains(index))
            valid = false;
        channels.insert(index);
    }
    if (!valid) {
        out.error = tr("Select valid, distinct channels on the current host output device.");
        return;
    }
    m_generator->setChannels(channels);
    out.ok = out.pending = true;
}

void Server::setGeneratorSweep(const QJsonObject& sweep, CommandOutcome& out)
{
    const auto start = sweep.value("start");
    const auto end = sweep.value("end");
    if (!(start.isDouble() && end.isDouble() && start.toDouble() == double(start.toInt()) &&
          end.toDouble() == double(end.toInt()) && start.toInt() >= 20 && end.toInt() <= 20000 &&
          start.toInt() < end.toInt())) {
        out.error = tr("Invalid sweep frequency range.");
        return;
    }
    m_generator->setStartFrequency(start.toInt());
    m_generator->setEndFrequency(end.toInt());
    out.ok = out.pending = true;
}

bool Server::applyGeneratorValue(const QString& field, const QJsonValue& value)
{
    if (field == "enabled" && value.isBool())
        m_generator->setEnabled(value.toBool());
    else if (field == "gain" && value.isDouble() && value.toDouble() >= -140 && value.toDouble() <= 0)
        m_generator->setGain(float(value.toDouble()));
    else if (field == "frequency" && integerIn(value, 0, 192000))
        m_generator->setFrequency(value.toInt());
    else if (field == "type" && integerIn(value, 0, m_generator->getAvailableTypes().size() - 1))
        m_generator->setType(value.toInt());
    else if (field == "duration" && value.isDouble() && value.toDouble() >= 0.5 && value.toDouble() <= 60)
        m_generator->setDuration(float(value.toDouble()));
    else if (field == "evenPolarity" && value.isBool())
        m_generator->setEvenPolarity(value.toBool());
    else
        return false;
    return true;
}

void Server::commandSetGenerator(const QJsonObject& args, CommandOutcome& out)
{
    out.error = generatorChangeBlocker(args);
    if (!out.error.isEmpty())
        return;
    const auto field = argString(args, "field");
    const auto value = args.value("value");
    if (field == "deviceId" && value.isString())
        setGeneratorDevice(value.toString(), out);
    else if (field == "channels" && value.isArray())
        setGeneratorChannels(value.toArray(), out);
    else if (field == "sweep" && value.isObject())
        setGeneratorSweep(value.toObject(), out);
    else if (applyGeneratorValue(field, value))
        out.ok = out.pending = true;
    else
        out.error = tr("Invalid or unsupported generator setting.");
}

Shared::Source Server::sourceSettingTarget(const QJsonObject& args, const QUuid& sourceId) const
{
    auto target = m_sourceList->getByUUid(sourceId);
    if (!args.contains("bandIndex"))
        return target;
    const auto parent = std::dynamic_pointer_cast<Source::Equalizer>(target);
    const auto band = args.value("bandIndex");
    const auto bandIndex = band.toInt(-1);
    const QSet<QString> fields{"name", "color", "active", "type", "order", "cornerFrequency", "gain", "q", "autoName"};
    if (!parent || !band.isDouble() || band.toDouble() != double(bandIndex) || bandIndex < 0 ||
        bandIndex >= int(parent->size()) || !fields.contains(argString(args, "field")))
        return {};
    return parent->sourceList()->get_ref(bandIndex);
}

bool Server::frozenByPreparation(const QUuid& sourceId) const
{
    bool frozen = false;
    for (const auto& entry : m_workspace->measurements()) {
        const auto measurement = entry.toMap();
        if (measurement.value("state").toString() != "preparing" &&
            measurement.value("state").toString() != "recording-requested")
            continue;
        for (const auto& point : measurement.value("points").toList())
            frozen |= QUuid(point.toMap().value("snapshot").toMap().value("sourceId").toString()) == sourceId;
    }
    return frozen;
}

QString Server::sourceChangeBlocker(const QJsonObject& args, const Shared::Source& target, bool frozen) const
{
    const auto statusTime = QDateTime::fromString(m_worker->lastUpdateUtc(), Qt::ISODateWithMs);
    if (!target || std::dynamic_pointer_cast<remote::Item>(target))
        return tr("Select an existing local host source.");
    if (!confirmed(args))
        return tr("Source changes require explicit confirmation.");
    if (m_worker->connectionState() != "ready" || !statusTime.isValid() ||
        statusTime.msecsTo(QDateTime::currentDateTimeUtc()) > 5000 ||
        !m_worker->status().contains("activeMeasurements"))
        return tr("A current worker status is required for source changes.");
    if (m_worker->status().value("activeMeasurements").toInt() != 0 || frozen)
        return tr("Source changes are locked by an active capture or frozen preparation.");
    return {};
}

bool Server::storeSourceCopy(Abstract::Source& source)
{
    const auto saved = source.store();
    if (!saved)
        return false;
    saved->setActive(true);
    m_sourceList->appendItem(saved, true);
    return true;
}

std::optional<bool> Server::applyUnionSetting(const Shared::Source& target, const QString& field,
                                              const QJsonValue& value, CommandOutcome& out)
{
    const auto composite = std::dynamic_pointer_cast<Union>(target);
    if (!composite)
        return std::nullopt;
    if (const auto handled = applyUnionParameter(composite, field, value))
        return handled;
    if (field != "input" || !value.isObject())
        return std::nullopt;
    const auto input = value.toObject();
    const auto index = input.value("index").toInt(-1);
    const auto inputId = input.value("sourceId").toString();
    const auto id = QUuid(inputId);
    const auto candidate = id.isNull() ? Shared::Source() : m_sourceList->getByUUid(id);
    bool linked = false;
    if (input.value("sourceId").isString() && index >= 0 && index < composite->count() &&
        (inputId.isEmpty() || linkableSource(target, candidate)))
        linked = composite->setSource(index, candidate);
    if (!linked)
        out.error = tr("Select an available host source without a cycle or an overly complex source graph.");
    return linked;
}

std::optional<bool> Server::applyWindowingSetting(const Shared::Source& target, const QString& field,
                                                  const QJsonValue& value, CommandOutcome& out)
{
    const auto window = std::dynamic_pointer_cast<Windowing>(target);
    if (!window)
        return std::nullopt;
    if (const auto handled = applyWindowingParameter(window, field, value))
        return handled;
    if (field != "input" || !value.isString())
        return std::nullopt;
    const auto candidate = m_sourceList->getByUUid(QUuid(value.toString()));
    const bool linked = value.toString().isEmpty() || linkableSource(target, candidate);
    if (linked)
        window->setSource(candidate);
    else
        out.error = tr("Select an available host source without a cycle or an overly complex source graph.");
    return linked;
}

bool Server::applyInputSetting(const std::shared_ptr<InputSource>& source, const QString& field,
                               const QJsonValue& value)
{
    if (applyInputParameter(*source, field, value))
        return true;
    if (field == "store" && value.isNull())
        return storeSourceCopy(*source);
    if (field == "deviceId" && value.isString()) {
        for (const auto& device : devices()) {
            if (device.id() == value.toString() && !device.inputChannels().isEmpty()) {
                source->setDeviceId(device.id());
                return source->deviceId() == device.id();
            }
        }
    } else if ((field == "dataChanel" || field == "referenceChanel") && value.isDouble()) {
        for (const auto& device : devices()) {
            if (device.id() == source->deviceId() && integerIn(value, 0, device.inputChannels().size())) {
                if (field == "dataChanel")
                    source->setDataChanel(value.toInt());
                else
                    source->setReferenceChanel(value.toInt());
                return true;
            }
        }
    }
    return false;
}

void Server::applySourceSetting(const Shared::Source& target, const QString& field, const QJsonValue& value,
                                CommandOutcome& out)
{
    const auto source = std::dynamic_pointer_cast<InputSource>(target);
    std::optional<bool> handled = applyCommonSetting(target, field, value);
    if (!handled)
        handled = applyStoredSetting(target, field, value);
    if (!handled)
        handled = applyFilterSetting(target, field, value);
    if (!handled)
        handled = applyUnionSetting(target, field, value, out);
    if (!handled)
        handled = applyWindowingSetting(target, field, value, out);
    if (!handled)
        handled = applyStandardSetting(target, field, value);
    if (!handled)
        handled = applyEqualizerSetting(target, field, value);
    if (!handled)
        handled = applySampleRateSetting(target, field, value);
    if (!handled && field == "store" && value.isNull() &&
        (std::dynamic_pointer_cast<FilterSource>(target) || std::dynamic_pointer_cast<Windowing>(target) ||
         std::dynamic_pointer_cast<Union>(target)))
        handled = storeSourceCopy(*target);
    if (handled)
        out.ok = *handled;
    else if (!source)
        out.error = tr("This host source does not support that control.");
    else
        out.ok = applyInputSetting(source, field, value);
    if (!out.ok && out.error.isEmpty())
        out.error =
            ((field == "gain" || field == "autoGain94") && source && !source->configurationError().isEmpty())
                ? source->configurationError()
                : tr("Invalid or unavailable source setting. Calibration files and archives must be managed locally on the host.");
}

void Server::commandSetSource(const QJsonObject& args, CommandOutcome& out)
{
    const auto sourceId = QUuid(argString(args, "sourceId"));
    const auto target = sourceSettingTarget(args, sourceId);
    const auto field = argString(args, "field");
    const auto value = args.value("value");
    const bool frozen = frozenByPreparation(sourceId);
    out.error = sourceChangeBlocker(args, target, frozen);
    if (out.error.isEmpty())
        applySourceSetting(target, field, value, out);
}

void Server::commandCreateJob(const QJsonObject& args, CommandOutcome& out)
{
    QSet<QString> existing;
    for (const auto& job : m_workspace->jobs())
        existing.insert(job.toMap().value("id").toString());
    out.ok =
        m_workspace->createJob(argString(args, "name"), argString(args, "profileId"),
                               args.value("assessmentRules").toArray().toVariantList(), argString(args, "rationale"));
    if (!out.ok)
        return;
    for (const auto& job : m_workspace->jobs()) {
        const auto id = job.toMap().value("id").toString();
        if (!existing.contains(id))
            out.result.insert("jobId", id);
    }
}

void Server::commandSaveProfile(const QJsonObject& args, CommandOutcome& out)
{
    if (!args.value("assessmentRules").isArray() || !args.value("name").isString() ||
        !args.value("rationale").isString() || (args.contains("profileId") && !args.value("profileId").isString()))
        out.error = tr("Invalid saved profile settings.");
    else
        out.ok =
            m_workspace->saveProfile(argString(args, "name"), args.value("assessmentRules").toArray().toVariantList(),
                                     argString(args, "rationale"), argString(args, "profileId"));
}

void Server::commandAddPoint(const QJsonObject& args, CommandOutcome& out)
{
    const auto sourceId = QUuid(argString(args, "sourceId"));
    const auto source = std::dynamic_pointer_cast<InputSource>(m_sourceList->getByUUid(sourceId));
    if (!source) {
        out.error = tr("Select an existing server input source.");
        return;
    }
    auto chain = args.value("chain").toObject().toVariantMap();
    chain.remove("sourceSnapshot");
    chain.insert("sourceSnapshot", source->toJSON().toVariantMap());
    out.ok = m_workspace->addPoint(argString(args, "jobId"), argString(args, "name"),
                                   sourceId.toString(QUuid::WithoutBraces), chain);
}

void Server::commandPrepareMeasurement(const QJsonObject& args, CommandOutcome& out)
{
    QSet<QString> existing;
    for (const auto& measurement : m_workspace->measurements())
        existing.insert(measurement.toMap().value("id").toString());
    out.ok = m_workspace->prepareMeasurement(argString(args, "jobId"), argString(args, "name"),
                                             argString(args, "operatorName"));
    if (!out.ok)
        return;
    for (const auto& measurement : m_workspace->measurements()) {
        const auto id = measurement.toMap().value("id").toString();
        if (!existing.contains(id))
            out.result.insert("measurementId", id);
    }
}

void Server::startCheckRecording(const QVariantMap& request, const QString& measurementPointId, const QString& phase,
                                 CommandOutcome& out)
{
    const auto checkId = request.value("measurementId").toString();
    out.ok = m_worker->startRecording(request);
    if (!out.ok) {
        out.error = m_worker->lastError();
        return;
    }
    m_acousticChecks.insert(checkId, {{"measurementPointId", measurementPointId}, {"phase", phase}});
    m_worker->observeRecording(checkId, QStringLiteral("remote-server"));
    m_observedMeasurements.insert(checkId);
    out.result = {{"captureId", checkId}};
    out.pending = true;
}

void Server::forgetCheck(const QString& checkId)
{
    m_acousticChecks.remove(checkId);
    m_worker->releaseRecording(checkId, QStringLiteral("remote-server"));
    m_observedMeasurements.remove(checkId);
}

void Server::commandCaptureCheck(const QJsonObject& args, CommandOutcome& out)
{
    const auto measurementPointId = argString(args, "measurementPointId");
    const auto phase = argString(args, "phase");
    releaseStoppedChecks(measurementPointId, phase);
    if (!confirmed(args) || m_worker->connectionState() != "ready") {
        out.error = tr("An explicit confirmation and a ready worker are required.");
        return;
    }
    if (m_acousticChecks.size() >= 8) {
        out.error = tr("Too many pending acoustic checks.");
        return;
    }
    const auto duration = args.value("durationSeconds");
    bool alreadyRequested = false;
    for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it)
        alreadyRequested |= it.value().value("measurementPointId").toString() == measurementPointId &&
                            it.value().value("phase").toString() == phase;
    if (alreadyRequested) {
        out.error = tr("A check for this point and phase is already pending.");
    } else if (!args.value("referenceDb").isDouble() || !args.value("frequencyHz").isDouble() || !duration.isDouble() ||
               duration.toDouble() != double(duration.toInt())) {
        out.error = tr("Invalid acoustic check parameters.");
    } else {
        const auto request =
            m_workspace->prepareAcousticCheck(measurementPointId, phase, args.value("referenceDb").toDouble(),
                                              args.value("frequencyHz").toDouble(), duration.toInt());
        if (!request.isEmpty())
            startCheckRecording(request, measurementPointId, phase, out);
    }
}

QString Server::latestCheckId(const QString& measurementPointId) const
{
    QString documentedCheck;
    for (const auto& measurement : m_workspace->measurements())
        for (const auto& point : measurement.toMap().value("points").toList()) {
            const auto prepared = point.toMap();
            if (prepared.value("id").toString() == measurementPointId) {
                const auto checks = prepared.value("checks").toList();
                if (!checks.isEmpty())
                    documentedCheck = checks.last().toMap().value("id").toString();
            }
        }
    return documentedCheck;
}

void Server::recordCapturedCheck(const QJsonObject& args, const QString& checkId, const QString& directory, bool post,
                                 CommandOutcome& out)
{
    const auto measurementPointId = argString(args, "measurementPointId");
    out.ok = m_workspace->recordGuidedCheck(measurementPointId, directory, argString(args, "expectedDigest"), post);
    if (out.ok) {
        const auto documentedCheck = latestCheckId(measurementPointId);
        if (documentedCheck.isEmpty()) {
            out.ok = false;
            out.error = tr("The documented calibration check could not be reloaded.");
        } else if (args.value("applyGain") == QJsonValue(true)) {
            out.result = m_workspace->applyCapturedGain(measurementPointId, documentedCheck, true);
            out.ok = !out.result.isEmpty();
        } else {
            out.result = {{"checkId", documentedCheck}};
        }
    }
    if (out.ok)
        forgetCheck(checkId);
}

void Server::commandCapturedCheck(const QString& operation, const QJsonObject& args, CommandOutcome& out)
{
    const auto checkId = argString(args, "captureId");
    const auto check = m_acousticChecks.value(checkId);
    const auto recording = m_worker->recordingFor(checkId);
    if (check.isEmpty() || check.value("measurementPointId").toString() != argString(args, "measurementPointId") ||
        !recording.value("fresh").toBool() || recording.value("measurementId").toString() != checkId ||
        recording.value("state").toString() != "stopped" || recording.value("directory").toString().isEmpty()) {
        out.error = tr("A fresh, completed check for the targeted point is required.");
        return;
    }
    const auto measurementPointId = argString(args, "measurementPointId");
    const auto directory = QDir(recording.value("directory").toString()).filePath(measurementPointId);
    const auto post = check.value("phase").toString() == "post";
    if (operation == "inspectCapturedCheck") {
        out.result = m_workspace->inspectGuidedCheck(measurementPointId, directory, post);
        out.ok = !out.result.isEmpty();
    } else {
        recordCapturedCheck(args, checkId, directory, post, out);
    }
}

void Server::commandCaptureLocation(const QJsonObject& args, CommandOutcome& out)
{
    const auto measurementPointId = argString(args, "measurementPointId");
    releaseStoppedChecks(measurementPointId, "location", argString(args, "baselineId"));
    if (m_worker->connectionState() != "ready" || m_acousticChecks.size() >= 8 ||
        !args.value("durationSeconds").isDouble() ||
        args.value("durationSeconds").toDouble() != args.value("durationSeconds").toInt()) {
        out.error = tr("A ready worker and a valid comparison duration are required.");
        return;
    }
    const auto request = m_workspace->prepareLocationCheck(
        measurementPointId, argString(args, "position"), argString(args, "locationName"),
        args.value("durationSeconds").toInt(), args.value("signalSettings").toObject().toVariantMap(),
        argString(args, "baselineId"));
    if (!request.isEmpty())
        startCheckRecording(request, measurementPointId, "location", out);
}

bool Server::locationCapturesReady(const QStringList& captureIds, const QString& measurementPointId) const
{
    bool valid = true;
    for (const auto& id : captureIds) {
        const auto check = m_acousticChecks.value(id);
        const auto recording = m_worker->recordingFor(id);
        valid &= check.value("measurementPointId").toString() == measurementPointId &&
                 check.value("phase").toString() == "location" && recording.value("fresh").toBool() &&
                 recording.value("state").toString() == "stopped";
    }
    return valid;
}

void Server::commandLocationCheck(const QString& operation, const QJsonObject& args, CommandOutcome& out)
{
    const auto measurementPointId = argString(args, "measurementPointId");
    const auto ids = operation == "inspectLocation"
                         ? QStringList{argString(args, "captureId")}
                         : QStringList{argString(args, "baselineId"), argString(args, "targetId")};
    if (!locationCapturesReady(ids, measurementPointId)) {
        out.error = tr("Completed, verified location captures for this measurement are required.");
        return;
    }
    out.result = operation == "inspectLocation"
                     ? m_workspace->inspectLocationCheck(measurementPointId, argString(args, "captureId"))
                     : m_workspace->applyCapturedLocation(measurementPointId, argString(args, "baselineId"),
                                                          argString(args, "targetId"), confirmed(args));
    out.ok = !out.result.isEmpty();
    if (out.ok && operation == "applyLocation")
        for (const auto& id : ids)
            forgetCheck(id);
}

void Server::commandPrepareRecording(const QJsonObject& args, CommandOutcome& out)
{
    const auto enabled = args.value("eventAudioEnabled");
    const auto budget = args.value("eventAudioBudgetBytes");
    const bool invalidBudget =
        args.contains("eventAudioBudgetBytes") && (!budget.isDouble() || !std::isfinite(budget.toDouble()) ||
                                                   std::floor(budget.toDouble()) != budget.toDouble() ||
                                                   budget.toDouble() < 48 || budget.toDouble() > 9007199254740991.0);
    if ((args.contains("eventAudioEnabled") && !enabled.isBool()) || invalidBudget ||
        (enabled == QJsonValue(true) && !args.contains("eventAudioBudgetBytes"))) {
        out.error = tr("Invalid event-audio recording options.");
        return;
    }
    out.result = m_workspace->prepareRecording(
        argString(args, "measurementId"), args.value("confirmedUnvalidated") == QJsonValue(true),
        enabled == QJsonValue(true), budget.isDouble() ? qint64(budget.toDouble()) : 1073741824LL);
    out.ok = !out.result.isEmpty();
}

void Server::commandStartRecording(const QJsonObject& args, CommandOutcome& out)
{
    QVariantMap request;
    const auto measurementId = argString(args, "measurementId");
    if (!confirmed(args))
        out.error = tr("Starting a recording requires explicit confirmation.");
    else if (m_worker->connectionState() != "ready")
        out.error = tr("The measurement worker is not ready.");
    else if (m_workspace->validateRecordingRequest(measurementId, request)) {
        out.ok = m_worker->startRecording(request);
        out.pending = out.ok;
        if (!out.ok)
            out.error = m_worker->lastError();
    }
}

void Server::commandStopRecording(const QJsonObject& args, CommandOutcome& out)
{
    const auto measurementId = argString(args, "measurementId");
    const auto recording = m_worker->recordingFor(measurementId);
    if (!confirmed(args))
        out.error = tr("Stopping a recording requires explicit confirmation.");
    else if (QUuid(measurementId).isNull() || !recording.value("fresh").toBool() ||
             recording.value("measurementId").toString() != measurementId ||
             recording.value("state").toString() != "recording")
        out.error = tr("A fresh recording status for the targeted measurement is required.");
    else {
        out.ok = m_worker->stopRecording(measurementId);
        out.pending = out.ok;
        if (!out.ok)
            out.error = m_worker->lastError();
    }
}

void Server::commandImportRecordedMeasurement(const QJsonObject& args, CommandOutcome& out)
{
    const auto measurementId = argString(args, "measurementId");
    const auto recording = m_worker->recordingFor(measurementId);
    if (!recording.value("fresh").toBool() || recording.value("measurementId").toString() != measurementId ||
        !QStringList{"stopped", "incomplete", "interrupted"}.contains(recording.value("state").toString()) ||
        recording.value("directory").toString().isEmpty())
        out.error = tr("A fresh, ended server recording is required.");
    else
        out.ok = m_workspace->importRecordedMeasurement(measurementId, recording.value("directory").toString());
}

void Server::commandSetLocationEnabled(const QJsonObject& args, CommandOutcome& out)
{
    if (!args.value("enabled").isBool()) {
        out.error = tr("Select whether to enable the measured correction.");
        return;
    }
    out.result = m_workspace->setLocationEnabled(argString(args, "measurementPointId"), args.value("enabled").toBool());
    out.ok = !out.result.isEmpty();
}

void Server::runWorkspaceOperation(const QString& operation, const QJsonObject& args, CommandOutcome& out)
{
    if (operation == "setGenerator") {
        commandSetGenerator(args, out);
    } else if (operation == "setSource") {
        commandSetSource(args, out);
    } else if (operation == "createJob") {
        commandCreateJob(args, out);
    } else if (operation == "renameJob") {
        out.ok = m_workspace->renameJob(argString(args, "jobId"), argString(args, "name"));
    } else if (operation == "updateJobDetails") {
        out.ok = m_workspace->updateJobDetails(argString(args, "jobId"), argString(args, "venue"),
                                               argString(args, "client"));
    } else if (operation == "updateJobProfile") {
        out.ok = m_workspace->updateJobProfile(argString(args, "jobId"), argString(args, "profileId"),
                                               args.value("assessmentRules").toArray().toVariantList(),
                                               argString(args, "rationale"));
    } else if (operation == "saveProfile") {
        commandSaveProfile(args, out);
    } else if (operation == "deleteProfile") {
        out.ok = m_workspace->deleteProfile(argString(args, "profileId"));
    } else if (operation == "updateAudienceLocation") {
        out.ok = m_workspace->updateAudienceLocation(argString(args, "jobId"), argString(args, "jobPointId"),
                                                     args.value("location").toObject().toVariantMap());
    } else if (operation == "archiveDraft") {
        out.ok = m_workspace->archiveDraft(argString(args, "jobId"));
    } else if (operation == "cancelPreparation") {
        out.ok = m_workspace->cancelPreparation(argString(args, "measurementId"), argString(args, "reason"));
    } else if (operation == "addPoint") {
        commandAddPoint(args, out);
    } else if (operation == "prepareMeasurement") {
        commandPrepareMeasurement(args, out);
    } else if (operation == "captureCheck") {
        commandCaptureCheck(args, out);
    } else if (operation == "inspectCapturedCheck" || operation == "recordCapturedCheck") {
        commandCapturedCheck(operation, args, out);
    } else if (operation == "setLocationEnabled") {
        commandSetLocationEnabled(args, out);
    } else if (operation == "captureLocation") {
        commandCaptureLocation(args, out);
    } else if (operation == "inspectLocation" || operation == "applyLocation") {
        commandLocationCheck(operation, args, out);
    } else if (operation == "applyCapturedGain") {
        out.result = m_workspace->applyCapturedGain(argString(args, "measurementPointId"), argString(args, "checkId"),
                                                    confirmed(args));
        out.ok = !out.result.isEmpty();
    } else if (operation == "prepareRecording") {
        commandPrepareRecording(args, out);
    } else if (operation == "startRecording") {
        commandStartRecording(args, out);
    } else if (operation == "stopRecording") {
        commandStopRecording(args, out);
    } else if (operation == "importRecordedMeasurement") {
        commandImportRecordedMeasurement(args, out);
    } else {
        out.error = tr("This operation is not permitted remotely.");
    }
}

void Server::rememberCommandResult(const QUuid& id, const QByteArray& request, const QByteArray& response)
{
    m_commandResults.insert(id, {request, response});
    m_commandOrder.append(id);
    if (m_commandOrder.size() > 256)
        m_commandResults.remove(m_commandOrder.takeFirst());
}

QByteArray Server::workspaceCommand(const QJsonObject& message)
{
    const auto id = QUuid(message.value("commandId").toString());
    const auto operation = message.value("operation").toString();
    const auto args = message.value("arguments").toObject();
    const auto encoded = QJsonDocument(message).toJson(QJsonDocument::Compact);
    if (!m_controlEnabled)
        return commandReply(id, operation, "denied", tr("The server has not granted remote control."));
    if (id.isNull() || operation.size() > 64 || !message.value("arguments").isObject() || encoded.size() > 65536)
        return commandReply(id, operation, "rejected", tr("Invalid command."));
    if (m_commandResults.contains(id)) {
        const auto previous = m_commandResults.value(id);
        return previous.first == encoded
                   ? previous.second
                   : commandReply(id, operation, "rejected",
                                  tr("Command identifier was already used for a different request."));
    }
    if (operation == "deleteJob" || operation == "deleteMeasurement")
        return commandReply(id, operation, "denied",
                            tr("Measurements and jobs must be deleted locally on the measurement host."));
    if (operation == "saveReportLayout" || operation == "deleteReportLayout")
        return commandReply(id, operation, "denied",
                            tr("Report layouts must be changed locally on the measurement host."));

    QByteArray response;
    if (!m_workspace || !m_worker || (!m_workspace->ready() && !m_workspace->initialize())) {
        response = commandReply(id, operation, "rejected", tr("Workspace unavailable."));
    } else {
        CommandOutcome out;
        runWorkspaceOperation(operation, args, out);
        if (!out.ok && out.error.isEmpty())
            out.error = m_workspace->lastError();
        response = commandReply(id, operation, out.ok ? (out.pending ? "pending" : "completed") : "rejected", out.error,
                                out.result);
    }
    rememberCommandResult(id, encoded, response);
    return response;
}

QByteArray Server::prepareWorkspaceSnapshot()
{
    if (!m_workspace || !m_worker || (!m_workspace->ready() && !m_workspace->initialize()))
        return errorReply(tr("Workspace unavailable."));
    if (!m_defaultJobEnsured) {
        if (!m_workspace->ensureDefaultJob())
            return errorReply(m_workspace->lastError());
        m_defaultJobEnsured = true;
    }
    return {};
}

QByteArray Server::recordingTimelineReply(const QJsonObject& request)
{
    const auto id = request.value("requestId").toString();
    const auto measurementId = request.value("measurementId").toString();
    const auto measurementPointId = request.value("measurementPointId").toString();
    const auto from = request.value("fromSeconds");
    const auto to = request.value("toSeconds");
    if (!m_workspace || QUuid(id).isNull() || QUuid(measurementId).isNull() || QUuid(measurementPointId).isNull() ||
        !from.isDouble() || !to.isDouble() || from.toDouble() < 0 || to.toDouble() <= from.toDouble() ||
        to.toDouble() > 366 * 24 * 60 * 60)
        return {};
    const auto result =
        m_workspace->recordingTimeline(measurementId, measurementPointId, from.toDouble(), to.toDouble(), 360);
    return QJsonDocument(QJsonObject{{"message", "timelineResult"},
                                     {"protocolVersion", PROTOCOL_VERSION},
                                     {"requestId", id},
                                     {"measurementId", measurementId},
                                     {"measurementPointId", measurementPointId},
                                     {"result", withoutLocalPaths(QJsonObject::fromVariantMap(result))}})
        .toJson(QJsonDocument::Compact);
}

QSet<QString> Server::syncObservedRecordings()
{
    QSet<QString> wanted;
    QSet<QString> knownMeasurements;
    for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it) {
        wanted.insert(it.key());
        if (!m_observedMeasurements.contains(it.key()))
            m_worker->observeRecording(it.key(), QStringLiteral("remote-server"));
    }
    for (const auto& value : m_workspace->measurements()) {
        const auto measurement = value.toMap();
        knownMeasurements.insert(measurement.value("id").toString());
        if (measurement.value("state").toString() == "recording-requested") {
            const auto id = measurement.value("id").toString();
            if (!id.isEmpty()) {
                wanted.insert(id);
                if (!m_observedMeasurements.contains(id))
                    m_worker->observeRecording(id, QStringLiteral("remote-server"));
            }
        }
    }
    for (const auto& id : std::as_const(m_observedMeasurements)) {
        if (!wanted.contains(id))
            m_worker->releaseRecording(id, QStringLiteral("remote-server"));
    }
    m_observedMeasurements = wanted;
    return knownMeasurements;
}

QVariantMap Server::recordingSnapshots(const QSet<QString>& knownMeasurements) const
{
    auto recordings = m_worker->recordings();
    for (auto it = recordings.begin(); it != recordings.end(); ++it) {
        auto recording = it.value().toMap();
        recording.remove("directory");
        recording["statusAgeMs"] = m_worker->recordingAgeMs(it.key());
        if (knownMeasurements.contains(it.key()))
            recording["assessment"] = m_workspace->assessRecording(
                it.key(), recording.value("points").toList(),
                recording.value("fresh").toBool() && recording.value("state").toString() == "recording");
        it.value() = recording;
    }
    return recordings;
}

QJsonObject Server::generatorSnapshot(const QJsonArray& outputDevices) const
{
    if (!m_generator)
        return {};
    QVariantList channels;
    for (const int channel : m_generator->channels())
        channels.append(channel);
    return QJsonObject{{"controlEnabled", m_controlEnabled && m_generatorEnable},
                       {"enabled", m_generator->getEnabled()},
                       {"gain", m_generator->gain()},
                       {"frequency", m_generator->frequency()},
                       {"type", m_generator->getType()},
                       {"types", QJsonArray::fromStringList(m_generator->getAvailableTypes())},
                       {"duration", m_generator->duration()},
                       {"startFrequency", m_generator->startFrequency()},
                       {"endFrequency", m_generator->endFrequency()},
                       {"evenPolarity", m_generator->evenPolarity()},
                       {"deviceId", m_generator->deviceId()},
                       {"devices", outputDevices},
                       {"controls", QJsonArray{"enabled", "gain", "type", "frequency", "sweep", "duration",
                                               "evenPolarity", "deviceId", "channels"}},
                       {"channels", QJsonArray::fromVariantList(channels)}};
}

// Every layout of the host with its definition, so a remote client can list and read them.
QJsonArray Server::reportLayoutsJson() const
{
    return QJsonArray::fromVariantList(m_workspace->reportLayoutDetails());
}

QByteArray Server::workspaceSnapshotReply()
{
    const auto knownMeasurements = syncObservedRecordings();
    const auto recordings = recordingSnapshots(knownMeasurements);
    const auto deviceList = devices();
    const auto inputDevices = deviceChannelsJson(deviceList, true);
    const auto outputDevices = deviceChannelsJson(deviceList, false);
    QJsonArray inputSources, analysisSources;
    collectSourceDescriptions(m_sourceList.get(), inputSources, analysisSources);
    QVariantMap checks;
    for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it)
        checks.insert(it.key(), it.value());
    const QJsonObject snapshot{{"message", "workspaceSnapshot"},
                               {"protocolVersion", PROTOCOL_VERSION},
                               {"jobs", QJsonArray::fromVariantList(m_workspace->jobs())},
                               {"measurements", QJsonArray::fromVariantList(m_workspace->measurements())},
                               {"profiles", QJsonArray::fromVariantList(m_workspace->profiles())},
                               {"reportLayouts", reportLayoutsJson()},
                               {"metricCatalog", QJsonArray::fromVariantList(m_workspace->metricCatalog())},
                               {"profileTemplatesAvailable", true},
                               {"guidedCaptureWorkflows", true},
                               {"eventAudioRecordingAvailable", true},
                               {"inputSources", inputSources},
                               {"analysisSources", analysisSources},
                               {"inputDevices", inputDevices},
                               {"sourceControls", QJsonArray{"name",
                                                             "color",
                                                             "active",
                                                             "polarity",
                                                             "gain",
                                                             "offset",
                                                             "delay",
                                                             "average",
                                                             "averageType",
                                                             "levelResponse",
                                                             "filtersFrequency",
                                                             "mode",
                                                             "window",
                                                             "inputFilter",
                                                             "deviceId",
                                                             "dataChanel",
                                                             "referenceChanel",
                                                             "calibration",
                                                             "resetAverage",
                                                             "autoGain94",
                                                             "store"}},
                               {"recordings", QJsonObject::fromVariantMap(recordings)},
                               {"workerStatus", QJsonObject::fromVariantMap(m_worker->status())},
                               {"workerState", m_worker->connectionState()},
                               {"lastUpdateUtc", m_worker->lastUpdateUtc()},
                               {"controlEnabled", m_controlEnabled},
                               {"generator", generatorSnapshot(outputDevices)},
                               {"acousticChecks", QJsonObject::fromVariantMap(checks)}};
    return QJsonDocument(withoutLocalPaths(snapshot).toObject()).toJson(QJsonDocument::Compact);
}

QByteArray Server::helloReply()
{
    auto object = prepareMessage("hello");
    object["port"] = m_network.port();
    object["controlEnabled"] = m_controlEnabled;
    QJsonArray sources;
    for (const auto& source : *m_sourceList) {
        if (source && !std::dynamic_pointer_cast<remote::Item>(source))
            sources.append(QJsonObject{{"uuid", source->uuid().toString()}, {"objectName", source->objectName()}});
    }
    object["sources"] = sources;
    object["generator"] = QString();
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QByteArray Server::sourceRequest(const QString& message, const QJsonObject& request)
{
    auto sourceId = QUuid::fromString(request.value("uuid").toString());
    auto source = m_sourceList->getByUUid(sourceId);
    QObject* targetQObject = nullptr;
    if (source) {
        targetQObject = source.get();
    } else if (m_generator && request.value("objectName").toString() == "GeneratorRemote" &&
               sourceId == m_generator->uuid() && generatorEnable()) {
        targetQObject = m_generator.get();
    }
    setLastConnected(request.value("name").toString());

    if (!targetQObject)
        return sourceNotFoundReply();
    if (message == "requestChanged")
        return sourceSettingsReply(sourceId, targetQObject, source);
    if (source && message == "requestData")
        return sourceDataReply(source);
    return {};
}

QByteArray Server::tcpCallback([[maybe_unused]] const QHostAddress&& address, const QByteArray&& data)
{
    auto document = QJsonDocument::fromJson(data);
    if (document.isNull() || !document.isObject() ||
        document.object().value("protocolVersion").toInt() != PROTOCOL_VERSION) {
        return {};
    }

    if (!m_sourceList) {
        return {};
    }
    auto message = document["message"].toString();
    if (message == "workspaceCommand")
        return workspaceCommand(document.object());
    if (message == "workspaceSnapshot") {
        const auto unavailable = prepareWorkspaceSnapshot();
        if (!unavailable.isEmpty())
            return unavailable;
    }
    auto guard = m_sourceList->lock();
    if (message == "reportBegin" || message == "reportStatus" || message == "reportChunk" || message == "reportEnd")
        return reportRequest(document.object());
    if (message == "recordingTimeline")
        return recordingTimelineReply(document.object());
    if (message == "workspaceSnapshot")
        return workspaceSnapshotReply();
    if (message == "hello")
        return helloReply();
    if (message == "update" || message == "command")
        return errorReply(tr("Remote control is unavailable until guarded control is enabled."));
    return sourceRequest(message, document.object());
}

QJsonObject Server::prepareMessage(const QString& message) const
{
    QJsonObject object;
    object["api"] = "OpenForkMeasure";
    object["version"] = APP_GIT_VERSION;
    object["protocolVersion"] = PROTOCOL_VERSION;
    object["host"] = QHostInfo::localHostName();
    object["message"] = message;
    object["uuid"] = m_uuid.toString();
    object["time"] = QTime::currentTime().toString(Qt::ISODate);
    return object;
}

void Server::sourceNotify(const Shared::Source& source, const QString& message, const QJsonValue& data)
{
    Q_UNUSED(source)
    Q_UNUSED(message)
    Q_UNUSED(data)
}

void Server::sendMulticast(const QByteArray& data)
{
    QMetaObject::invokeMethod(&m_network, "sendUDP", Qt::QueuedConnection, Q_ARG(QByteArray, std::move(data)),
                              Q_ARG(QString, m_network.MULTICAST_IP));
}

void Server::sendHello()
{
    auto object = prepareMessage("hello");
    object["port"] = m_network.port();
    object["multicast"] = m_network.MULTICAST_IP;
    QJsonDocument document(std::move(object));
    QByteArray data = document.toJson(QJsonDocument::JsonFormat::Compact);
    QMetaObject::invokeMethod(&m_network, "sendUDP", Qt::QueuedConnection, Q_ARG(QByteArray, std::move(data)));
}

} // namespace remote
