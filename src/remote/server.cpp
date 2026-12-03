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
#include "assessment/assessment.h"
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
#include "workspace/workspace.h"
#include "control/commands.h"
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
namespace
{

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

void Server::setHostCommands(control::Commands* commands)
{
    if (m_commands)
        disconnect(m_commands, nullptr, this, nullptr);
    m_commands = commands;
    if (m_commands)
        connect(m_commands, &control::Commands::checkRecordingsChanged, this, [this] {
            if (m_workspace && m_worker)
                syncObservedRecordings();
        });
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
void Server::reportExportFinished(const QString& requestId, const workspace::ReportExportResult& result)
{
    auto it = m_reportTransfers.begin();
    while (it != m_reportTransfers.end() && it->requestId != requestId)
        ++it;
    if (it == m_reportTransfers.end())
        return;
    const auto directory = result.directory.toLocalFile();
    auto failure = result.error;
    if (failure.isEmpty() && directory.isEmpty())
        failure = tr("The report could not be exported.");
    QJsonArray files;
    const auto reportId = QUuid(result.reportId);
    if (failure.isEmpty()) {
        const QStringList names{QFileInfo(result.snapshot.toLocalFile()).fileName(),
                                QFileInfo(result.pdf.toLocalFile()).fileName(), "manifest.json"};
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

namespace
{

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
                       {"deviceName", inputSource->deviceName()},
                       {"dataChanel", int(inputSource->dataChanel())},
                       {"locationCorrection", inputSource->locationCorrection().toJson()},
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
                                               "autoGain",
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

QByteArray commandReply(const QUuid& id, const QString& operation, const QString& state, const QString& error = {},
                        const QJsonObject& result = {})
{
    return QJsonDocument(QJsonObject{{"message", "commandResult"},
                                     {"protocolVersion", PROTOCOL_VERSION},
                                     {"commandId", id.toString(QUuid::WithoutBraces)},
                                     {"operation", operation},
                                     {"state", state},
                                     {"error", error},
                                     {"result", withoutLocalPaths(result)}})
        .toJson(QJsonDocument::Compact);
}

void Server::rememberCommandResult(const QUuid& id, const QByteArray& request, const QByteArray& response)
{
    m_commandResults.insert(id, {request, response});
    m_commandOrder.append(id);
    if (m_commandOrder.size() > 256)
        m_commandResults.remove(m_commandOrder.takeFirst());
}

QByteArray Server::command(const QJsonObject& message)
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
    if (operation == "setGenerator" && !m_generatorEnable)
        return commandReply(id, operation, "rejected", tr("The server has not granted generator control."));

    QByteArray response;
    if (!m_commands) {
        response = commandReply(id, operation, "unavailable", tr("Host commands are unavailable."));
    } else if (!m_workspace || !m_worker || (!m_workspace->ready() && !m_workspace->initialize())) {
        response = commandReply(id, operation, "rejected", tr("Workspace unavailable."));
    } else {
        const auto result = m_commands->execute(operation, args, control::Origin::Remote);
        const auto state = result.state == CommandState::Pending     ? QStringLiteral("pending")
                           : result.state == CommandState::Completed ? QStringLiteral("completed")
                           : result.state == CommandState::Denied    ? QStringLiteral("denied")
                                                                     : QStringLiteral("rejected");
        response = commandReply(id, operation, state, result.error, result.result);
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
                                     {"result", withoutLocalPaths(result)}})
        .toJson(QJsonDocument::Compact);
}

QSet<QString> Server::syncObservedRecordings()
{
    QSet<QString> wanted;
    QSet<QString> knownMeasurements;
    for (const auto* measurement : m_workspace->measurements()) {
        const auto id = measurement->id();
        knownMeasurements.insert(id);
        if (measurement->stateValue() == MeasurementState::RecordingRequested) {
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

QJsonObject Server::recordingSnapshots(const QSet<QString>& knownMeasurements) const
{
    auto recordings = m_worker->recordingSnapshots();
    for (auto& recording : recordings.entries) {
        recording.directory.clear();
        recording.statusAgeMs = m_worker->recordingAgeMs(recording.measurementId);
        recording.hasStatusAgeMs = true;
        if (knownMeasurements.contains(recording.measurementId))
            recording.assessment = m_workspace->assessRecording(recording.measurementId, recording.points,
                                                               recording.fresh && recording.state == "recording");
    }
    return recordings.toJson();
}

QJsonObject Server::generatorSnapshot(const QJsonArray& outputDevices) const
{
    if (!m_generator)
        return {};
    QJsonArray channels;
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
                       {"channels", channels}};
}

// Every layout of the host with its definition, so a remote client can list and read them.
QJsonArray Server::reportLayoutsJson() const
{
    return m_workspace->reportLayoutDetails();
}

QJsonArray Server::workspaceJobsJson() const
{
    QJsonArray result;
    for (const auto& job : m_workspace->jobEntries())
        result.append(job.toJson());
    return result;
}

QJsonArray Server::workspaceProfilesJson() const
{
    QJsonArray result;
    for (const auto& profile : m_workspace->profileEntries())
        result.append(profile.toJson());
    return result;
}

QJsonArray Server::workspaceMeasurementsJson() const
{
    QJsonArray result;
    for (const auto* entry : m_workspace->measurements())
        result.append(entry->data().toJson());
    return result;
}

QByteArray Server::workspaceSnapshotReply()
{
    const auto knownMeasurements = syncObservedRecordings();
    const auto recordings = recordingSnapshots(knownMeasurements);
    const auto deviceList = m_commands ? m_commands->devices() : audio::DeviceInfo::List{};
    const auto inputDevices = deviceChannelsJson(deviceList, true);
    const auto outputDevices = deviceChannelsJson(deviceList, false);
    QJsonArray inputSources, analysisSources;
    collectSourceDescriptions(m_sourceList.get(), inputSources, analysisSources);
    const auto checks = m_commands ? m_commands->checkSnapshots() : QJsonObject();
    const QJsonObject snapshot{{"message", "workspaceSnapshot"},
                               {"protocolVersion", PROTOCOL_VERSION},
                               {"jobs", workspaceJobsJson()},
                               {"measurements", workspaceMeasurementsJson()},
                               {"profiles", workspaceProfilesJson()},
                               {"reportLayouts", reportLayoutsJson()},
                               {"metricCatalog", assessment::metricCatalog()},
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
                                                             "autoGain",
                                                             "store"}},
                               {"recordings", recordings},
                               {"workerStatus", m_worker->statusSnapshot().toJson()},
                               {"workerState", m_worker->connectionState()},
                               {"lastUpdateUtc", m_worker->lastUpdateUtc()},
                               {"controlEnabled", m_controlEnabled},
                               {"generator", generatorSnapshot(outputDevices)},
                               {"acousticChecks", checks}};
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
    if (message == "command")
        return command(document.object());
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
