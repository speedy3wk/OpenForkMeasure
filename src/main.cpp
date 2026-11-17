/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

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
#include <QApplication>
#include <QElapsedTimer>
#include <QQmlApplicationEngine>
#include <QtQuick/QQuickView>
#include <QQuickStyle>
#include <QQmlContext>
#include <QFontDatabase>
#include <QDir>
#include <QStandardPaths>
#include <algorithm>
#include <utility>
#include "audio/eventaudioplayer.h"
#include "workspace/workspace.h"
#include "worker/workerclient.h"
#include "worker/workerserver.h"
#include <QFileInfo>
#include "worker/remoteinput.h"
#include "common/settings.h"
#include "common/logger.h"
#include "common/notifier.h"
#include "src/generator/generator.h"
#include "src/targettrace.h"
#include "src/source/union.h"
#include "src/source/standardline.h"
#include "src/model/sourcemodel.h"
#include "src/sourcelist.h"
#include "src/shared/sourcelist_shared.h"
#include "src/source/group.h"
#include "src/chart/variablechart.h"
#include "src/chart/pianokeyboard.h"
#include "src/chart/viewlayout.h"
#include "src/source/measurement.h"

#include "audio/client.h"
#include "audio/devicemodel.h"
#include "common/appearance.h"
#include "common/shortcutregistry.h"
#include "common/autosaver.h"
#include "remote/server.h"
#include "remote/remoteclient.h"
#include "common/qmlservices.h"
#include "chart/meterplot.h"
#ifdef Q_OS_MACOS
#include "common/macosmenu.h"
#endif

#ifdef GRAPH_METAL
#include "src/chart/metal/seriesnode.h"
#endif

#ifndef APP_GIT_VERSION
#define APP_GIT_VERSION "unknow"
#endif

int main(int argc, char *argv[])
{
    if (argc > 1 && QByteArray(argv[1]) == "--soundlevel-worker")
        return soundlevel::runMeasurementWorker(argc, argv,
            [](const QString &device, InputDevice *endpoint, const audio::Format &format) {
                const auto client = audio::Client::getInstance();
                const auto localDevice = client->inputDeviceId(device);
                if (localDevice.isEmpty())
                    return static_cast<audio::Stream *>(nullptr);
                if (!client->workerInputSupported(localDevice)) {
                    qWarning("This audio backend requires shared input/output ownership before worker capture is supported.");
                    return static_cast<audio::Stream *>(nullptr);
                }
                return client->openInput(localDevice, endpoint, format);
            },
            [](const QString &device, int channel) {
                const auto client = audio::Client::getInstance();
                const auto localDevice = client->inputDeviceId(device);
                return localDevice.isEmpty() ? QList<audio::InputGainInfo>{} :
                    client->inputGainInfos(localDevice, channel);
            });

    QElapsedTimer startupTimer;
    startupTimer.start();
    qInstallMessageHandler(logger::messageHandler);

#ifdef GRAPH_METAL
    QQuickWindow::setGraphicsApi(Chart::SeriesNode::chooseRhi());
#elif defined(GRAPH_OPENGL)
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#if !QT_CONFIG(opengles2)
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);
#endif
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
#ifdef Q_OS_MACOS
    QSurfaceFormat surfaceFormat;
    surfaceFormat.setMajorVersion(3);
    surfaceFormat.setMinorVersion(3);
    surfaceFormat.setProfile(QSurfaceFormat::CoreProfile);
    QSurfaceFormat::setDefaultFormat(surfaceFormat);
#endif
#endif

#ifdef Q_OS_MACOS
    macosmenu::disableSystemFullScreenItem();
#endif
    QApplication app(argc, argv);
    QQuickStyle::setStyle("Material");
    QFontDatabase::addApplicationFont(":/fonts/Roboto/Regular.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Roboto/Bold.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Roboto/BoldItalic.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Roboto/Italic.ttf");
    QFontDatabase::addApplicationFont(":/fonts/osm.ttf");
    QCoreApplication::setApplicationName("OpenForkMeasure");
    QCoreApplication::setApplicationVersion(APP_GIT_VERSION);
    QCoreApplication::setOrganizationName("speedy3wk");
    QCoreApplication::setOrganizationDomain("github.io");

    Settings settings;
    Appearance appearence(&settings);
    ShortcutRegistry shortcuts(settings.getGroup("shortcuts"));
    ShortcutRegistry::setInstance(&shortcuts);
    const auto audioClient = audio::Client::getInstance();
    const auto workerDirectory = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
                                     .filePath("soundlevel/worker");
