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
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QMessageBox>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTextStream>
#include <QtQuick/QQuickView>
#include <cstdio>
#include "app/application.h"
#include "app/commandline.h"
#include "app/instanceguard.h"
#include "app/shutdownsignals.h"
#include "audio/client.h"
#include "audio/devicemodel.h"
#include "audio/eventaudioplayer.h"
#include "chart/meterplot.h"
#include "common/appearance.h"
#include "common/autosaver.h"
#include "common/logger.h"
#include "common/notifier.h"
#include "common/qmlservices.h"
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
#include "worker/workerclient.h"
#include "worker/workerserver.h"
#include "workspace/workspace.h"
#ifdef Q_OS_MACOS
#include "common/macosmenu.h"
#endif

#ifdef GRAPH_METAL
#include "src/chart/metal/seriesnode.h"
#endif

#ifndef APP_GIT_VERSION
#define APP_GIT_VERSION "unknow"
#endif

namespace
{

//! Applies the graphics backend before the QGuiApplication exists.
void configureGraphicsBackend()
{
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
}

void configureApplicationIdentity()
{
    QCoreApplication::setApplicationName("OpenForkMeasure");
    QCoreApplication::setApplicationVersion(APP_GIT_VERSION);
    // No organization name: Qt would nest the data under it, and the app keeps
    // everything in one Application Support/OpenForkMeasure directory.
    QCoreApplication::setOrganizationDomain("github.io");
}

void loadApplicationFonts()
{
    QFontDatabase::addApplicationFont(":/fonts/Roboto/Regular.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Roboto/Bold.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Roboto/BoldItalic.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Roboto/Italic.ttf");
    QFontDatabase::addApplicationFont(":/fonts/osm.ttf");
}

void provideQmlServices(app::Application& services)
{
    qmlservices::provide(services.settings());
    qmlservices::provide(services.appearance());
    qmlservices::provide(services.sourceList());
    qmlservices::provide(services.generator());
    qmlservices::provide(services.targetTrace());
    qmlservices::provide(services.workspace());
    qmlservices::provide(services.commands());
    qmlservices::provide(services.host());
    qmlservices::provide(services.worker());
    qmlservices::provide(services.eventAudioPlayer());
    qmlservices::provide(services.autoSaver());
    qmlservices::provide(services.server());
    qmlservices::provide(services.client());
}

int runHeadless(app::Application& services, const app::Options& options)
{
    // A stopped server (kill, systemd, Ctrl+C) leaves the loop and tears the services down.
    app::ShutdownSignals shutdown;
    QString error;
    if (!services.startRemoteServer(error)) {
        QTextStream(stderr) << "Cannot start the remote server: " << error << '\n';
        return 1;
    }
    if (options.printPairingCode) {
        QTextStream(stdout) << services.pairingCode() << '\n';
        QTextStream(stdout).flush();
    }
    QTextStream(stdout) << "Remote server listening on port " << services.remotePort()
                        << (options.remoteControl ? " (measurement control granted)" : " (read-only)") << '\n';
    QTextStream(stdout).flush();
    const int result = QApplication::exec();
    if (shutdown.receivedSignal() != 0)
        QTextStream(stdout) << "Remote server stopped" << '\n';
    return result;
}

int runWindowed(app::Application& services, const QElapsedTimer& startupTimer)
{
    // kill and Ctrl+C end the event loop like closing the last window.
    app::ShutdownSignals shutdown;
    loadApplicationFonts();

    QQmlApplicationEngine engine;
    provideQmlServices(services);
    engine.loadFromModule("OpenForkMeasure.App", "Main");

    if (engine.rootObjects().isEmpty())
        return -1;

    if (qEnvironmentVariableIsSet("OPENFORKMEASURE_PROFILE_STARTUP")) {
        qInfo() << "Startup QML loaded:" << startupTimer.elapsed() << "ms";
        if (auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst())) {
            QObject::connect(
                window, &QQuickWindow::frameSwapped, window,
                [startupTimer]() { qInfo() << "Startup first frame:" << startupTimer.elapsed() << "ms"; },
                Qt::SingleShotConnection);
        }
    }

    return QApplication::exec();
}

} // namespace

int main(int argc, char* argv[])
{
    // With a Qt that fetches its OpenSSL digests, every hash made while no hasher is alive rebuilds
    // the digest method and the process slows down with each call: hashing the 15000 chunks of a
    // four-hour archive then takes minutes instead of seconds. One hasher kept for the whole
    // process lets all later hashes reuse the fetched method.
    const QCryptographicHash digestAnchor(QCryptographicHash::Sha256);

    // Arguments are read from argv before any application object exists.
    QStringList arguments;
    arguments.reserve(argc);
    for (int i = 0; i < argc; ++i)
        arguments.append(QString::fromLocal8Bit(argv[i]));

    if (app::isMeasurementWorkerInvocation(arguments))
        return worker::runMeasurementWorker(
            argc, argv,
            [](const QString& device, InputDevice* endpoint, const audio::Format& format) {
                const auto client = audio::Client::getInstance();
                const auto localDevice = client->inputDeviceId(device);
                if (localDevice.isEmpty())
                    return static_cast<audio::Stream*>(nullptr);
                if (!client->workerInputSupported(localDevice)) {
                    qWarning(
                        "This audio backend requires shared input/output ownership before worker capture is supported.");
                    return static_cast<audio::Stream*>(nullptr);
                }
                return client->openInput(localDevice, endpoint, format);
            },
            [](const QString& device, int channel) {
                const auto client = audio::Client::getInstance();
                return client->inputGain(client->inputDeviceId(device), channel);
            });

    QElapsedTimer startupTimer;
    startupTimer.start();
    qInstallMessageHandler(logger::messageHandler);

    // Headless, help and version never create a window, so they need neither a
    // display nor the graphics backend.
    const bool windowless = app::isWindowlessInvocation(arguments);
    if (windowless) {
        if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
            qputenv("QT_QPA_PLATFORM", "offscreen");
    } else {
        configureGraphicsBackend();
#ifdef Q_OS_MACOS
        macosmenu::disableSystemFullScreenItem();
#endif
    }

    QApplication app(argc, argv);
    configureApplicationIdentity();

    // Qt consumes its own options (-platform, -style, ...) in the constructor;
    // only the remaining arguments belong to the application parser.
    app::Options options;
    QString parseError, helpText;
    switch (app::parseCommandLine(app.arguments(), options, parseError, helpText)) {
    case app::ParseResult::Help:
        QTextStream(stdout) << helpText << '\n';
        return 0;
    case app::ParseResult::Error:
        QTextStream(stderr) << parseError << "\n\n" << helpText << '\n';
        return 2;
    case app::ParseResult::Run:
        break;
    }

    if (!options.dataDirectory.isEmpty())
        workingfolder::setDataDirectory(options.dataDirectory);

    app::InstanceGuard instanceGuard;
    QString guardError;
    if (!instanceGuard.acquire(guardError)) {
        QTextStream(stderr) << guardError << '\n';
        if (!options.headless)
            QMessageBox::critical(nullptr, QCoreApplication::applicationName(), guardError);
        return 3;
    }

    app::Application services(&app, options);
    if (!services.ready()) {
        QTextStream(stderr) << services.startupError() << '\n';
        return 1;
    }

    return options.headless ? runHeadless(services, options) : runWindowed(services, startupTimer);
}
