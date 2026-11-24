/**
 *  OpenForkMeasure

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
#include "app/application.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStandardPaths>
#include <algorithm>
#include <optional>
#include <utility>

#include "audio/client.h"
#include "audio/eventaudioplayer.h"
#include "common/appearance.h"
#include "common/autosaver.h"
#include "common/notifier.h"
#include "common/settings.h"
#include "common/shortcutregistry.h"
#include "common/workingfolder.h"
#include "generator/generator.h"
#include "remote/remoteclient.h"
#include "remote/server.h"
#include "source/group.h"
#include "source/inputsource.h"
#include "source/sourcelist.h"
#include "model/targettrace.h"
#include "worker/remoteinput.h"
#include "worker/workerclient.h"
#include "worker/workerserver.h"
#include "workspace/workspace.h"

namespace app {

Application::Application(QGuiApplication *app, const Options &options, QObject *parent)
    : QObject(parent), m_app(app), m_options(options)
{
    wireServices();
}

Application::~Application()
{
    delete m_eventAudioPlayer;
    delete m_autoSaver;
    delete m_client;
    delete m_server;
    delete m_workspace;
    delete m_worker;
    delete m_targetTrace;
    delete m_shortcuts;
    delete m_appearance;
    delete m_settings;
}

void Application::wireServices()
{
    const auto dataDirectory = workingfolder::dataDirectory();
    if (dataDirectory.isEmpty()) {
        m_startupError = tr("The private application data directory is unavailable.");
        return;
    }

    m_settings = new Settings();
    m_appearance = new Appearance(m_settings);
    m_shortcuts = new ShortcutRegistry(m_settings->getGroup("shortcuts"));
    ShortcutRegistry::setInstance(m_shortcuts);

    const auto audioClient = audio::Client::getInstance();
    m_workerDirectory = QDir(dataDirectory).filePath("workspace/worker");
    // The worker must resolve the same data directory as this process.
    QStringList workerArguments{"--measurement-worker"};
    if (!m_options.dataDirectory.isEmpty())
        workerArguments << "--data-dir" << m_options.dataDirectory;
    m_worker = new worker::WorkerClient(
        m_workerDirectory, QCoreApplication::applicationFilePath(), workerArguments);
#ifndef Q_OS_IOS
    if (!audioClient->setInputOpener([this, audioClient, workerArguments](const QString &device,
                                                        InputDevice *endpoint,
                                                        const audio::Format &format) {
        QString error;
        const auto key = audioClient->inputDeviceKey(device);
        if (key.isEmpty()) {
            qWarning("Cannot open the shared worker input: the selected device has no cross-process key.");
            return static_cast<audio::Stream *>(nullptr);
        }
        auto *stream = worker::RemoteInput::open(m_workerDirectory, QCoreApplication::applicationFilePath(),
                         workerArguments, key, endpoint, format, error);
        if (!stream)
            qWarning().noquote() << "Cannot open the shared worker input:" << error;
        else
            m_worker->connectToWorker(false);
        return stream;
    })) {
        m_startupError = tr("The audio input backend could not be initialized.");
        return;
    }
#endif

    m_generator = std::make_shared<Generator>(m_settings->getGroup("generator"));
    m_sourceList = std::make_shared<SourceList>();
    m_autoSaver = new AutoSaver(m_settings->getGroup("autosaver"), m_sourceList);
    m_targetTrace = new TargetTrace(m_settings->getGroup("targettrace"));
    Notifier::getInstance();
    m_workspace = new workspace::Workspace(QDir(dataDirectory).filePath("workspace/workspace.sqlite"));

    wireWorkspaceResolvers();

#ifdef Q_OS_ANDROID
    QObject::connect(m_app, &QGuiApplication::applicationStateChanged, m_worker,
                     [this](Qt::ApplicationState state) {
        m_worker->setApplicationSuspended(state != Qt::ApplicationActive);
    });
    m_worker->setApplicationSuspended(QGuiApplication::applicationState() != Qt::ApplicationActive);
#endif

    audio::EventAudioPlayer::OutputServices outputServices;
    outputServices.devices = [audioClient]() {
        auto devices = audioClient->getDeviceList();
        devices.erase(std::remove_if(devices.begin(), devices.end(), [audioClient](const auto &device) {
            return !audioClient->eventAudioOutputSupported(device.id());
        }), devices.end());
        return devices;
    };
    outputServices.deviceKey = [audioClient](const QString &id) { return audioClient->outputDeviceKey(id); };
    outputServices.format = [audioClient](const QString &id) { return audioClient->deviceOutputFormat(id); };
    outputServices.open = [audioClient](const QString &id, QIODevice *endpoint, const audio::Format &format) {
        return audioClient->openOutput(id, endpoint, format);
    };
    outputServices.playbackGuard = [this](QString &error) {
        if (m_worker->guidedCheckMayBeActive()) {
            error = tr("Stop guided checks or reconnect to confirm their status before reviewing audio.");
            return false;
        }
        if (QFileInfo::exists(worker::WorkerServer::keyPath(m_workerDirectory)) &&
            (m_worker->connectionState() != "ready" ||
             !m_worker->status().value("exclusiveCheckPlayback").toBool())) {
            error = tr("The worker has not confirmed safe playback ownership.");
            return false;
        }
        return true;
    };
    m_eventAudioPlayer = new audio::EventAudioPlayer(m_workspace, m_workerDirectory, std::move(outputServices));
    QObject::connect(audioClient.data(), &audio::Client::deviceListChanged,
                     m_eventAudioPlayer, &audio::EventAudioPlayer::refreshOutputDevices);
    m_worker->setGuidedCheckStartGuard([this](QString &) {
        if (m_eventAudioPlayer->busy())
            m_eventAudioPlayer->stop();
        return true;
    });

    wireSourceConfiguration();

#ifndef Q_OS_IOS
    if (QFileInfo::exists(worker::WorkerServer::keyPath(m_workerDirectory)))
        m_worker->connectToWorker(false);
#endif

    m_client = new remote::Client(m_settings->getGroup("apiClient"));
    m_client->setSourceList(m_sourceList);
    m_client->loadSavedHosts(QDir(dataDirectory).filePath("remote"));

    m_server = new remote::Server(m_generator);
    m_server->setSourceList(m_sourceList);
    m_server->setWorkspaceServices(m_workspace, m_worker);
    if (m_options.remotePort > 0)
        m_server->setPort(m_options.remotePort);
    else
        m_server->setPort(m_settings->getGroup("remote")->value("port", remote::Network::DEFAULT_PORT).toInt());
    // The Remote settings panel edits the port; keep it across restarts.
    const auto remoteSettings = m_settings->getGroup("remote");
    QObject::connect(m_server, &remote::Server::portChanged, remoteSettings,
                     [remoteSettings, this]() { remoteSettings->setValue("port", m_server->port()); });
}

void Application::wireWorkspaceResolvers()
{
    wireInputSourceResolvers();
    wireRecordingPositionReader();
    // Coalesces calibration chain changes; queued, because gain changes may happen inside a workspace transaction.
    m_calibrationRefresh.setSingleShot(true);
    m_calibrationRefresh.setInterval(0);
    QObject::connect(&m_calibrationRefresh, &QTimer::timeout,
                     m_workspace, &workspace::Workspace::refreshCalibrationStates);
    wireCheckGuards();
    wireSourceAccessors();
    wireMeasurementDeletionGuard();
}

void Application::wireInputSourceResolvers()
{
    const auto audioClient = audio::Client::getInstance();
    const auto sourceList = m_sourceList;
    const workspace::Workspace::RecordingSourceResolver resolveMeasurementInput =
        [sourceList, audioClient](const QString &sourceId, const QJsonObject &snapshot,
                                   QJsonObject &binding, QString &error) {
            const auto source = std::dynamic_pointer_cast<InputSource>(sourceList->getByUUid(QUuid(sourceId)));
            if (!source || source->toJSON() != snapshot) {
                error = tr("The existing input source is missing or changed. Refresh the source or preparation and repeat the operation.");
                return false;
            }
            if (!audioClient->workerInputSupported(source->deviceId())) {
                error = tr("This input backend does not support worker recording (ASIO duplex migration is pending).");
                return false;
            }
            const auto format = audioClient->deviceInputFormat(source->deviceId());
            if (!format.isValid() || source->dataChanel() >= format.channelCount) {
                error = tr("Select an available physical input channel, not generator loopback.");
                return false;
            }
            const auto key = audioClient->inputDeviceKey(source->deviceId());
            if (key.isEmpty()) {
                error = tr("The selected input device has no cross-process device key.");
                return false;
            }
            binding = {{"device", key}, {"channel", int(source->dataChanel())},
                        {"channels", int(format.channelCount)}, {"sampleRate", int(format.sampleRate)}};
            return true;
        };
    m_workspace->setCalibrationSourceResolver(resolveMeasurementInput);
    m_workspace->setRecordingSourceResolver(
        [sourceList, resolveMeasurementInput](const QString &id, const QJsonObject &snapshot,
                                             QJsonObject &binding, QString &error) {
            const auto source = std::dynamic_pointer_cast<InputSource>(sourceList->getByUUid(QUuid(id)));
            if (source && source->levelResponse() != Meter::Exponential) {
                error = tr("Select exponential Fast/Slow in the existing input source options, then create a new preparation. Recording does not reinterpret rolling-window values as exponential levels.");
                return false;
            }
            return resolveMeasurementInput(id, snapshot, binding, error);
        });
    m_workspace->setAcousticGainAdjuster(
        [sourceList](const QString &sourceId, const QJsonObject &expected, double gain,
                     const std::optional<QJsonObject> &restoreCalibration, QJsonObject &updated, QString &error) {
            const auto source = std::dynamic_pointer_cast<InputSource>(sourceList->getByUUid(QUuid(sourceId)));
            if (!source || source->toJSON() != expected) {
                error = tr("The existing input source changed; repeat the acoustic check with its current settings.");
                return false;
            }
            source->setGain(gain);
            if (!source->configurationError().isEmpty()) {
                error = source->configurationError();
                return false;
            }
            if (restoreCalibration)
                source->setLastCalibration(*restoreCalibration);
            else
                source->recordCalibration();
            updated = source->toJSON();
            return true;
        });
}

void Application::wireRecordingPositionReader()
{
    m_workspace->setRecordingPositionReader(
        [this](const QString &measurementId, const QString &measurementPointId, quint64 &frame,
               quint32 &sampleRate, QString &error) {
            const auto recording = m_worker->recordingFor(measurementId);
            if (!recording.value("fresh").toBool() ||
                recording.value("measurementId").toString() != measurementId ||
                !QStringList{"recording", "stopped", "incomplete"}.contains(recording.value("state").toString())) {
                error = tr("The current recording status is unavailable or unconfirmed.");
                return false;
            }
            for (const auto &entry : recording.value("points").toList()) {
                const auto point = entry.toMap();
                if (point.value("id").toString() != measurementPointId)
                    continue;
                bool ok = false, rateOk = false;
                const auto text = point.value("committedFrames").toString();
                frame = text.toULongLong(&ok);
                const auto rate = point.value("sampleRate").toInt(&rateOk);
                if (ok && text == QString::number(frame) && rateOk && rate > 0 && rate <= 1536000 &&
                    point.value("sampleRate").toDouble() == rate) {
                    sampleRate = quint32(rate);
                    return true;
                }
                break;
            }
            error = tr("The current point's committed sample position or rate is unavailable.");
            return false;
        });
}

void Application::wireCheckGuards()
{
    const auto audioClient = audio::Client::getInstance();
    m_workspace->setInputChannelNamer([audioClient](const QString &deviceName, int channel) {
        for (const auto &device : audioClient->getDeviceList()) {
            const auto channels = device.inputChannels();
            if (device.name() == deviceName && channel < channels.size())
                return channels.at(channel);
        }
        return QString();
    });
    m_workspace->setSourceActivityGuard([this](const QString &id, QString &error) {
        if (QUuid(m_generator->autoShot()->lockedSource()) == QUuid(id)) {
            error = tr("Stop generator automation before calibrating this source.");
            return false;
        }
        if (m_worker->sourceMayBeRecording(id)) {
            error = tr("This source has an active or unconfirmed capture. Stop it before fitting a calibrator or moving the microphone.");
            return false;
        }
        return true;
    });
}

void Application::wireSourceAccessors()
{
    const auto sourceList = m_sourceList;
    m_workspace->setCalibrationStateReader([sourceList](const QString &id) {
        const auto source = std::dynamic_pointer_cast<InputSource>(sourceList->getByUUid(QUuid(id)));
        return source ? QJsonObject{{"chain", source->calibrationChain()},
                                    {"lastCalibration", source->lastCalibration()}} : QJsonObject();
    });
    m_workspace->setCalibrationRecorder([sourceList](const QString &id, const QString &captureId,
                                                     QString &error) {
        const auto source = std::dynamic_pointer_cast<InputSource>(sourceList->getByUUid(QUuid(id)));
        if (!source) {
            error = tr("The input source is unavailable.");
            return false;
        }
        source->recordCalibration(captureId);
        return true;
    });
    m_workspace->setSourceSnapshotReader(
        [sourceList](const QString &id, QJsonObject &snapshot, QString &error) {
            const auto source = std::dynamic_pointer_cast<InputSource>(sourceList->getByUUid(QUuid(id)));
            if (!source) {
                error = tr("The configured input source is unavailable.");
                return false;
            }
            snapshot = source->toJSON();
            return true;
        });
    m_workspace->setSourceRebindResolver(
        [sourceList](const QJsonObject &previous, QString &id, QJsonObject &snapshot, QString &error) {
            // A point keeps its documented equipment when the analysis source is
            // recreated. Match the replacement by device name, which survives a
            // delete and re-add, and prefer an active source.
            const auto deviceName = previous.value("deviceName").toString();
            if (deviceName.isEmpty()) {
                error = tr("The point has no documented device to match.");
                return false;
            }
            std::shared_ptr<InputSource> fallback;
            for (const auto &item : sourceList->items()) {
                const auto source = std::dynamic_pointer_cast<InputSource>(item);
                if (!source || source->deviceName() != deviceName)
                    continue;
                if (source->active()) {
                    fallback = source;
                    break;
                }
                if (!fallback)
                    fallback = source;
            }
            if (!fallback) {
                error = tr("No input source uses the documented device.");
                return false;
            }
            id = fallback->uuid().toString(QUuid::WithoutBraces);
            snapshot = fallback->toJSON();
            return true;
        });
    m_workspace->setLocationAdjuster(
        [sourceList](const QString &id, const QJsonObject &expected, const QJsonObject &location,
                     QJsonObject &updated, QString &error) {
            const auto source = std::dynamic_pointer_cast<InputSource>(sourceList->getByUUid(QUuid(id)));
            if (!source || source->toJSON() != expected) {
                error = tr("The source changed. Repeat preparation and the location comparison.");
                return false;
            }
            if (!source->applyLocationCorrection(location.toVariantMap())) {
                error = source->configurationError();
                return false;
            }
            updated = source->toJSON();
            return true;
        });
}

void Application::wireMeasurementDeletionGuard()
{
    m_workspace->setMeasurementDeletionGuard([this](const QStringList &ids, QString &error) {
        if (m_eventAudioPlayer->usesMeasurement(ids)) {
            m_eventAudioPlayer->stop();
            if (m_eventAudioPlayer->busy()) {
                error = tr("Wait for event-audio review to finish closing before deleting this measurement.");
                return false;
            }
        }
        const auto measurements = m_workspace->measurements();
        for (const auto &id : ids) {
            const auto snapshot = m_worker->recordingFor(id);
            const auto state = snapshot.value("state").toString();
            bool requested = false;
            for (const auto &value : measurements)
                requested |= value.toMap().value("id").toString() == id &&
                    value.toMap().value("state").toString() == "recording-requested";
            const bool associatedCheck = id != ids.first();
            if (associatedCheck && m_worker->recordingMayBeActive() &&
                (snapshot.isEmpty() || !snapshot.value("fresh").toBool())) {
                m_worker->observeRecording(id, "measurement-deletion");
                error = tr("The associated check's capture status is being verified. Try deleting again once its stop is confirmed.");
                return false;
            }
            m_worker->releaseRecording(id, "measurement-deletion");
            if (state == "recording" || state == "starting" || state == "persistence-error" ||
                !snapshot.value("pendingCommand").toString().isEmpty() ||
                (associatedCheck && m_worker->connectionState() != "ready") ||
                (requested && (snapshot.isEmpty() || !snapshot.value("fresh").toBool() ||
                    (state != "stopped" && state != "incomplete" && state != "failed" &&
                     state != "interrupted"))) ||
                (m_worker->connectionState() != "ready" && m_worker->recordingMayBeActive())) {
                error = tr("Active or unconfirmed recordings cannot be deleted. Reconnect and confirm that this capture stopped.");
                return false;
            }
        }
        return true;
    });
}

void Application::wireSourceConfiguration()
{
    const auto configureSource = [this](const Shared::Source &item) {
        if (const auto source = std::dynamic_pointer_cast<InputSource>(item)) {
            const auto id = source->uuid().toString(QUuid::WithoutBraces);
            QObject::connect(source.get(), &InputSource::calibrationStateChanged, &m_calibrationRefresh,
                             qOverload<>(&QTimer::start));
            source->setConfigurationGuard([this, id]() {
                if (QUuid(m_generator->autoShot()->lockedSource()) == QUuid(id))
                    return tr("Stop generator automation before changing this source's input or calibration settings.");
                return m_worker->sourceMayBeRecording(id) ?
                    tr("This source is recording or its stop is unconfirmed. Stop it before changing its input, level or calibration settings.") :
                    QString();
            });
        }
    };
    std::function<void(SourceList *)> configureList;
    configureList = [this, &configureSource, &configureList](SourceList *list) {
        if (list->property("measurementConfigurationGuardRegistered").toBool())
            return;
        list->setProperty("measurementConfigurationGuardRegistered", true);
        const auto configureItem = [&](const Shared::Source &item) {
            configureSource(item);
            if (const auto group = std::dynamic_pointer_cast<Source::Group>(item))
                configureList(group->sourceList());
        };
        for (const auto &item : list->items())
            configureItem(item);
        QObject::connect(list, &SourceList::postItemAppended, m_worker,
            [&, configureSource](const Shared::Source &item) {
                configureSource(item);
                if (const auto group = std::dynamic_pointer_cast<Source::Group>(item))
                    configureList(group->sourceList());
            });
    };
    configureList(m_sourceList.get());

    wireGeneratorSignals();
}

void Application::wireGeneratorSignals()
{
    const auto signalRevision = std::make_shared<quint64>(0);
    const auto signalChanged = [signalRevision]() { ++*signalRevision; };
    QObject::connect(m_generator.get(), &Generator::typeChanged, m_worker, signalChanged);
    QObject::connect(m_generator.get(), &Generator::gainChanged, m_worker, signalChanged);
    QObject::connect(m_generator.get(), &Generator::deviceIdChanged, m_worker, signalChanged);
    QObject::connect(m_generator.get(), &Generator::channelsChanged, m_worker, signalChanged);
    QObject::connect(m_generator.get(), &Generator::enabledChanged, m_worker, signalChanged);
    QObject::connect(m_generator.get(), &Generator::evenPolarityChanged, m_worker, signalChanged);

    const auto generator = m_generator;
    m_workspace->setTestSignalReader([generator, signalRevision]() {
        auto channels = generator->channels().values();
        std::sort(channels.begin(), channels.end());
        QVariantList selectedChannels;
        for (const auto channel : channels)
            selectedChannels.append(channel);
        return QVariantMap{{"kind", "internal-pink-noise"}, {"type", generator->getType()},
            {"enabled", generator->getEnabled()}, {"gainDb", generator->gain()},
            {"deviceId", generator->deviceId()}, {"channels", selectedChannels},
            {"evenPolarity", generator->evenPolarity()},
            {"revision", QString::number(*signalRevision)}};
    });
}

bool Application::startRemoteServer(QString &error)
{
    if (!m_server) {
        error = tr("The remote server is unavailable.");
        return false;
    }
    if (m_options.remoteControl)
        m_server->setControlEnabled(true);
    if (m_options.remoteGenerator)
        m_server->setGeneratorEnable(true);
    if (!m_server->start()) {
        error = m_server->lastError();
        return false;
    }
    return true;
}

QString Application::pairingCode() const
{
    return m_server ? m_server->pairingCode() : QString();
}

int Application::remotePort() const
{
    return m_server ? int(m_server->listenPort()) : 0;
}

} // namespace app
