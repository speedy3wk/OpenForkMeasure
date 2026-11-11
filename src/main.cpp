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
#include "measurement/eventaudioplayer.h"
#include "measurement/workspace.h"
#include "measurement/worker/workerclient.h"
#include "measurement/worker/workerserver.h"
#include <QFileInfo>
#include "measurement/worker/remoteinput.h"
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
#include "filesystem/dialog.h"
#include "remote/server.h"
#include "remote/remoteclient.h"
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
    auto notifier = Notifier::getInstance();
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
                     QJsonObject &updated, QString &error) {
            const auto source = std::dynamic_pointer_cast<Measurement>(sourceList->getByUUid(QUuid(sourceId)));
            if (!source || source->toJSON() != expected) {
                error = QObject::tr("The existing Measurement changed; repeat the acoustic check with its current settings.");
                return false;
            }
            source->setGain(gain);
            if (!source->configurationError().isEmpty()) {
                error = source->configurationError();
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
    const auto configureSource = [&measurementWorker, generator](const Shared::Source &item) {
        if (const auto source = std::dynamic_pointer_cast<Measurement>(item)) {
            const auto id = source->uuid().toString(QUuid::WithoutBraces);
            source->setConfigurationGuard([&measurementWorker, generator, id]() {
                if (QUuid(generator->autoShot()->lockedSource()) == QUuid(id))
                    return QObject::tr("Stop generator automation before changing this source's calibration.");
                return measurementWorker.sourceMayBeRecording(id) ?
                    QObject::tr("This source is recording or its stop is unconfirmed. Stop it before changing calibration or location correction.") :
                    QString();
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

    qmlRegisterType<audio::DeviceModel>("Audio", 1, 0, "DeviceModel");
    qmlRegisterType<Chart::VariableChart>("OpenForkMeasure", 1, 0, "VariableChart");
    qmlRegisterType<Chart::PianoKeyboard>("OpenForkMeasure", 1, 0, "PianoKeyboard");
    qmlRegisterType<Chart::ViewLayout>("OpenForkMeasure", 1, 0, "AnalysisViewLayout");
    qmlRegisterUncreatableMetaObject(Filter::staticMetaObject, "Measurement", 1, 0, "FilterFrequency",
                                     "Error: only enums");
    qmlRegisterType<Measurement>("Measurement", 1, 0, "Measurement");
    qmlRegisterType<Union>("OpenForkMeasure", 1, 0, "UnionSource");
    qmlRegisterType<Stored>("Stored", 1, 0, "Stored");
    qmlRegisterType<StandardLine>("StandardLine", 1, 0, "StandardLine");
    qmlRegisterType<SourceModel>("SourceModel", 1, 0, "SourceModel");
    qmlRegisterUncreatableType<SourceList>("SourceModel", 1, 0, "SourceList",
                                           QStringLiteral("SourceList should not be created in QML"));
    qmlRegisterUncreatableType<Shared::Source>("OpenForkMeasure", 1, 0, "sourceShared",
                                               QStringLiteral("sourceShared should not be created in QML"));
    qmlRegisterType<Settings>("Settings", 1, 0, "Settings");
    qmlRegisterType<Appearance>("OpenForkMeasure", 1, 0, "Appearance");
    qmlRegisterType<Notifier>("OpenForkMeasure", 1, 0, "Notifier");
    qmlRegisterType<Chart::MeterPlot>("OpenForkMeasure", 1, 0, "MeterPlot");
    qmlRegisterType<Source::Group>("OpenForkMeasure", 1, 0, "SourceGroup");
#ifdef Q_OS_IOS
    //replace for QQuickControls2 FileDialog:
    qmlRegisterUncreatableMetaObject(filesystem::staticMetaObject, "OpenForkMeasure", 1, 0, "Filesystem",
                                     "Access to enums & flags only");
    qmlRegisterType<filesystem::Dialog>("OpenForkMeasure", 1, 0, "FileDialog");
#endif
    QQmlApplicationEngine engine;

    engine.rootContext()->setContextProperty("appVersion", QString(APP_GIT_VERSION));
    engine.rootContext()->setContextProperty("applicationSettings", &settings);
    engine.rootContext()->setContextProperty("applicationAppearance", &appearence);
    engine.rootContext()->setContextProperty("sourceList", sourceList.get());
    engine.rootContext()->setContextProperty("generatorModel", generator.get());
    engine.rootContext()->setContextProperty("targetTraceModel", t);
    engine.rootContext()->setContextProperty("notifier", notifier);
    engine.rootContext()->setContextProperty("measurementWorkspace", &measurementWorkspace);
    engine.rootContext()->setContextProperty("measurementWorker", &measurementWorker);
    engine.rootContext()->setContextProperty("eventAudioPlayer", &eventAudioPlayer);

    engine.rootContext()->setContextProperty("autoSaver", &autoSaver);

    engine.rootContext()->setContextProperty("remoteServer", &server);
    engine.rootContext()->setContextProperty("remoteClient", &client);
    engine.load(QUrl(QStringLiteral("qrc:/main.qml")));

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
