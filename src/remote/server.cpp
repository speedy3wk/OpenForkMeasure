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
#include "sourcelist.h"
#include "generator.h"
#include "meta/metabase.h"
#include "remote/server.h"
#include "remote/item.h"
#include "remote/metatype.h"
#include "remote/identity.h"
#include "source/measurement.h"
#include "measurement/workspace.h"
#include "measurement/worker/workerclient.h"
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QDateTime>
#include <cmath>
#include <QSet>

namespace remote {
namespace {

QJsonValue withoutLocalPaths(const QJsonValue &value)
{
    if (value.isArray()) {
        QJsonArray cleaned;
        for (const auto &entry : value.toArray())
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

QJsonObject liveLevels(const Measurement &measurement)
{
    QJsonObject curves;
    for (const auto curve : Weighting::allCurves) {
        QJsonObject windows;
        for (const auto &time : math::Leq::availableTimes().toStringList()) {
            const auto value = measurement.liveLeq(curve, time);
            windows.insert(time, QJsonObject{
                {"db", encodeLevel(value.db)}, {"seconds", value.seconds}, {"complete", value.complete},
                {"windowStartUtcMs", value.windowStartUtcMs}, {"windowEndUtcMs", value.windowEndUtcMs},
                {"sampleUtcMs", value.sampleUtcMs}, {"minimumEndDb", encodeLevel(value.minimumEndDb)},
                {"projectedEndDb", encodeLevel(value.projectedEndDb)}, {"windowDb", encodeLevel(value.windowDb)},
                {"windowSeconds", value.windowSeconds}, {"windowCovered", value.windowCovered}
            });
        }
        curves.insert(Weighting::curveName(curve), windows);
    }
    return curves;
}

}

Server::Server(std::shared_ptr<Generator> generator, QObject *parent) : QObject(parent),
    m_uuid(QUuid::createUuid()), m_network(), m_sourceList(nullptr),
    m_generator(generator), m_generatorEnable(false)
{
    m_timer.setInterval(TIMER_INTERVAL);
    connect(&m_timer, &QTimer::timeout, this, &Server::sendHello);

    m_network.setTcpCallback([this] (const QHostAddress && address, const QByteArray && data) -> QByteArray {
        return tcpCallback(std::move(address), std::move(data));
    });

    for (int i = 0 ; m_generator && i < m_generator->metaObject()->propertyCount(); ++i) {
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

void Server::setSourceList(const std::shared_ptr<SourceList> &list)
{
    m_sourceList = list;
    if (!m_sourceList) {
        return;
    }
    connectSourceList(list.get());
}

void Server::setMeasurementServices(soundlevel::Workspace *workspace, soundlevel::WorkerClient *worker)
{
    m_workspace = workspace;
    m_worker = worker;
}

void Server::connectSourceList(SourceList *list, const Shared::Source &group)
{
    QJsonObject groupJson;
    if (group) {
        groupJson["group"] = group.uuid().toString();
    }

    auto onAdded = [this, group, groupJson](const Shared::Source & source) {

        if (!source || std::dynamic_pointer_cast<remote::Item>(source)) {
            return ;
        }

        sourceNotify(source, "added", groupJson);

        for (int i = 0 ; i < source->metaObject()->propertyCount(); ++i) {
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

    for (const auto &source : *list) {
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
    const auto appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (appData.isEmpty()) {
        m_error = tr("The private application data directory is unavailable.");
        emit lastErrorChanged();
        return false;
    }
    const auto directory = QDir(appData).filePath("remote");
    if (!Identity::loadOrCreate(directory, certificate, privateKey, error)) {
        m_error = error;
        emit lastErrorChanged();
        return false;
    }
    m_pairingCode = Identity::createPairingCode(certificate);
    PairingCode pairing;
    if (!Identity::parsePairingCode(m_pairingCode, pairing) ||
        !m_network.configureServer(certificate, privateKey, pairing.secret) ||
        !m_network.startTCPServer()) {
        m_error = m_network.lastError().isEmpty() ? tr("Could not create secure pairing credentials.") : m_network.lastError();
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

void Server::stop()
{
    if (!m_active)
        return;
    m_timer.stop();
    m_network.stopTCPServer();
    if (m_worker) {
        for (const auto &session : std::as_const(m_observedSessions))
            m_worker->releaseRecording(session, QStringLiteral("remote-server"));
    }
    m_observedSessions.clear();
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
    if (!sender) return;

    auto metaObject = sender->metaObject();
    if (!metaObject) return;

    QString signalName = metaObject->method(QObject::senderSignalIndex()).name();

    auto source = dynamic_cast<Abstract::Source *>(QObject::sender());
    if (source && m_sourceList) {
        auto shared = m_sourceList->getByUUid(source->uuid());
        sourceNotify(shared, "changed");
    }
}

void Server::sendGeneratorNotify()
{
}

void Server::setLastConnected(const QString &lastConnected)
{
    if (m_lastConnected != lastConnected) {
        m_lastConnected = lastConnected;
        emit lastConnectedChanged();
    }
}

void Server::clearExpiredReports(bool all)
{
    const auto now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_reportTransfers.begin(); it != m_reportTransfers.end();) {
        if (all || it->expiresAt <= now) {
            QDir(it->directory).removeRecursively();
            it = m_reportTransfers.erase(it);
        } else {
            ++it;
        }
    }
}

QByteArray Server::reportRequest(const QJsonObject &message)
{
    constexpr qint64 maxFileSize = 16 * 1024 * 1024;
    constexpr qint64 chunkSize = 64 * 1024;
    const auto kind = message.value("message").toString();
    auto encode = [](const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); };
    auto error = [&](const QString &text) { return encode({{"message", "error"}, {"string", text}}); };
    clearExpiredReports();
    if (kind == "reportBegin") {
        if (!m_workspace || (!m_workspace->ready() && !m_workspace->initialize()))
            return error(tr("Workspace unavailable."));
        if (m_reportTransfers.size() >= 4)
            return error(tr("Too many active report transfers."));
        const auto sessionId = message.value("sessionId").toString();
        const auto language = message.value("language").toString();
        if (QUuid(sessionId).isNull() || !message.value("recorded").isBool() ||
            (language != "en" && language != "de"))
            return error(tr("Invalid report request."));
        const auto root = m_reportDirectory.isEmpty()
            ? QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("remote-reports")
            : m_reportDirectory;
        if (!QDir().mkpath(root))
            return error(tr("Cannot create report storage."));
        const auto target = QUrl::fromLocalFile(QFileInfo(root).absoluteFilePath());
        const auto exported = message.value("recorded").toBool()
            ? m_workspace->exportRecordedReport(sessionId, target, language)
            : m_workspace->exportPreparationReport(sessionId, target, language);
        if (exported.isEmpty())
            return error(m_workspace->lastError());
        const auto reportId = QUuid(exported.value("reportId").toString());
        const auto directory = exported.value("directory").toUrl().toLocalFile();
        QJsonArray files;
        for (const auto *name : {"snapshot.json", "report.pdf", "manifest.json"}) {
            QFile file(QDir(directory).filePath(QLatin1String(name)));
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!file.open(QIODevice::ReadOnly) || file.size() < 0 || file.size() > maxFileSize ||
                !hash.addData(&file)) {
                QDir(directory).removeRecursively();
                return error(tr("The original report could not be read within transfer limits."));
            }
            files.append(QJsonObject{{"name", QLatin1String(name)}, {"size", double(file.size())},
                                     {"sha256", QString::fromLatin1(hash.result().toHex())}});
        }
        if (reportId.isNull()) {
            QDir(directory).removeRecursively();
            return error(tr("The report identifier is invalid."));
        }
        const auto transferId = QUuid::createUuid();
        m_reportTransfers.insert(transferId, {directory, files, QDateTime::currentMSecsSinceEpoch() + 10 * 60 * 1000});
        return encode({{"message", "reportBegin"}, {"protocolVersion", PROTOCOL_VERSION},
                       {"transferId", transferId.toString(QUuid::WithoutBraces)},
                       {"reportId", reportId.toString(QUuid::WithoutBraces)}, {"files", files}});
    }
    const auto transferId = QUuid(message.value("transferId").toString());
    auto it = m_reportTransfers.find(transferId);
    if (it == m_reportTransfers.end())
        return error(tr("The report transfer has expired."));
    if (kind == "reportEnd") {
        QDir(it->directory).removeRecursively();
        m_reportTransfers.erase(it);
        return encode({{"message", "reportEnd"}, {"protocolVersion", PROTOCOL_VERSION}});
    }
    const auto name = message.value("name").toString();
    const auto offsetValue = message.value("offset");
    const auto rawOffset = offsetValue.toDouble(-1);
    if (!offsetValue.isDouble() || rawOffset < 0 || rawOffset > maxFileSize)
        return error(tr("Invalid report chunk."));
    const auto offset = static_cast<qint64>(rawOffset);
    QJsonObject fileInfo;
    for (const auto &entry : it->files) {
        if (entry.toObject().value("name").toString() == name)
            fileInfo = entry.toObject();
    }
    if (kind != "reportChunk" || fileInfo.isEmpty() ||
        rawOffset != double(offset) || offset >= qint64(fileInfo.value("size").toDouble()))
        return error(tr("Invalid report chunk."));
    QFile file(QDir(it->directory).filePath(name));
    if (!file.open(QIODevice::ReadOnly) || !file.seek(offset))
        return error(tr("The original report is unavailable."));
    const auto bytes = file.read(chunkSize);
    if (bytes.isEmpty())
        return error(tr("The original report is incomplete."));
    it->expiresAt = QDateTime::currentMSecsSinceEpoch() + 10 * 60 * 1000;
    return encode({{"message", "reportChunk"}, {"protocolVersion", PROTOCOL_VERSION},
                   {"transferId", transferId.toString(QUuid::WithoutBraces)}, {"name", name},
                   {"offset", double(offset)}, {"data", QString::fromLatin1(bytes.toBase64())}});
}

QByteArray Server::workspaceCommand(const QJsonObject &message)
{
    const auto id = QUuid(message.value("commandId").toString());
    const auto operation = message.value("operation").toString();
    const auto args = message.value("arguments").toObject();
    const auto encoded = QJsonDocument(message).toJson(QJsonDocument::Compact);
    auto reply = [&](const QString &state, const QString &error = {}, const QVariantMap &result = {}) {
        return QJsonDocument(QJsonObject{{"message", "workspaceCommandResult"},
            {"protocolVersion", PROTOCOL_VERSION}, {"commandId", id.toString(QUuid::WithoutBraces)},
            {"operation", operation}, {"state", state}, {"error", error},
            {"result", withoutLocalPaths(QJsonObject::fromVariantMap(result))}})
            .toJson(QJsonDocument::Compact);
    };
    if (!m_controlEnabled)
        return reply("denied", tr("The server has not granted remote control."));
    if (id.isNull() || operation.size() > 64 || !message.value("arguments").isObject() ||
        encoded.size() > 65536)
        return reply("rejected", tr("Invalid command."));
    if (m_commandResults.contains(id)) {
        const auto previous = m_commandResults.value(id);
        return previous.first == encoded ? previous.second :
            reply("rejected", tr("Command identifier was already used for a different request."));
    }

    QByteArray response;
    if (!m_workspace || !m_worker || (!m_workspace->ready() && !m_workspace->initialize())) {
        response = reply("rejected", tr("Workspace unavailable."));
    } else {
        const auto str = [&](const char *key) { return args.value(QLatin1String(key)).toString(); };
        bool ok = false;
        bool pending = false;
        QVariantMap result;
        QString error;
        if (operation == "setGenerator") {
            const auto field = str("field");
            const auto value = args.value("value");
            if (!m_generatorEnable || !m_generator) {
                error = tr("The server has not granted generator control.");
            } else if (args.value("confirmed") != QJsonValue(true)) {
                error = tr("Generator changes require explicit confirmation.");
            } else if (m_worker->status().value("activeSessions").toInt() != 0) {
                error = tr("Generator changes are unavailable during an active worker session.");
            } else if (field == "enabled" && value.isBool()) {
                m_generator->setEnabled(value.toBool());
                ok = pending = true;
            } else if (field == "gain" && value.isDouble() &&
                       value.toDouble() >= -90 && value.toDouble() <= 0) {
                m_generator->setGain(float(value.toDouble()));
                ok = pending = true;
            } else if (field == "frequency" && value.isDouble() &&
                       value.toDouble() == double(value.toInt()) &&
                       value.toInt() >= 1 && value.toInt() <= 96000) {
                m_generator->setFrequency(value.toInt());
                ok = pending = true;
            } else {
                error = tr("Invalid or unsupported generator setting.");
            }
        } else if (operation == "createJob") {
            ok = m_workspace->createJob(str("name"), str("profileId"),
                args.value("assessmentRules").toArray().toVariantList(), str("rationale"));
        } else if (operation == "addPoint") {
            const auto sourceId = QUuid(str("sourceId"));
            const auto source = std::dynamic_pointer_cast<Measurement>(m_sourceList->getByUUid(sourceId));
            if (!source) {
                error = tr("Select an existing server Measurement source.");
            } else {
                auto chain = args.value("chain").toObject().toVariantMap();
                chain.remove("sourceSnapshot");
                chain.insert("sourceSnapshot", source->toJSON().toVariantMap());
                ok = m_workspace->addPoint(str("jobId"), str("name"),
                                            sourceId.toString(QUuid::WithoutBraces), chain);
            }
        } else if (operation == "prepareSession") {
            ok = m_workspace->prepareSession(str("jobId"), str("name"), str("operatorName"));
        } else if (operation == "externalPreCheck" || operation == "externalPostCheck") {
            if (operation == "externalPreCheck")
                ok = m_workspace->recordExternalPreCheck(str("pointId"), args.value("observation").toObject().toVariantMap());
            else
                ok = m_workspace->recordExternalPostCheck(str("pointId"), args.value("observation").toObject().toVariantMap());
        } else if (operation == "captureCheck") {
            if (args.value("confirmed") != QJsonValue(true) || m_worker->connectionState() != "ready")
                error = tr("An explicit confirmation and a ready worker are required.");
            else if (m_acousticChecks.size() >= 8)
                error = tr("Too many pending acoustic checks.");
            else if (m_worker->status().value("activeSessions").toInt() != 0)
                error = tr("Wait for active worker sessions to finish before starting a check.");
            else {
                const auto pointId = str("pointId");
                const auto phase = str("phase");
                const auto duration = args.value("durationSeconds");
                bool alreadyRequested = false;
                for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it)
                    alreadyRequested |= it.value().value("pointId").toString() == pointId &&
                                        it.value().value("phase").toString() == phase;
                if (alreadyRequested)
                    error = tr("A check for this point and phase is already pending.");
                else if (!args.value("referenceDb").isDouble() || !args.value("frequencyHz").isDouble() ||
                    !duration.isDouble() || duration.toDouble() != double(duration.toInt()))
                    error = tr("Invalid acoustic check parameters.");
                else {
                    const auto request = m_workspace->prepareAcousticCheck(pointId, phase,
                        args.value("referenceDb").toDouble(), args.value("frequencyHz").toDouble(), duration.toInt());
                    if (!request.isEmpty()) {
                        const auto checkId = request.value("sessionId").toString();
                        ok = m_worker->startRecording(request);
                        if (ok) {
                            m_acousticChecks.insert(checkId, {{"pointId", pointId}, {"phase", phase}});
                            m_worker->observeRecording(checkId, QStringLiteral("remote-server"));
                            m_observedSessions.insert(checkId);
                            result = {{"checkSessionId", checkId}};
                            pending = true;
                        } else {
                            error = m_worker->lastError();
                        }
                    }
                }
            }
        } else if (operation == "inspectCapturedCheck" || operation == "recordCapturedCheck") {
            const auto checkId = str("checkSessionId");
            const auto check = m_acousticChecks.value(checkId);
            const auto recording = m_worker->recordingFor(checkId);
            if (check.isEmpty() || check.value("pointId").toString() != str("pointId") ||
                !recording.value("fresh").toBool() || recording.value("sessionId").toString() != checkId ||
                recording.value("state").toString() != "stopped" || recording.value("directory").toString().isEmpty()) {
                error = tr("A fresh, completed check for the targeted point is required.");
            } else {
                const auto pointId = str("pointId");
                const auto directory = recording.value("directory").toString();
                const auto post = check.value("phase").toString() == "post";
                if (operation == "inspectCapturedCheck") {
                    result = post ? m_workspace->inspectCapturedPostCheck(pointId, directory)
                                  : m_workspace->inspectCapturedPreCheck(pointId, directory);
                    ok = !result.isEmpty();
                } else {
                    const auto documentation = args.value("documentation").toObject().toVariantMap();
                    ok = post ? m_workspace->recordCapturedPostCheck(pointId, directory, str("expectedDigest"), documentation)
                              : m_workspace->recordCapturedPreCheck(pointId, directory, str("expectedDigest"), documentation);
                    if (ok) {
                        m_acousticChecks.remove(checkId);
                        m_worker->releaseRecording(checkId, QStringLiteral("remote-server"));
                        m_observedSessions.remove(checkId);
                    }
                }
            }
        } else if (operation == "applyCapturedGain") {
            result = m_workspace->applyCapturedGain(str("pointId"), str("checkId"),
                                                      args.value("confirmed") == QJsonValue(true));
            ok = !result.isEmpty();
        } else if (operation == "prepareRecording") {
            result = m_workspace->prepareRecording(str("sessionId"), args.value("pressureScales").toObject().toVariantMap(),
                                                    args.value("confirmedUnvalidated") == QJsonValue(true),
                                                    args.value("shortLeqWindowMinutes").toInt(1));
            ok = !result.isEmpty();
        } else if (operation == "startRecording") {
            QVariantMap request;
            const auto sessionId = str("sessionId");
            if (args.value("confirmed") != QJsonValue(true))
                error = tr("Starting a recording requires explicit confirmation.");
            else if (m_worker->connectionState() != "ready")
                error = tr("The measurement worker is not ready.");
            else if (m_workspace->validateRecordingRequest(sessionId, request)) {
                ok = m_worker->startRecording(request);
                pending = ok;
                if (!ok)
                    error = m_worker->lastError();
            }
        } else if (operation == "stopRecording") {
            const auto sessionId = str("sessionId");
            const auto recording = m_worker->recordingFor(sessionId);
            if (args.value("confirmed") != QJsonValue(true))
                error = tr("Stopping a recording requires explicit confirmation.");
            else if (QUuid(sessionId).isNull() || !recording.value("fresh").toBool() ||
                     recording.value("sessionId").toString() != sessionId ||
                     recording.value("state").toString() != "recording")
                error = tr("A fresh recording status for the targeted session is required.");
            else {
                ok = m_worker->stopRecording(sessionId);
                pending = ok;
                if (!ok)
                    error = m_worker->lastError();
            }
        } else if (operation == "importRecordedSession") {
            const auto sessionId = str("sessionId");
            const auto recording = m_worker->recordingFor(sessionId);
            if (!recording.value("fresh").toBool() ||
                recording.value("sessionId").toString() != sessionId ||
                recording.value("state").toString() != "stopped" ||
                recording.value("directory").toString().isEmpty())
                error = tr("A fresh, stopped server recording is required.");
            else
                ok = m_workspace->importRecordedSession(sessionId, recording.value("directory").toString());
        } else {
            error = tr("This operation is not permitted remotely.");
        }
        if (!ok && error.isEmpty())
            error = m_workspace->lastError();
        response = reply(ok ? (pending ? "pending" : "completed") : "rejected", error, result);
    }
    m_commandResults.insert(id, {encoded, response});
    m_commandOrder.append(id);
    if (m_commandOrder.size() > 256)
        m_commandResults.remove(m_commandOrder.takeFirst());
    return response;
}

QByteArray Server::tcpCallback([[maybe_unused]] const QHostAddress &&address, const QByteArray &&data)
{
    auto document = QJsonDocument::fromJson(data);
    if (document.isNull() || !document.isObject() ||
        document.object().value("protocolVersion").toInt() != PROTOCOL_VERSION) {
        return {};
    }

    if (!m_sourceList) {
        return {};
    }
    auto guard = m_sourceList->lock();
    auto message = document["message"].toString();
    if (message == "reportBegin" || message == "reportChunk" || message == "reportEnd")
        return reportRequest(document.object());
    if (message == "workspaceSnapshot") {
        if (!m_workspace || !m_worker || (!m_workspace->ready() && !m_workspace->initialize()))
            return QJsonDocument(QJsonObject{{"message", "error"}, {"string", tr("Workspace unavailable.")}})
                .toJson(QJsonDocument::Compact);
        QSet<QString> wanted;
        for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it) {
            wanted.insert(it.key());
            if (!m_observedSessions.contains(it.key()))
                m_worker->observeRecording(it.key(), QStringLiteral("remote-server"));
        }
        for (const auto &value : m_workspace->sessions()) {
            const auto session = value.toMap();
            if (session.value("state").toString() == "recording-requested") {
                const auto id = session.value("id").toString();
                if (!id.isEmpty()) {
                    wanted.insert(id);
                    if (!m_observedSessions.contains(id))
                        m_worker->observeRecording(id, QStringLiteral("remote-server"));
                }
            }
        }
        for (const auto &id : std::as_const(m_observedSessions)) {
            if (!wanted.contains(id))
                m_worker->releaseRecording(id, QStringLiteral("remote-server"));
        }
        m_observedSessions = wanted;
        auto recordings = m_worker->recordings();
        for (auto it = recordings.begin(); it != recordings.end(); ++it) {
            auto recording = it.value().toMap();
            recording.remove("directory");
            it.value() = recording;
        }
        const QJsonObject snapshot{
            {"message", "workspaceSnapshot"}, {"protocolVersion", PROTOCOL_VERSION},
            {"jobs", QJsonArray::fromVariantList(m_workspace->jobs())},
            {"sessions", QJsonArray::fromVariantList(m_workspace->sessions())},
            {"profiles", QJsonArray::fromVariantList(m_workspace->profiles())},
            {"recordings", QJsonObject::fromVariantMap(recordings)},
            {"workerState", m_worker->connectionState()}, {"lastUpdateUtc", m_worker->lastUpdateUtc()},
            {"controlEnabled", m_controlEnabled},
            {"generator", m_generator ? QJsonObject{
                 {"controlEnabled", m_controlEnabled && m_generatorEnable},
                 {"enabled", m_generator->getEnabled()},
                 {"gain", m_generator->gain()}, {"frequency", m_generator->frequency()}}
                 : QJsonObject{}},
            {"acousticChecks", QJsonObject::fromVariantMap([&]() {
                QVariantMap checks;
                for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it)
                    checks.insert(it.key(), it.value());
                return checks;
            }())}
        };
        return QJsonDocument(withoutLocalPaths(snapshot).toObject()).toJson(QJsonDocument::Compact);
    }
    if (message == "hello") {
        auto object = prepareMessage("hello");
        object["port"] = m_network.port();
        object["controlEnabled"] = m_controlEnabled;
        QJsonArray sources;
        for (const auto &source : *m_sourceList) {
            if (source && !std::dynamic_pointer_cast<remote::Item>(source))
                sources.append(QJsonObject{{"uuid", source->uuid().toString()},
                                           {"objectName", source->objectName()}});
        }
        object["sources"] = sources;
        object["generator"] = QString();
        return QJsonDocument(object).toJson(QJsonDocument::Compact);
    }
    if (message == "workspaceCommand")
        return workspaceCommand(document.object());
    if (message == "update" || message == "command") {
        return QJsonDocument(QJsonObject{{"message", "error"},
                                         {"string", tr("Remote control is unavailable until guarded control is enabled.")}})
            .toJson(QJsonDocument::Compact);
    }
    auto sourceId = QUuid::fromString(document["uuid"].toString());
    auto source = m_sourceList->getByUUid(sourceId);
    QObject *targetQObject = nullptr;
    if (source) {
        targetQObject = source.get();
    } else if (m_generator && document["objectName"].toString() == "GeneratorRemote" && sourceId == m_generator->uuid()
               && generatorEnable()) {
        targetQObject = m_generator.get();
    }
    setLastConnected(document["name"].toString());

    if (!targetQObject) {
        QJsonObject object;
        object["api"]     = "OpenForkMeasure";
        object["version"] = APP_GIT_VERSION;
        object["protocolVersion"] = PROTOCOL_VERSION;
        object["message"] = "error";
        object["string"]  = "source not found";
        QJsonDocument document(std::move(object));
        return document.toJson(QJsonDocument::JsonFormat::Compact);
    }

    if (targetQObject && message == "requestChanged") {
        QJsonObject object;
        object["api"]     = "OpenForkMeasure";
        object["version"] = APP_GIT_VERSION;
        object["protocolVersion"] = PROTOCOL_VERSION;
        object["message"] = "sourceSettings";
        object["uuid"]    = sourceId.toString();

        for (int i = 0 ; i < targetQObject->metaObject()->propertyCount(); ++i) {
            auto property = targetQObject->metaObject()->property(i);

            switch (metaTypeId(property)) {

            case QMetaType::Bool:
                object[property.name()]  = property.read(targetQObject).toBool();
                break;

            case QMetaType::UInt:
            case QMetaType::Int:
            case QMetaType::Long:
                object[property.name()]  = property.read(targetQObject).toInt();
                break;

            case QMetaType::Float:
                object[property.name()]  = property.read(targetQObject).toFloat();
                break;

            case QMetaType::Double:
                object[property.name()]  = property.read(targetQObject).toDouble();
                break;

            case QMetaType::QString:
                object[property.name()]  = property.read(targetQObject).toString();
                break;

            case QMetaType::QColor: {
                QJsonObject color;
                if (source) {
                    color["red"]     = source->color().red();
                    color["green"]   = source->color().green();
                    color["blue"]    = source->color().blue();
                    color["alpha"]   = source->color().alpha();
                }
                object[property.name()]  = color;
                break;
            }
            case QMetaType::User: {
                object[property.name()] = property.read(targetQObject).toInt();
            }
            default:
                ;
            }
        }

        if (auto group = std::dynamic_pointer_cast<Source::Group>(source)) {
            QJsonArray subSources {};
            for (const auto &subSource : *group->sourceList()) {
                if (source && !std::dynamic_pointer_cast<remote::Item>(subSource)) {
                    QJsonObject subSourceObject;
                    subSourceObject["uuid"] = subSource->uuid().toString();
                    subSourceObject["objectName"] = subSource->objectName();
                    subSources.push_back(subSourceObject);
                }
            }

            object["sources"] = subSources;
        }

        QJsonDocument document(std::move(object));
        return document.toJson(QJsonDocument::JsonFormat::Compact);
    }

    if (source && message == "requestData") {
        QJsonObject object;
        object["api"]     = "OpenForkMeasure";
        object["version"] = APP_GIT_VERSION;
        object["protocolVersion"] = PROTOCOL_VERSION;
        object["message"] = "sourceData";
        object["uuid"]    = source->uuid().toString();
        object["levels"] = source->levels();
        if (const auto measurement = std::dynamic_pointer_cast<Measurement>(source)) {
            object["liveMeasurement"] = QJsonObject::fromVariantMap(measurement->liveMeasurement());
            object["liveLeq"] = liveLevels(*measurement);
            object["estimatedDelta"] = double(measurement->estimatedDelta());
            object["sampleRate"] = double(measurement->sampleRate());
        }

        QJsonArray ftdata;
        QJsonArray ftcell = {0, 0, 0, 0, 0, 0, 0};
        source->lock();
        for (unsigned int i = 0; i < source->frequencyDomainSize(); ++i) {
            ftcell[0] = static_cast<double>(source->frequency(i)  );
            ftcell[1] = static_cast<double>(source->module(i)     );
            ftcell[2] = static_cast<double>(source->magnitudeRaw(i));
            ftcell[3] = static_cast<double>(source->phase(i).arg());
            ftcell[4] = static_cast<double>(source->coherence(i)  );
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

        QJsonDocument document(std::move(object));
        return document.toJson(QJsonDocument::JsonFormat::Compact);
    }

    return {};
}

QJsonObject Server::prepareMessage(const QString &message) const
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

void Server::sourceNotify(const Shared::Source &source, const QString &message, const QJsonValue &data)
{
    Q_UNUSED(source)
    Q_UNUSED(message)
    Q_UNUSED(data)
}

void Server::sendMulticast(const QByteArray &data)
{
    QMetaObject::invokeMethod(
        &m_network,
        "sendUDP",
        Qt::QueuedConnection,
        Q_ARG(QByteArray, std::move(data)),
        Q_ARG(QString, m_network.MULTICAST_IP));
}

void Server::sendHello()
{
    auto object = prepareMessage("hello");
    object["port"] = m_network.port();
    object["multicast"] = m_network.MULTICAST_IP;
    QJsonDocument document(std::move(object));
    QByteArray data = document.toJson(QJsonDocument::JsonFormat::Compact);
    QMetaObject::invokeMethod(
        &m_network,
        "sendUDP",
        Qt::QueuedConnection,
        Q_ARG(QByteArray, std::move(data))
    );
}

} // namespace remote
