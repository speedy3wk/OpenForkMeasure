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
#include "worker/workerclient.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QDateTime>
#include <algorithm>
#include <cmath>
#include <QSet>

namespace remote {
audio::DeviceInfo::List Server::devices() const
{
    return m_deviceListProvider ? m_deviceListProvider() : audio::Client::getInstance()->getDeviceList();
}

namespace {

bool safeSourceLink(const Shared::Source &target, const Shared::Source &candidate)
{
    if (!candidate)
        return true;
    constexpr int maxGraphSteps = 8192;
    QVector<QPair<Shared::Source, bool>> pending{{candidate, false}};
    QSet<const Abstract::Source *> visiting, visited;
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
            for (const auto &input : composite->sources()) {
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
                for (const auto &input : composite->sources()) {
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

QJsonObject liveLevels(const InputSource &inputSource)
{
    QJsonObject curves;
    for (const auto curve : Weighting::allCurves) {
        QJsonObject windows;
        for (const auto &time : math::Leq::availableTimes().toStringList()) {
            const auto value = inputSource.liveLeq(curve, time);
            windows.insert(time, QJsonObject{
                {"db", encodeLevel(value.db)}, {"seconds", value.seconds}, {"complete", value.complete},
                {"windowStartUtcMs", value.windowStartUtcMs}, {"windowEndUtcMs", value.windowEndUtcMs},
                {"sampleUtcMs", value.sampleUtcMs}, {"minimumEndDb", encodeLevel(value.minimumEndDb)},
                {"projectedEndDb", encodeLevel(value.projectedEndDb)}, {"windowDb", encodeLevel(value.windowDb)},
                {"windowSeconds", value.windowSeconds}, {"windowCovered", value.windowCovered},
                {"windowValid", value.windowValid}, {"windowComplete", value.windowComplete}
            });
        }
        curves.insert(Weighting::curveName(curve), windows);
    }
    return curves;
}

// The source timeline is the same interval the recording archive stores, so a
// remote view can draw the level history without a second format.
QJsonArray liveTimeline(const InputSource &inputSource)
{
    QJsonArray intervals;
    const auto timeline = inputSource.timelineSnapshot();
    if (timeline->intervals.empty())
        return intervals;
    const bool curves = timeline->curves.size() == timeline->intervals.size();
    for (std::size_t i = 0; i < timeline->intervals.size(); ++i) {
        const auto &interval = timeline->intervals[i];
        intervals.append(curves ?
            soundlevel::timelineIntervalToJson(interval, timeline->sampleRate, timeline->curves[i]) :
            soundlevel::timelineIntervalToJson(interval, timeline->sampleRate));
    }
    return intervals;
}

QJsonObject liveLeqWindows(const InputSource &inputSource)
{
    QJsonObject curves;
    for (const auto curve : Weighting::allCurves) {
        QJsonObject windows;
        for (const auto minutes : math::Leq::supportedWindowMinutes) {
            const auto value = inputSource.liveLeqWindow(curve, minutes);
            windows.insert(QString::number(minutes), QJsonObject{
                {"windowStartUtcMs", value.windowStartUtcMs}, {"windowEndUtcMs", value.windowEndUtcMs},
                {"sampleUtcMs", value.sampleUtcMs}, {"minimumEndDb", encodeLevel(value.minimumEndDb)},
                {"projectedEndDb", encodeLevel(value.projectedEndDb)}, {"windowDb", encodeLevel(value.windowDb)},
                {"windowSeconds", value.windowSeconds}, {"windowCovered", value.windowCovered},
                {"windowValid", value.windowValid}, {"windowComplete", value.windowComplete}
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

void Server::setWorkspaceServices(soundlevel::Workspace *workspace, soundlevel::WorkerClient *worker)
{
    m_workspace = workspace;
    m_worker = worker;
    m_defaultJobEnsured = false;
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
        m_error = !error.isEmpty() ? error : m_network.lastError().isEmpty() ?
                  tr("Could not create secure pairing credentials.") : m_network.lastError();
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
        for (const auto &measurement : std::as_const(m_observedMeasurements))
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
        if (message.contains("includeEventAudio") || message.contains("eventClips"))
            return error(tr("Event-audio export is available only on the measurement host."));
        if (m_reportTransfers.size() >= 4)
            return error(tr("Too many active report transfers."));
        const auto measurementId = message.value("measurementId").toString();
        const auto language = message.value("language").toString();
        if (QUuid(measurementId).isNull() || !message.value("recorded").isBool() ||
            (language != "en" && language != "de"))
            return error(tr("Invalid report request."));
        const auto root = m_reportDirectory.isEmpty()
            ? QDir(workingfolder::dataDirectory()).filePath("remote-reports")
            : m_reportDirectory;
        if (!QDir().mkpath(root))
            return error(tr("Cannot create report storage."));
        const auto target = QUrl::fromLocalFile(QFileInfo(root).absoluteFilePath());
        const auto exported = message.value("recorded").toBool()
            ? m_workspace->exportRecordedReport(measurementId, target, language)
            : m_workspace->exportMeasurementReport(measurementId, target, language);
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

void Server::releaseStoppedChecks(const QString &measurementPointId, const QString &phase, const QString &keepId)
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
    if (operation == "deleteJob" || operation == "deleteMeasurement")
        return reply("denied", tr("Measurements and jobs must be deleted locally on the measurement host."));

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
            } else if (m_worker->connectionState() != "ready" ||
                       !m_worker->status().contains("activeMeasurements") ||
                       !QDateTime::fromString(m_worker->lastUpdateUtc(), Qt::ISODateWithMs).isValid() ||
                       QDateTime::fromString(m_worker->lastUpdateUtc(), Qt::ISODateWithMs)
                           .msecsTo(QDateTime::currentDateTimeUtc()) > 5000) {
                error = tr("A current worker status is required for generator changes.");
            } else if (m_worker->status().value("activeMeasurements").toInt() != 0) {
                error = tr("Generator changes are unavailable during an active recording.");
            } else if (field == "deviceId" && value.isString()) {
                const auto id = value.toString();
                bool found = false;
                for (const auto &device : devices())
                    found |= device.id() == id && !device.outputChannels().isEmpty();
                if (!found)
                    error = tr("Select an available host output device.");
                else {
                    m_generator->setDeviceId(id);
                    ok = pending = true;
                }
            } else if (field == "channels" && value.isArray()) {
                QStringList names;
                for (const auto &device : devices())
                    if (device.id() == m_generator->deviceId() && !device.outputChannels().isEmpty())
                        names = device.outputChannels();
                QSet<int> channels;
                bool valid = !names.isEmpty() && value.toArray().size() <= names.size();
                for (const auto &channel : value.toArray()) {
                    const int index = channel.toInt(-1);
                    if (!channel.isDouble() || channel.toDouble() != index || index < 0 ||
                        index >= names.size() || channels.contains(index))
                        valid = false;
                    channels.insert(index);
                }
                if (!valid)
                    error = tr("Select valid, distinct channels on the current host output device.");
                else {
                    m_generator->setChannels(channels);
                    ok = pending = true;
                }
            } else if (field == "enabled" && value.isBool()) {
                m_generator->setEnabled(value.toBool());
                ok = pending = true;
            } else if (field == "gain" && value.isDouble() &&
                       value.toDouble() >= -140 && value.toDouble() <= 0) {
                m_generator->setGain(float(value.toDouble()));
                ok = pending = true;
            } else if (field == "frequency" && value.isDouble() &&
                       value.toDouble() == double(value.toInt()) &&
                       value.toInt() >= 0 && value.toInt() <= 192000) {
                m_generator->setFrequency(value.toInt());
                ok = pending = true;
            } else if (field == "type" && value.isDouble() && value.toDouble() == double(value.toInt()) &&
                       value.toInt() >= 0 && value.toInt() < m_generator->getAvailableTypes().toStringList().size()) {
                m_generator->setType(value.toInt());
                ok = pending = true;
            } else if (field == "duration" && value.isDouble() &&
                       value.toDouble() >= 0.5 && value.toDouble() <= 60) {
                m_generator->setDuration(float(value.toDouble()));
                ok = pending = true;
            } else if (field == "evenPolarity" && value.isBool()) {
                m_generator->setEvenPolarity(value.toBool());
                ok = pending = true;
            } else if (field == "sweep" && value.isObject()) {
                const auto sweep = value.toObject();
                const auto start = sweep.value("start");
                const auto end = sweep.value("end");
                if (start.isDouble() && end.isDouble() && start.toDouble() == double(start.toInt()) &&
                    end.toDouble() == double(end.toInt()) && start.toInt() >= 20 &&
                    end.toInt() <= 20000 && start.toInt() < end.toInt()) {
                    m_generator->setStartFrequency(start.toInt());
                    m_generator->setEndFrequency(end.toInt());
                    ok = pending = true;
                } else {
                    error = tr("Invalid sweep frequency range.");
                }
            } else {
                error = tr("Invalid or unsupported generator setting.");
            }
        } else if (operation == "setSource") {
            const auto sourceId = QUuid(str("sourceId"));
            auto target = m_sourceList->getByUUid(sourceId);
            if (args.contains("bandIndex")) {
                const auto parent = std::dynamic_pointer_cast<Source::Equalizer>(target);
                const auto band = args.value("bandIndex");
                const auto bandIndex = band.toInt(-1);
                const QSet<QString> fields{"name", "color", "active", "type", "order", "cornerFrequency", "gain", "q", "autoName"};
                if (!parent || !band.isDouble() || band.toDouble() != double(bandIndex) ||
                    bandIndex < 0 || bandIndex >= int(parent->size()) || !fields.contains(str("field")))
                    target.reset();
                else
                    target = parent->sourceList()->get_ref(bandIndex);
            }
            const auto source = std::dynamic_pointer_cast<InputSource>(target);
            const auto stored = std::dynamic_pointer_cast<Stored>(target);
            const auto filter = std::dynamic_pointer_cast<FilterSource>(target);
            const auto window = std::dynamic_pointer_cast<Windowing>(target);
            const auto composite = std::dynamic_pointer_cast<Union>(target);
            const auto standard = std::dynamic_pointer_cast<StandardLine>(target);
            const auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(target);
            const auto field = str("field");
            const auto value = args.value("value");
            bool frozen = false;
            for (const auto &entry : m_workspace->measurements()) {
                const auto measurement = entry.toMap();
                if (measurement.value("state").toString() != "preparing" &&
                    measurement.value("state").toString() != "recording-requested")
                    continue;
                for (const auto &point : measurement.value("points").toList())
                    frozen |= QUuid(point.toMap().value("snapshot").toMap().value("sourceId").toString()) == sourceId;
            }
            const auto statusTime = QDateTime::fromString(m_worker->lastUpdateUtc(), Qt::ISODateWithMs);
            if (!target || std::dynamic_pointer_cast<remote::Item>(target))
                error = tr("Select an existing local host source.");
            else if (args.value("confirmed") != QJsonValue(true))
                error = tr("Source changes require explicit confirmation.");
            else if (m_worker->connectionState() != "ready" || !statusTime.isValid() ||
                     statusTime.msecsTo(QDateTime::currentDateTimeUtc()) > 5000 ||
                     !m_worker->status().contains("activeMeasurements"))
                error = tr("A current worker status is required for source changes.");
            else if (m_worker->status().value("activeMeasurements").toInt() != 0 || frozen)
                error = tr("Source changes are locked by an active capture or frozen preparation.");
            else {
                auto integer = [&](qsizetype low, qsizetype high) {
                    return value.isDouble() && value.toDouble() == double(value.toInt()) &&
                           value.toInt() >= low && value.toInt() <= high;
                };
                auto real = [&](double low, double high) {
                    return value.isDouble() && std::isfinite(value.toDouble()) &&
                           value.toDouble() >= low && value.toDouble() <= high;
                };
                if (field == "name" && value.isString() && !value.toString().trimmed().isEmpty() && value.toString().size() <= 200) {
                    if (filter) filter->setAutoName(false);
                    if (composite) composite->setAutoName(false);
                    target->setName(value.toString().trimmed());
                    ok = true;
                }
                else if (field == "color" && value.isString() && QColor(value.toString()).isValid())
                    target->setColor(QColor(value.toString())), ok = true;
                else if (field == "active" && value.isBool())
                    target->setActive(value.toBool()), ok = true;
                else if (stored && field == "notes" && value.isString() && value.toString().size() <= 4096)
                    stored->setNotes(value.toString()), ok = true;
                else if (stored && field == "polarity" && value.isBool())
                    stored->setPolarity(value.toBool()), ok = true;
                else if (stored && field == "inverse" && value.isBool())
                    stored->setInverse(value.toBool()), ok = true;
                else if (stored && field == "ignoreCoherence" && value.isBool())
                    stored->setIgnoreCoherence(value.toBool()), ok = true;
                else if (stored && field == "gain" && real(-30, 30))
                    stored->setGain(float(value.toDouble())), ok = true;
                else if (stored && field == "delay" && real(-100, 100))
                    stored->setDelay(float(value.toDouble())), ok = true;
                else if (filter && field == "type" && integer(0, filter->getAvailableTypes().toStringList().size() - 1))
                    filter->setType(static_cast<Meta::Filter::Type>(value.toInt())), ok = true;
                else if (filter && field == "mode" && !filter->limited() && integer(0, filter->getAvailableModes().toStringList().size() - 1))
                    filter->setMode(static_cast<Meta::Input::Mode>(value.toInt())), ok = true;
                else if (filter && field == "order" && integer(1, 10) && filter->getAvailableOrders().toList().contains(value.toInt()))
                    filter->setOrder(value.toInt()), ok = true;
                else if (filter && field == "cornerFrequency" && real(1, 96000))
                    filter->setCornerFrequency(float(value.toDouble())), ok = true;
                else if (filter && field == "gain" && filter->isGainAvailable() && real(-90, 90))
                    filter->setGain(float(value.toDouble())), ok = true;
                else if (filter && field == "q" && filter->isQAvailable() && real(0.1, 20))
                    filter->setQ(float(value.toDouble())), ok = true;
                else if (filter && field == "delay" && !filter->limited() && real(-100, 100))
                    filter->setDelay(float(value.toDouble())), ok = true;
                else if (filter && field == "polarity" && !filter->limited() && value.isBool())
                    filter->setPolarity(value.toBool()), ok = true;
                else if (filter && field == "autoName" && value.isBool())
                    filter->setAutoName(value.toBool()), ok = true;
                else if (composite && field == "operation" && integer(0, 6)) {
                    composite->setOperation(static_cast<Union::Operation>(value.toInt()));
                    if (value.toInt() == int(Union::Apply))
                        composite->setType(Union::Vector);
                    ok = true;
                } else if (composite && field == "type" && composite->operation() != Union::Apply && integer(0, 3))
                    composite->setType(static_cast<Union::Type>(value.toInt())), ok = true;
                else if (composite && field == "count" && integer(2, 10))
                    composite->setCount(value.toInt()), ok = true;
                else if (composite && field == "autoName" && value.isBool())
                    composite->setAutoName(value.toBool()), ok = true;
                else if (composite && field == "input" && value.isObject()) {
                    const auto input = value.toObject();
                    const auto index = input.value("index").toInt(-1);
                    const auto inputId = input.value("sourceId").toString();
                    const auto id = QUuid(inputId);
                    const auto candidate = id.isNull() ? Shared::Source() : m_sourceList->getByUUid(id);
                    if (input.value("sourceId").isString() && index >= 0 && index < composite->count() &&
                        (inputId.isEmpty() || (candidate && !std::dynamic_pointer_cast<remote::Item>(candidate) &&
                                              !std::dynamic_pointer_cast<Source::Group>(candidate) &&
                                              safeSourceLink(target, candidate))))
                        ok = composite->setSource(index, candidate);
                    if (!ok) error = tr("Select an available host source without a cycle or an overly complex source graph.");
                } else if (window && field == "domain" && integer(0, 1))
                    window->setDomain(static_cast<Meta::Windowing::SourceDomain>(value.toInt())), ok = true;
                else if (window && field == "mode" && integer(0, window->domain() == Meta::Windowing::Frequency ? 8 : 11))
                    window->setMode(static_cast<Meta::Windowing::Mode>(value.toInt())), ok = true;
                else if (window && field == "window" && integer(0, window->getAvailableWindowTypes().toStringList().size() - 1))
                    window->setWindowFunctionType(static_cast<WindowFunction::Type>(value.toInt())), ok = true;
                else if (window && field == "wide" && real(0.1, 10000))
                    window->setWide(float(value.toDouble())), ok = true;
                else if (window && field == "offset" && real(-2000, 2000))
                    window->setOffset(float(value.toDouble())), ok = true;
                else if (window && field == "minFrequency" && real(0, window->maxFrequency()))
                    window->setMinFrequency(float(value.toDouble())), ok = true;
                else if (window && field == "maxFrequency" && real(window->minFrequency(), 96000))
                    window->setMaxFrequency(float(value.toDouble())), ok = true;
                else if (window && field == "input" && value.isString()) {
                    const auto candidate = m_sourceList->getByUUid(QUuid(value.toString()));
                    if (value.toString().isEmpty() || (candidate && !std::dynamic_pointer_cast<remote::Item>(candidate) &&
                                                        !std::dynamic_pointer_cast<Source::Group>(candidate) &&
                                                        safeSourceLink(target, candidate))) {
                        window->setSource(candidate);
                        ok = true;
                    }
                    if (!ok) error = tr("Select an available host source without a cycle or an overly complex source graph.");
                } else if (standard && field == "mode" && integer(0, standard->getAvailableModes().toStringList().size() - 1))
                    standard->setMode(value.toInt()), ok = true;
                else if (standard && field == "transformMode" && integer(0, standard->getAvailableTransformModes().toStringList().size() - 1))
                    standard->setTransformMode(static_cast<Meta::Input::Mode>(value.toInt())), ok = true;
                else if (standard && field == "loudness" && real(20, 100))
                    standard->setLoudness(float(value.toDouble())), ok = true;
                else if (equalizer && field == "mode" && integer(0, equalizer->getAvailableModes().toStringList().size() - 1))
                    equalizer->setMode(static_cast<Meta::Input::Mode>(value.toInt())), ok = true;
                else if (equalizer && field == "size" && integer(1, 32))
                    equalizer->setSize(value.toInt()), ok = true;
                else if ((filter || standard || equalizer) && field == "sampleRate" &&
                         integer(44100, 192000) && (value.toInt() == 44100 || value.toInt() == 48000 ||
                         value.toInt() == 96000 || value.toInt() == 192000))
                    target->setSampleRate(value.toInt()), ok = true;
                else if ((filter || window || composite) && field == "store" && value.isNull()) {
                    const auto saved = target->store();
                    if (saved) {
                        saved->setActive(true);
                        m_sourceList->appendItem(saved, true);
                        ok = true;
                    }
                }
                else if (!source)
                    error = tr("This host source does not support that control.");
                else if (field == "polarity" && value.isBool())
                    source->setPolarity(value.toBool()), ok = true;
                else if (field == "gain" && real(-90, 90))
                    source->setGain(float(value.toDouble())), ok = source->configurationError().isEmpty();
                else if (field == "offset" && real(-90, 90))
                    source->setOffset(float(value.toDouble())), ok = true;
                else if (field == "delay" && integer(-96000, 96000))
                    source->setDelay(value.toInt()), ok = true;
                else if (field == "average" && integer(1, 100))
                    source->setAverage(value.toInt()), ok = true;
                else if (field == "mode" && integer(0, source->getAvailableModes().toStringList().size() - 1))
                    source->setMode(QVariant(value.toInt())), ok = true;
                else if (field == "averageType" && integer(0, 2))
                    source->setAverageType(QVariant(value.toInt())), ok = true;
                else if (field == "levelResponse" && integer(0, 1))
                    source->setLevelResponse(QVariant(value.toInt())), ok = true;
                else if (field == "filtersFrequency" && integer(0, 2))
                    source->setFiltersFrequency(QVariant(value.toInt())), ok = true;
                else if (field == "window" && integer(0, source->getAvailableWindowTypes().toStringList().size() - 1))
                    source->setWindowFunctionType(QVariant(value.toInt())), ok = true;
                else if (field == "inputFilter" && integer(0, source->getAvailableInputFilters().toStringList().size() - 1))
                    source->setInputFilter(QVariant(value.toInt())), ok = true;
                else if (field == "calibration" && value.isBool() && (!value.toBool() || source->calibrationLoaded()))
                    source->setCalibration(value.toBool()), ok = true;
                else if (field == "resetAverage" && value.isNull())
                    source->resetAverage(), ok = true;
                else if (field == "autoGain94" && value.isNull()) {
                    const auto proposed = 94.0 - 140.0 - source->level(Weighting::A, Meter::Slow) + source->gain();
                    if (std::isfinite(proposed) && proposed >= -90 && proposed <= 90)
                        source->setGain(float(proposed)), ok = source->configurationError().isEmpty();
                }
                else if (field == "store" && value.isNull()) {
                    const auto stored = source->store();
                    if (stored) {
                        stored->setActive(true);
                        m_sourceList->appendItem(stored, true);
                        ok = true;
                    }
                } else if (field == "deviceId" && value.isString()) {
                    for (const auto &device : devices()) {
                        if (device.id() == value.toString() && !device.inputChannels().isEmpty()) {
                            source->setDeviceId(device.id());
                            ok = source->deviceId() == device.id();
                            break;
                        }
                    }
                } else if ((field == "dataChanel" || field == "referenceChanel") && value.isDouble()) {
                    for (const auto &device : devices()) {
                        if (device.id() == source->deviceId() && integer(0, device.inputChannels().size())) {
                            if (field == "dataChanel")
                                source->setDataChanel(value.toInt());
                            else
                                source->setReferenceChanel(value.toInt());
                            ok = true;
                            break;
                        }
                    }
                }
                if (!ok && error.isEmpty())
                    error = ((field == "gain" || field == "autoGain94") && !source->configurationError().isEmpty()) ?
                        source->configurationError() :
                        tr("Invalid or unavailable source setting. Calibration files and archives must be managed locally on the host.");
            }
        } else if (operation == "createJob") {
            QSet<QString> existing;
            for (const auto &job : m_workspace->jobs())
                existing.insert(job.toMap().value("id").toString());
            ok = m_workspace->createJob(str("name"), str("profileId"),
                args.value("assessmentRules").toArray().toVariantList(), str("rationale"));
            if (ok) {
                for (const auto &job : m_workspace->jobs()) {
                    const auto id = job.toMap().value("id").toString();
                    if (!existing.contains(id))
                        result.insert("jobId", id);
                }
            }
        } else if (operation == "renameJob") {
            ok = m_workspace->renameJob(str("jobId"), str("name"));
        } else if (operation == "updateJobProfile") {
            ok = m_workspace->updateJobProfile(str("jobId"), str("profileId"),
                args.value("assessmentRules").toArray().toVariantList(), str("rationale"));
        } else if (operation == "saveProfile") {
            if (!args.value("assessmentRules").isArray() || !args.value("name").isString() ||
                !args.value("rationale").isString() ||
                (args.contains("profileId") && !args.value("profileId").isString()))
                error = tr("Invalid saved profile settings.");
            else
                ok = m_workspace->saveProfile(str("name"), args.value("assessmentRules").toArray().toVariantList(),
                                               str("rationale"), str("profileId"));
        } else if (operation == "deleteProfile") {
            ok = m_workspace->deleteProfile(str("profileId"));
        } else if (operation == "updateAudienceLocation") {
            ok = m_workspace->updateAudienceLocation(str("jobId"), str("jobPointId"),
                                                     args.value("location").toObject().toVariantMap());
        } else if (operation == "archiveDraft") {
            ok = m_workspace->archiveDraft(str("jobId"));
        } else if (operation == "cancelPreparation") {
            ok = m_workspace->cancelPreparation(str("measurementId"), str("reason"));
        } else if (operation == "addPoint") {
            const auto sourceId = QUuid(str("sourceId"));
            const auto source = std::dynamic_pointer_cast<InputSource>(m_sourceList->getByUUid(sourceId));
            if (!source) {
                error = tr("Select an existing server input source.");
            } else {
                auto chain = args.value("chain").toObject().toVariantMap();
                chain.remove("sourceSnapshot");
                chain.insert("sourceSnapshot", source->toJSON().toVariantMap());
                ok = m_workspace->addPoint(str("jobId"), str("name"),
                                            sourceId.toString(QUuid::WithoutBraces), chain);
            }
        } else if (operation == "prepareMeasurement") {
            QSet<QString> existing;
            for (const auto &measurement : m_workspace->measurements())
                existing.insert(measurement.toMap().value("id").toString());
            ok = m_workspace->prepareMeasurement(str("jobId"), str("name"), str("operatorName"));
            if (ok) {
                for (const auto &measurement : m_workspace->measurements()) {
                    const auto id = measurement.toMap().value("id").toString();
                    if (!existing.contains(id))
                        result.insert("measurementId", id);
                }
            }
        } else if (operation == "captureCheck") {
            releaseStoppedChecks(str("measurementPointId"), str("phase"));
            if (args.value("confirmed") != QJsonValue(true) || m_worker->connectionState() != "ready")
                error = tr("An explicit confirmation and a ready worker are required.");
            else if (m_acousticChecks.size() >= 8)
                error = tr("Too many pending acoustic checks.");
            else {
                const auto measurementPointId = str("measurementPointId");
                const auto phase = str("phase");
                const auto duration = args.value("durationSeconds");
                bool alreadyRequested = false;
                for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it)
                    alreadyRequested |= it.value().value("measurementPointId").toString() == measurementPointId &&
                                        it.value().value("phase").toString() == phase;
                if (alreadyRequested)
                    error = tr("A check for this point and phase is already pending.");
                else if (!args.value("referenceDb").isDouble() || !args.value("frequencyHz").isDouble() ||
                    !duration.isDouble() || duration.toDouble() != double(duration.toInt()))
                    error = tr("Invalid acoustic check parameters.");
                else {
                    const auto request = m_workspace->prepareAcousticCheck(measurementPointId, phase,
                        args.value("referenceDb").toDouble(), args.value("frequencyHz").toDouble(), duration.toInt());
                    if (!request.isEmpty()) {
                        const auto checkId = request.value("measurementId").toString();
                        ok = m_worker->startRecording(request);
                        if (ok) {
                            m_acousticChecks.insert(checkId, {{"measurementPointId", measurementPointId}, {"phase", phase}});
                            m_worker->observeRecording(checkId, QStringLiteral("remote-server"));
                            m_observedMeasurements.insert(checkId);
                            result = {{"captureId", checkId}};
                            pending = true;
                        } else {
                            error = m_worker->lastError();
                        }
                    }
                }
            }
        } else if (operation == "inspectCapturedCheck" || operation == "recordCapturedCheck") {
            const auto checkId = str("captureId");
            const auto check = m_acousticChecks.value(checkId);
            const auto recording = m_worker->recordingFor(checkId);
            if (check.isEmpty() || check.value("measurementPointId").toString() != str("measurementPointId") ||
                !recording.value("fresh").toBool() || recording.value("measurementId").toString() != checkId ||
                recording.value("state").toString() != "stopped" || recording.value("directory").toString().isEmpty()) {
                error = tr("A fresh, completed check for the targeted point is required.");
            } else {
                const auto measurementPointId = str("measurementPointId");
                const auto directory = QDir(recording.value("directory").toString()).filePath(measurementPointId);
                const auto post = check.value("phase").toString() == "post";
                if (operation == "inspectCapturedCheck") {
                    result = m_workspace->inspectGuidedCheck(measurementPointId, directory, post);
                    ok = !result.isEmpty();
                } else {
                    ok = m_workspace->recordGuidedCheck(measurementPointId, directory, str("expectedDigest"), post);
                    if (ok) {
                        QString documentedCheck;
                        for (const auto &measurement : m_workspace->measurements())
                            for (const auto &point : measurement.toMap().value("points").toList()) {
                                const auto prepared = point.toMap();
                                if (prepared.value("id").toString() == measurementPointId) {
                                    const auto checks = prepared.value("checks").toList();
                                    if (!checks.isEmpty())
                                        documentedCheck = checks.last().toMap().value("id").toString();
                                }
                            }
                        if (documentedCheck.isEmpty()) {
                            ok = false;
                            error = tr("The documented calibration check could not be reloaded.");
                        } else if (args.value("applyGain") == QJsonValue(true)) {
                            result = m_workspace->applyCapturedGain(measurementPointId, documentedCheck, true);
                            ok = !result.isEmpty();
                        } else {
                            result = {{"checkId", documentedCheck}};
                        }
                    }
                    if (ok) {
                        m_acousticChecks.remove(checkId);
                        m_worker->releaseRecording(checkId, QStringLiteral("remote-server"));
                        m_observedMeasurements.remove(checkId);
                    }
                }
            }
        } else if (operation == "setLocationEnabled") {
            if (!args.value("enabled").isBool())
                error = tr("Select whether to enable the measured correction.");
            else {
                result = m_workspace->setLocationEnabled(str("measurementPointId"), args.value("enabled").toBool());
                ok = !result.isEmpty();
            }
        } else if (operation == "captureLocation") {
            releaseStoppedChecks(str("measurementPointId"), "location", str("baselineId"));
            if (m_worker->connectionState() != "ready" || m_acousticChecks.size() >= 8 ||
                !args.value("durationSeconds").isDouble() ||
                args.value("durationSeconds").toDouble() != args.value("durationSeconds").toInt()) {
                error = tr("A ready worker and a valid comparison duration are required.");
            } else {
                const auto request = m_workspace->prepareLocationCheck(str("measurementPointId"), str("position"),
                    str("locationName"), args.value("durationSeconds").toInt(),
                    args.value("signalSettings").toObject().toVariantMap(), str("baselineId"));
                if (!request.isEmpty()) {
                    const auto id = request.value("measurementId").toString();
                    ok = m_worker->startRecording(request);
                    if (ok) {
                        m_acousticChecks.insert(id, {{"measurementPointId", str("measurementPointId")}, {"phase", "location"}});
                        m_worker->observeRecording(id, QStringLiteral("remote-server"));
                        m_observedMeasurements.insert(id);
                        result = {{"captureId", id}};
                        pending = true;
                    } else {
                        error = m_worker->lastError();
                    }
                }
            }
        } else if (operation == "inspectLocation" || operation == "applyLocation") {
            const auto ids = operation == "inspectLocation" ? QStringList{str("captureId")} :
                QStringList{str("baselineId"), str("targetId")};
            bool valid = true;
            for (const auto &id : ids) {
                const auto check = m_acousticChecks.value(id);
                const auto recording = m_worker->recordingFor(id);
                valid &= check.value("measurementPointId").toString() == str("measurementPointId") &&
                    check.value("phase").toString() == "location" &&
                    recording.value("fresh").toBool() && recording.value("state").toString() == "stopped";
            }
            if (!valid) {
                error = tr("Completed, verified location captures for this measurement are required.");
            } else {
                result = operation == "inspectLocation" ?
                    m_workspace->inspectLocationCheck(str("measurementPointId"), str("captureId")) :
                    m_workspace->applyCapturedLocation(str("measurementPointId"), str("baselineId"), str("targetId"),
                                                       args.value("confirmed") == QJsonValue(true));
                ok = !result.isEmpty();
                if (ok && operation == "applyLocation")
                    for (const auto &id : ids) {
                        m_acousticChecks.remove(id);
                        m_worker->releaseRecording(id, QStringLiteral("remote-server"));
                        m_observedMeasurements.remove(id);
                    }
            }
        } else if (operation == "applyCapturedGain") {
            result = m_workspace->applyCapturedGain(str("measurementPointId"), str("checkId"),
                                                      args.value("confirmed") == QJsonValue(true));
            ok = !result.isEmpty();
        } else if (operation == "prepareRecording") {
            const auto enabled = args.value("eventAudioEnabled");
            const auto budget = args.value("eventAudioBudgetBytes");
            const bool invalidBudget = args.contains("eventAudioBudgetBytes") &&
                (!budget.isDouble() || !std::isfinite(budget.toDouble()) ||
                 std::floor(budget.toDouble()) != budget.toDouble() ||
                 budget.toDouble() < 48 || budget.toDouble() > 9007199254740991.0);
            if ((args.contains("eventAudioEnabled") && !enabled.isBool()) || invalidBudget ||
                (enabled == QJsonValue(true) && !args.contains("eventAudioBudgetBytes"))) {
                error = tr("Invalid event-audio recording options.");
            } else {
                result = m_workspace->prepareRecording(str("measurementId"),
                    args.value("confirmedUnvalidated") == QJsonValue(true),
                    enabled == QJsonValue(true),
                    budget.isDouble() ? qint64(budget.toDouble()) : 1073741824LL);
                ok = !result.isEmpty();
            }
        } else if (operation == "startRecording") {
            QVariantMap request;
            const auto measurementId = str("measurementId");
            if (args.value("confirmed") != QJsonValue(true))
                error = tr("Starting a recording requires explicit confirmation.");
            else if (m_worker->connectionState() != "ready")
                error = tr("The measurement worker is not ready.");
            else if (m_workspace->validateRecordingRequest(measurementId, request)) {
                ok = m_worker->startRecording(request);
                pending = ok;
                if (!ok)
                    error = m_worker->lastError();
            }
        } else if (operation == "stopRecording") {
            const auto measurementId = str("measurementId");
            const auto recording = m_worker->recordingFor(measurementId);
            if (args.value("confirmed") != QJsonValue(true))
                error = tr("Stopping a recording requires explicit confirmation.");
            else if (QUuid(measurementId).isNull() || !recording.value("fresh").toBool() ||
                     recording.value("measurementId").toString() != measurementId ||
                     recording.value("state").toString() != "recording")
                error = tr("A fresh recording status for the targeted measurement is required.");
            else {
                ok = m_worker->stopRecording(measurementId);
                pending = ok;
                if (!ok)
                    error = m_worker->lastError();
            }
        } else if (operation == "importRecordedMeasurement") {
            const auto measurementId = str("measurementId");
            const auto recording = m_worker->recordingFor(measurementId);
            if (!recording.value("fresh").toBool() ||
                recording.value("measurementId").toString() != measurementId ||
                recording.value("state").toString() != "stopped" ||
                recording.value("directory").toString().isEmpty())
                error = tr("A fresh, stopped server recording is required.");
            else
                ok = m_workspace->importRecordedMeasurement(measurementId, recording.value("directory").toString());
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
    auto message = document["message"].toString();
    if (message == "workspaceCommand")
        return workspaceCommand(document.object());
    if (message == "workspaceSnapshot") {
        if (!m_workspace || !m_worker || (!m_workspace->ready() && !m_workspace->initialize()))
            return QJsonDocument(QJsonObject{{"message", "error"}, {"string", tr("Workspace unavailable.")}})
                .toJson(QJsonDocument::Compact);
        if (!m_defaultJobEnsured) {
            if (!m_workspace->ensureDefaultJob())
                return QJsonDocument(QJsonObject{{"message", "error"}, {"string", m_workspace->lastError()}})
                    .toJson(QJsonDocument::Compact);
            m_defaultJobEnsured = true;
        }
    }
    auto guard = m_sourceList->lock();
    if (message == "reportBegin" || message == "reportChunk" || message == "reportEnd")
        return reportRequest(document.object());
    if (message == "recordingTimeline") {
        const auto request = document.object();
        const auto id = request.value("requestId").toString();
        const auto measurementId = request.value("measurementId").toString();
        const auto measurementPointId = request.value("measurementPointId").toString();
        const auto from = request.value("fromSeconds");
        const auto to = request.value("toSeconds");
        if (!m_workspace || QUuid(id).isNull() || QUuid(measurementId).isNull() || QUuid(measurementPointId).isNull() ||
            !from.isDouble() || !to.isDouble() || from.toDouble() < 0 ||
            to.toDouble() <= from.toDouble() || to.toDouble() > 366 * 24 * 60 * 60)
            return {};
        const auto result = m_workspace->recordingTimeline(measurementId, measurementPointId,
                                                            from.toDouble(), to.toDouble(), 360);
        return QJsonDocument(QJsonObject{{"message", "timelineResult"}, {"protocolVersion", PROTOCOL_VERSION},
            {"requestId", id}, {"measurementId", measurementId}, {"measurementPointId", measurementPointId},
            {"result", withoutLocalPaths(QJsonObject::fromVariantMap(result))}}).toJson(QJsonDocument::Compact);
    }
    if (message == "workspaceSnapshot") {
        QSet<QString> wanted;
        QSet<QString> knownMeasurements;
        for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it) {
            wanted.insert(it.key());
            if (!m_observedMeasurements.contains(it.key()))
                m_worker->observeRecording(it.key(), QStringLiteral("remote-server"));
        }
        for (const auto &value : m_workspace->measurements()) {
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
        for (const auto &id : std::as_const(m_observedMeasurements)) {
            if (!wanted.contains(id))
                m_worker->releaseRecording(id, QStringLiteral("remote-server"));
        }
        m_observedMeasurements = wanted;
        auto recordings = m_worker->recordings();
        for (auto it = recordings.begin(); it != recordings.end(); ++it) {
            auto recording = it.value().toMap();
            recording.remove("directory");
            recording["statusAgeMs"] = m_worker->recordingAgeMs(it.key());
            if (knownMeasurements.contains(it.key()))
                recording["assessment"] = m_workspace->assessRecording(it.key(), recording.value("points").toList(),
                    recording.value("fresh").toBool() && recording.value("state").toString() == "recording");
            it.value() = recording;
        }
        QJsonArray measurementSources, analysisSources;
        QJsonArray inputDevices, outputDevices;
        for (const auto &device : devices()) {
            if (!device.inputChannels().isEmpty())
                inputDevices.append(QJsonObject{{"id", device.id()}, {"name", device.name()},
                    {"channels", QJsonArray::fromStringList(device.inputChannels())}});
            if (!device.outputChannels().isEmpty())
                outputDevices.append(QJsonObject{{"id", device.id()}, {"name", device.name()},
                    {"channels", QJsonArray::fromStringList(device.outputChannels())}});
        }
        std::function<void(SourceList *)> collectSources = [&](SourceList *list) {
            for (const auto &source : *list) {
                if (!source || std::dynamic_pointer_cast<remote::Item>(source))
                    continue;
                QJsonObject description{{"uuid", source->uuid().toString(QUuid::WithoutBraces)},
                    {"name", source->name()}, {"color", source->color().name(QColor::HexArgb)},
                    {"active", source->active()}, {"kind", "basic"},
                    {"controls", QJsonArray{"name", "color", "active"}}, {"archiveFileControl", false}};
                if (auto inputSource = std::dynamic_pointer_cast<InputSource>(source)) {
                    description = QJsonObject{{"uuid", inputSource->uuid().toString(QUuid::WithoutBraces)},
                        {"name", inputSource->name()}, {"color", inputSource->color().name(QColor::HexArgb)},
                        {"kind", "input"},
                        {"active", inputSource->active()}, {"gain", inputSource->gain()}, {"offset", inputSource->offset()},
                        {"polarity", inputSource->polarity()}, {"delay", inputSource->delay()},
                        {"average", int(inputSource->average())}, {"averageType", int(inputSource->averageType())},
                        {"mode", int(inputSource->mode())}, {"levelResponse", int(inputSource->levelResponse())},
                        {"filtersFrequency", int(inputSource->filtersFrequency())},
                        {"window", int(inputSource->windowFunctionType())}, {"inputFilter", int(inputSource->inputFilter())},
                        {"modes", QJsonArray::fromStringList(inputSource->getAvailableModes().toStringList())},
                        {"windows", QJsonArray::fromStringList(inputSource->getAvailableWindowTypes().toStringList())},
                        {"inputFilters", QJsonArray::fromStringList(inputSource->getAvailableInputFilters().toStringList())},
                        {"deviceId", inputSource->deviceId()}, {"dataChanel", int(inputSource->dataChanel())},
                        {"referenceChanel", int(inputSource->referenceChanel())},
                        {"calibration", inputSource->calibration()}, {"calibrationLoaded", inputSource->calibrationLoaded()},
                        {"controls", QJsonArray{"name", "color", "active", "polarity", "gain", "offset", "delay",
                            "average", "averageType", "levelResponse", "filtersFrequency", "mode", "window", "inputFilter",
                            "deviceId", "dataChanel", "referenceChanel", "calibration", "resetAverage", "autoGain94", "store"}},
                        {"calibrationFileControl", false}, {"archiveFileControl", false}};
                    measurementSources.append(description);
                } else if (auto stored = std::dynamic_pointer_cast<Stored>(source)) {
                    description["kind"] = "stored";
                    description["gain"] = stored->gain();
                    description["delay"] = stored->delay();
                    description["notes"] = stored->notes();
                    description["polarity"] = stored->polarity();
                    description["inverse"] = stored->inverse();
                    description["ignoreCoherence"] = stored->ignoreCoherence();
                    description["controls"] = QJsonArray{"name", "color", "active", "gain", "delay", "notes",
                                                          "polarity", "inverse", "ignoreCoherence"};
                } else if (auto filter = std::dynamic_pointer_cast<FilterSource>(source)) {
                    description["kind"] = "filter";
                    description["type"] = int(filter->type());
                    description["types"] = QJsonArray::fromStringList(filter->getAvailableTypes().toStringList());
                    description["mode"] = int(filter->mode());
                    description["modes"] = QJsonArray::fromStringList(filter->getAvailableModes().toStringList());
                    description["order"] = int(filter->order());
                    description["orders"] = QJsonArray::fromVariantList(filter->getAvailableOrders().toList());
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
                    description["controls"] = QJsonArray{"name", "color", "active", "type", "mode", "order",
                        "cornerFrequency", "gain", "q", "delay", "polarity", "autoName", "sampleRate", "store"};
                } else if (auto composite = std::dynamic_pointer_cast<Union>(source)) {
                    description["kind"] = "union";
                    description["operation"] = int(composite->operation());
                    description["type"] = int(composite->type());
                    description["count"] = composite->count();
                    description["autoName"] = composite->autoName();
                    QJsonArray inputs;
                    for (int i = 0; i < composite->count(); ++i)
                        inputs.append(composite->getSourceId(i).toString(QUuid::WithoutBraces));
                    description["inputs"] = inputs;
                    description["controls"] = QJsonArray{"name", "color", "active", "operation", "type",
                                                          "count", "autoName", "input", "store"};
                } else if (auto window = std::dynamic_pointer_cast<Windowing>(source)) {
                    description["kind"] = "windowing";
                    description["domain"] = int(window->domain());
                    description["mode"] = int(window->mode());
                    description["modes"] = QJsonArray::fromStringList(window->getAvailableModes().toStringList());
                    description["window"] = int(window->windowFunctionType());
                    description["windows"] = QJsonArray::fromStringList(window->getAvailableWindowTypes().toStringList());
                    description["wide"] = window->wide();
                    description["offset"] = window->offset();
                    description["minFrequency"] = window->minFrequency();
                    description["maxFrequency"] = window->maxFrequency();
                    description["input"] = window->sourceId().toString(QUuid::WithoutBraces);
                    description["controls"] = QJsonArray{"name", "color", "active", "domain", "mode", "window",
                        "wide", "offset", "minFrequency", "maxFrequency", "input", "store"};
                } else if (auto standard = std::dynamic_pointer_cast<StandardLine>(source)) {
                    description["kind"] = "standard";
                    description["mode"] = int(standard->mode());
                    description["modes"] = QJsonArray::fromStringList(standard->getAvailableModes().toStringList());
                    description["transformMode"] = int(standard->transformMode());
                    description["transformModes"] = QJsonArray::fromStringList(standard->getAvailableTransformModes().toStringList());
                    description["loudness"] = standard->loudness();
                    description["sampleRate"] = int(standard->sampleRate());
                    description["controls"] = QJsonArray{"name", "color", "active", "mode", "transformMode",
                                                          "loudness", "sampleRate"};
                } else if (auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(source)) {
                    description["kind"] = "equalizer";
                    description["mode"] = int(equalizer->mode());
                    description["modes"] = QJsonArray::fromStringList(equalizer->getAvailableModes().toStringList());
                    description["size"] = int(equalizer->size());
                    description["sampleRate"] = int(equalizer->sampleRate());
                    QJsonArray bands;
                    for (unsigned i = 0; i < equalizer->size(); ++i) {
                        const auto band = std::dynamic_pointer_cast<FilterSource>(equalizer->sourceList()->get_ref(i));
                        if (!band) continue;
                        bands.append(QJsonObject{{"name", band->name()}, {"color", band->color().name(QColor::HexArgb)},
                            {"active", band->active()}, {"type", int(band->type())},
                            {"types", QJsonArray::fromStringList(band->getAvailableTypes().toStringList())},
                            {"order", int(band->order())}, {"orders", QJsonArray::fromVariantList(band->getAvailableOrders().toList())},
                            {"cornerFrequency", band->cornerFrequency()}, {"gain", band->gain()}, {"q", band->q()},
                            {"gainAvailable", band->isGainAvailable()}, {"qAvailable", band->isQAvailable()},
                            {"autoName", band->autoName()}});
                    }
                    description["bands"] = bands;
                    description["controls"] = QJsonArray{"name", "color", "active", "mode", "size", "sampleRate", "band"};
                }
                description["selectableInput"] = !std::dynamic_pointer_cast<Source::Group>(source);
                analysisSources.append(description);
                if (auto group = std::dynamic_pointer_cast<Source::Group>(source))
                    collectSources(group->sourceList());
            }
        };
        collectSources(m_sourceList.get());
        const QJsonObject snapshot{
            {"message", "workspaceSnapshot"}, {"protocolVersion", PROTOCOL_VERSION},
            {"jobs", QJsonArray::fromVariantList(m_workspace->jobs())},
            {"measurements", QJsonArray::fromVariantList(m_workspace->measurements())},
            {"profiles", QJsonArray::fromVariantList(m_workspace->profiles())},
            {"metricCatalog", QJsonArray::fromVariantList(m_workspace->metricCatalog())},
            {"profileTemplatesAvailable", true},
            {"guidedCaptureWorkflows", true}, {"eventAudioRecordingAvailable", true},
            {"measurementSources", measurementSources},
            {"analysisSources", analysisSources},
            {"inputDevices", inputDevices},
            {"sourceControls", QJsonArray{"name", "color", "active", "polarity", "gain", "offset", "delay",
                "average", "averageType", "levelResponse", "filtersFrequency", "mode", "window", "inputFilter",
                "deviceId", "dataChanel", "referenceChanel", "calibration", "resetAverage", "autoGain94", "store"}},
            {"recordings", QJsonObject::fromVariantMap(recordings)},
            {"workerStatus", QJsonObject::fromVariantMap(m_worker->status())},
            {"workerState", m_worker->connectionState()}, {"lastUpdateUtc", m_worker->lastUpdateUtc()},
            {"controlEnabled", m_controlEnabled},
            {"generator", m_generator ? QJsonObject{
                 {"controlEnabled", m_controlEnabled && m_generatorEnable},
                 {"enabled", m_generator->getEnabled()},
                 {"gain", m_generator->gain()}, {"frequency", m_generator->frequency()},
                 {"type", m_generator->getType()}, {"types", QJsonArray::fromStringList(m_generator->getAvailableTypes().toStringList())},
                 {"duration", m_generator->duration()}, {"startFrequency", m_generator->startFrequency()},
                 {"endFrequency", m_generator->endFrequency()}, {"evenPolarity", m_generator->evenPolarity()},
                 {"deviceId", m_generator->deviceId()}, {"devices", outputDevices},
                 {"controls", QJsonArray{"enabled", "gain", "type", "frequency", "sweep", "duration",
                                         "evenPolarity", "deviceId", "channels"}},
                 {"channels", QJsonArray::fromVariantList([&]() {
                     QVariantList channels;
                     for (const int channel : m_generator->channels())
                         channels.append(channel);
                     return channels;
                 }())}}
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
        if (const auto inputSource = std::dynamic_pointer_cast<InputSource>(source)) {
            object["liveObservation"] = QJsonObject::fromVariantMap(inputSource->liveObservation());
            object["liveLeq"] = liveLevels(*inputSource);
            object["liveLeqWindows"] = liveLeqWindows(*inputSource);
            object["timeline"] = liveTimeline(*inputSource);
            object["estimatedDelta"] = double(inputSource->estimatedDelta());
            object["sampleRate"] = double(inputSource->sampleRate());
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