#ifndef Q_OS_IOS
    if (!audioClient->setInputOpener([workerDirectory](const QString &device, InputDevice *endpoint,
                                                      const audio::Format &format) {
        QString error;
        const auto key = audio::Client::getInstance()->inputDeviceKey(device);
        if (key.isEmpty()) {
            qWarning("Cannot open the shared worker input: the selected device has no cross-process key.");
            return static_cast<audio::Stream *>(nullptr);
        }
        auto *stream = soundlevel::RemoteInput::open(workerDirectory, QCoreApplication::applicationFilePath(),
                         {"--soundlevel-worker"}, key, endpoint, format, error);
        if (!stream)
            qWarning().noquote() << "Cannot open the shared worker input:" << error;
        return stream;
    }))
        return 1;
#endif
    auto generator = std::make_shared<Generator>(settings.getGroup("generator"));
    Shared::SourceList sourceList = std::make_shared<SourceList>();
    AutoSaver autoSaver(settings.getGroup("autosaver"), sourceList);
    auto t = new TargetTrace(settings.getGroup("targettrace"));
    Notifier::getInstance();
    soundlevel::Workspace measurementWorkspace(
        QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
            .filePath("soundlevel/workspace.sqlite"));
    const soundlevel::Workspace::RecordingSourceResolver resolveMeasurementInput =
        [sourceList, audioClient](const QString &sourceId, const QJsonObject &snapshot,
                                   QJsonObject &binding, QString &error) {
            const auto source = std::dynamic_pointer_cast<Measurement>(sourceList->getByUUid(QUuid(sourceId)));
            if (!source || source->toJSON() != snapshot) {
                error = QObject::tr("The existing Measurement is missing or changed. Refresh the source or preparation and repeat the operation.");
                return false;
            }
            if (!audioClient->workerInputSupported(source->deviceId())) {
                error = QObject::tr("This input backend does not support worker recording (ASIO duplex migration is pending).");
                return false;
            }
            const auto format = audioClient->deviceInputFormat(source->deviceId());
            if (!format.isValid() || source->dataChanel() >= format.channelCount) {
                error = QObject::tr("Select an available physical input channel, not generator loopback.");
                return false;
            }
            const auto key = audioClient->inputDeviceKey(source->deviceId());
            if (key.isEmpty()) {
                error = QObject::tr("The selected input device has no cross-process device key.");
                return false;
            }
            binding = {{"device", key}, {"channel", int(source->dataChanel())},
                        {"channels", int(format.channelCount)}, {"sampleRate", int(format.sampleRate)}};
            return true;
        };
    measurementWorkspace.setCalibrationSourceResolver(resolveMeasurementInput);
    measurementWorkspace.setRecordingSourceResolver(
        [sourceList, resolveMeasurementInput](const QString &id, const QJsonObject &snapshot,
                                             QJsonObject &binding, QString &error) {
            const auto source = std::dynamic_pointer_cast<Measurement>(sourceList->getByUUid(QUuid(id)));
            if (source && source->levelResponse() != Meter::Exponential) {
                error = QObject::tr("Select exponential Fast/Slow in the existing Measurement options, then create a new preparation. Recording does not reinterpret rolling-window values as exponential levels.");
                return false;
            }
            return resolveMeasurementInput(id, snapshot, binding, error);
        });
    measurementWorkspace.setAcousticGainAdjuster(
        [sourceList](const QString &sourceId, const QJsonObject &expected, double gain,
                     bool verifiedInputGain, const QJsonObject &restoreCalibration,
                     QJsonObject &updated, QString &error) {
            const auto source = std::dynamic_pointer_cast<Measurement>(sourceList->getByUUid(QUuid(sourceId)));
            if (!source || source->toJSON() != expected) {
                error = QObject::tr("The existing Measurement changed; repeat the acoustic check with its current settings.");
                return false;
            }
            const auto previousCalibration = expected.value("hardwareInputGainCalibrationSnapshot").toObject();
            if (verifiedInputGain) {
                if (!source->recordVerifiedHardwareInputGainCalibration(
                        expected.value("hardwareInputGainSnapshot").toObject(), error))
                    return false;
            } else if (restoreCalibration != previousCalibration) {
                source->restoreHardwareInputGainCalibrationSnapshot(restoreCalibration);
            }
            source->setGain(gain);
            if (!source->configurationError().isEmpty()) {
                error = source->configurationError();
                source->restoreHardwareInputGainCalibrationSnapshot(previousCalibration);
                return false;
            }
            updated = source->toJSON();
            return true;
        });
    soundlevel::WorkerClient measurementWorker(
        workerDirectory,
        QCoreApplication::applicationFilePath(), {"--soundlevel-worker"});
#ifdef Q_OS_ANDROID
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &measurementWorker,
                     [&measurementWorker](Qt::ApplicationState state) {
        measurementWorker.setApplicationSuspended(state != Qt::ApplicationActive);
    });
    measurementWorker.setApplicationSuspended(QGuiApplication::applicationState() != Qt::ApplicationActive);
#endif
    soundlevel::EventAudioPlayer::OutputServices outputServices;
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
    outputServices.playbackGuard = [&measurementWorker, workerDirectory](QString &error) {
        if (measurementWorker.guidedCheckMayBeActive()) {
            error = QObject::tr("Stop guided checks or reconnect to confirm their status before reviewing audio.");
            return false;
        }
        if (QFileInfo::exists(soundlevel::WorkerServer::keyPath(workerDirectory)) &&
            (measurementWorker.connectionState() != "ready" ||
             !measurementWorker.status().value("exclusiveCheckPlayback").toBool())) {
            error = QObject::tr("The worker has not confirmed safe playback ownership.");
            return false;
        }
        return true;
    };
    soundlevel::EventAudioPlayer eventAudioPlayer(&measurementWorkspace, workerDirectory, std::move(outputServices));
    QObject::connect(audioClient.data(), &audio::Client::deviceListChanged,
                     &eventAudioPlayer, &soundlevel::EventAudioPlayer::refreshOutputDevices);
    measurementWorker.setGuidedCheckStartGuard([&eventAudioPlayer](QString &) {
        if (eventAudioPlayer.busy())
            eventAudioPlayer.stop();
        return true;
    });
    measurementWorkspace.setRecordingPositionReader(
        [&measurementWorker](const QString &sessionId, const QString &pointId, quint64 &frame,
                             quint32 &sampleRate, QString &error) {
            const auto recording = measurementWorker.recordingFor(sessionId);
            if (!recording.value("fresh").toBool() ||
                recording.value("sessionId").toString() != sessionId ||
                !QStringList{"recording", "stopped", "incomplete"}.contains(recording.value("state").toString())) {
                error = QObject::tr("The current recording status is unavailable or unconfirmed.");
                return false;
            }
            for (const auto &entry : recording.value("points").toList()) {
                const auto point = entry.toMap();
                if (point.value("id").toString() != pointId)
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
            error = QObject::tr("The current point's committed sample position or rate is unavailable.");
            return false;
        });
    const std::weak_ptr<SourceList> weakSourceList = sourceList;
    const auto configureSource = [&measurementWorker, generator, weakSourceList](const Shared::Source &item) {
        if (const auto source = std::dynamic_pointer_cast<Measurement>(item)) {
            const auto id = source->uuid().toString(QUuid::WithoutBraces);
            source->setConfigurationGuard([&measurementWorker, generator, id]() {
                if (QUuid(generator->autoShot()->lockedSource()) == QUuid(id))
                    return QObject::tr("Stop generator automation before changing this source's calibration.");
                return measurementWorker.sourceMayBeRecording(id) ?
                    QObject::tr("This source is recording or its stop is unconfirmed. Stop it before changing calibration, input gain or location correction.") :
                    QString();
            });
            const std::weak_ptr<Measurement> weakSource = source;
            source->setHardwareInputGainGuard(
                [weakSourceList, &measurementWorker, generator, weakSource](const audio::InputGainInfo &gain) {
                const auto changedSource = weakSource.lock();
                if (!changedSource)
                    return QObject::tr("The Measurement source is no longer available.");
                if (!gain.hardwareProven || gain.shared || gain.channel < 0 ||
                    static_cast<unsigned int>(gain.channel) != changedSource->dataChanel())
                    return QObject::tr("Only a verified physical input gain dedicated to this channel can be changed.");
                const auto sourceList = weakSourceList.lock();
                if (!sourceList)
                    return QObject::tr("The source list is no longer available.");
                QString error;
                std::function<void(SourceList *)> inspectList;
                inspectList = [&](SourceList *list) {
                    if (!list || !error.isEmpty())
                        return;
                    for (const auto &candidate : list->items()) {
                        if (const auto measurement = std::dynamic_pointer_cast<Measurement>(candidate)) {
                            if (measurement->deviceId() != changedSource->deviceId())
                                continue;
                            if (measurement->dataChanel() != changedSource->dataChanel() &&
                                measurement->referenceChanel() != changedSource->dataChanel())
                                continue;
                            if (measurement->uuid() == changedSource->uuid())
                                continue;
                            const auto candidateId = measurement->uuid().toString(QUuid::WithoutBraces);
                            if (QUuid(generator->autoShot()->lockedSource()) == QUuid(candidateId)) {
                                error = QObject::tr("The shared input gain affects another source used by generator automation.");
                                return;
                            }
                            if (measurementWorker.sourceMayBeRecording(candidateId)) {
                                error = QObject::tr("The shared input gain affects another source that is recording or whose stop is unconfirmed.");
                                return;
                            }
                        } else if (const auto group = std::dynamic_pointer_cast<Source::Group>(candidate)) {
                            inspectList(group->sourceList());
                            if (!error.isEmpty())
                                return;
                        }
                    }
                };
                inspectList(sourceList.get());
                return error;
            });
        }
    };
    std::function<void(SourceList *)> configureList;
    configureList = [&](SourceList *list) {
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
        QObject::connect(list, &SourceList::postItemAppended, &measurementWorker,
            [&, configureSource](const Shared::Source &item) {
                configureSource(item);
                if (const auto group = std::dynamic_pointer_cast<Source::Group>(item))
                    configureList(group->sourceList());
            });
    };
    configureList(sourceList.get());
    const auto signalRevision = std::make_shared<quint64>(0);
    const auto signalChanged = [signalRevision]() { ++*signalRevision; };
    QObject::connect(generator.get(), &Generator::typeChanged, &measurementWorker, signalChanged);
    QObject::connect(generator.get(), &Generator::gainChanged, &measurementWorker, signalChanged);
    QObject::connect(generator.get(), &Generator::deviceIdChanged, &measurementWorker, signalChanged);
    QObject::connect(generator.get(), &Generator::channelsChanged, &measurementWorker, signalChanged);
    QObject::connect(generator.get(), &Generator::enabledChanged, &measurementWorker, signalChanged);
    QObject::connect(generator.get(), &Generator::evenPolarityChanged, &measurementWorker, signalChanged);
    measurementWorkspace.setInputChannelNamer([audioClient](const QString &deviceName, int channel) {
        for (const auto &device : audioClient->getDeviceList()) {
            const auto channels = device.inputChannels();
            if (device.name() == deviceName && channel < channels.size())
                return channels.at(channel);
        }
        return QString();
    });
    measurementWorkspace.setTestSignalReader([generator, signalRevision]() {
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
    measurementWorkspace.setSourceActivityGuard([&measurementWorker, generator](const QString &id, QString &error) {
        if (QUuid(generator->autoShot()->lockedSource()) == QUuid(id)) {
            error = QObject::tr("Stop generator automation before calibrating this source.");
            return false;
        }
        if (measurementWorker.sourceMayBeRecording(id)) {
            error = QObject::tr("This source has an active or unconfirmed capture. Stop it before fitting a calibrator or moving the microphone.");
            return false;
        }
        return true;
    });
    measurementWorkspace.setSourceSnapshotReader(
        [sourceList](const QString &id, QJsonObject &snapshot, QString &error) {
            const auto source = std::dynamic_pointer_cast<Measurement>(sourceList->getByUUid(QUuid(id)));
            if (!source) {
                error = QObject::tr("The configured Measurement source is unavailable.");
                return false;
            }
            snapshot = source->toJSON();
            return true;
        });
    measurementWorkspace.setSourceRebindResolver(
        [sourceList](const QJsonObject &previous, QString &id, QJsonObject &snapshot, QString &error) {
            // A point keeps its documented equipment when the analysis source is
            // recreated. Match the replacement by device name, which survives a
            // delete and re-add, and prefer an active source.
            const auto deviceName = previous.value("deviceName").toString();
            if (deviceName.isEmpty()) {
                error = QObject::tr("The point has no documented device to match.");
                return false;
            }
            std::shared_ptr<Measurement> fallback;
            for (const auto &item : sourceList->items()) {
                const auto source = std::dynamic_pointer_cast<Measurement>(item);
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
                error = QObject::tr("No Measurement source uses the documented device.");
                return false;
            }
            id = fallback->uuid().toString(QUuid::WithoutBraces);
            snapshot = fallback->toJSON();
            return true;
        });
    measurementWorkspace.setLocationAdjuster(
        [sourceList](const QString &id, const QJsonObject &expected, const QJsonObject &location,
                     QJsonObject &updated, QString &error) {
            const auto source = std::dynamic_pointer_cast<Measurement>(sourceList->getByUUid(QUuid(id)));
            if (!source || source->toJSON() != expected) {
                error = QObject::tr("The source changed. Repeat preparation and the location comparison.");
                return false;
            }
            if (!source->applyLocationCorrection(location.toVariantMap())) {
                error = source->configurationError();
                return false;
            }
            updated = source->toJSON();
            return true;
        });
    measurementWorkspace.setSessionDeletionGuard([&measurementWorker, &measurementWorkspace, &eventAudioPlayer](
        const QStringList &ids, QString &error) {
        if (eventAudioPlayer.usesSession(ids)) {
            eventAudioPlayer.stop();
            if (eventAudioPlayer.busy()) {
                error = QObject::tr("Wait for event-audio review to finish closing before deleting this measurement.");
                return false;
            }
        }
        const auto sessions = measurementWorkspace.sessions();
        for (const auto &id : ids) {
            const auto snapshot = measurementWorker.recordingFor(id);
            const auto state = snapshot.value("state").toString();
            bool requested = false;
            for (const auto &value : sessions)
                requested |= value.toMap().value("id").toString() == id &&
                    value.toMap().value("state").toString() == "recording-requested";
            const bool associatedCheck = id != ids.first();
            if (associatedCheck && measurementWorker.recordingMayBeActive() &&
                (snapshot.isEmpty() || !snapshot.value("fresh").toBool())) {
                measurementWorker.observeRecording(id, "session-deletion");
                error = QObject::tr("The associated check's capture status is being verified. Try deleting again once its stop is confirmed.");
                return false;
            }
            measurementWorker.releaseRecording(id, "session-deletion");
            if (state == "recording" || state == "starting" || state == "persistence-error" ||
                !snapshot.value("pendingCommand").toString().isEmpty() ||
                (associatedCheck && measurementWorker.connectionState() != "ready") ||
                (requested && (snapshot.isEmpty() || !snapshot.value("fresh").toBool() ||
                    (state != "stopped" && state != "incomplete" && state != "failed"))) ||
                (measurementWorker.connectionState() != "ready" && measurementWorker.recordingMayBeActive())) {
                error = QObject::tr("Active or unconfirmed recordings cannot be deleted. Reconnect and confirm that this capture stopped.");
                return false;
            }
        }
        return true;
    });
#ifndef Q_OS_IOS
    if (QFileInfo::exists(soundlevel::WorkerServer::keyPath(workerDirectory)))
        measurementWorker.connectToWorker(false);
#endif

    auto client = remote::Client(settings.getGroup("apiClient"));
    client.setSourceList(sourceList);
    const auto remoteData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!remoteData.isEmpty())
        client.loadSavedHosts(QDir(remoteData).filePath("remote"));
    auto server = remote::Server(generator);
    server.setSourceList(sourceList);
    server.setMeasurementServices(&measurementWorkspace, &measurementWorker);

    QQmlApplicationEngine engine;

    qmlservices::provide(&settings);
    qmlservices::provide(&appearence);
    qmlservices::provide(sourceList.get());
    qmlservices::provide(generator.get());
    qmlservices::provide(t);
    qmlservices::provide(&measurementWorkspace);
    qmlservices::provide(&measurementWorker);
    qmlservices::provide(&eventAudioPlayer);
    qmlservices::provide(&autoSaver);
    qmlservices::provide(&server);
    qmlservices::provide(&client);

    engine.loadFromModule("OpenForkMeasure.App", "Main");

    if (engine.rootObjects().isEmpty())
        return -1;

    if (qEnvironmentVariableIsSet("OPENFORKMEASURE_PROFILE_STARTUP")) {
        qInfo() << "Startup QML loaded:" << startupTimer.elapsed() << "ms";
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
            QObject::connect(window, &QQuickWindow::frameSwapped, window, [startupTimer]() {
                qInfo() << "Startup first frame:" << startupTimer.elapsed() << "ms";
            }, Qt::SingleShotConnection);
        }
    }

    return QApplication::exec();
}
