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
#include "src/source/measurement.h"

#include "audio/client.h"
#include "audio/devicemodel.h"
#include "common/appearance.h"
#include "common/autosaver.h"
#include "filesystem/dialog.h"
#include "remote/server.h"
#include "remote/remoteclient.h"
#include "chart/meterplot.h"

#ifdef OPENFORKMEASURE_MANUAL_QML_ELEMENTS
#include "common/recentfilesmodel.h"
#include "generator/channelmodel.h"
#include "model/metertablemodel.h"
#include "source/filtersource.h"
#include "source/sourcewindowing.h"
#endif

#ifdef GRAPH_METAL
#include "src/chart/metal/seriesnode.h"
#endif

#ifndef APP_GIT_VERSION
#define APP_GIT_VERSION "unknow"
#endif

int main(int argc, char *argv[])
{
    QElapsedTimer startupTimer;
    startupTimer.start();
    qInstallMessageHandler(logger::messageHandler);

#ifdef GRAPH_METAL
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QQuickWindow::setGraphicsApi(Chart::SeriesNode::chooseRhi());
#else
    QQuickWindow::setSceneGraphBackend(Chart::SeriesNode::chooseRhi());
#endif
#elif defined(GRAPH_OPENGL)
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#else
    QQuickWindow::setSceneGraphBackend(QSGRendererInterface::OpenGL);
#endif
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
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
    audio::Client::getInstance();
    auto generator = std::make_shared<Generator>(settings.getGroup("generator"));
    Shared::SourceList sourceList = std::make_shared<SourceList>();
    AutoSaver autoSaver(settings.getGroup("autosaver"), sourceList);
    auto t = new TargetTrace(settings.getGroup("targettrace"));
    auto notifier = Notifier::getInstance();

    auto client = remote::Client(settings.getGroup("apiClient"));
    client.setSourceList(sourceList);
    auto server = remote::Server(generator);
    server.setSourceList(sourceList);

    qmlRegisterType<audio::DeviceModel>("Audio", 1, 0, "DeviceModel");
    qmlRegisterType<Chart::VariableChart>("OpenForkMeasure", 1, 0, "VariableChart");
    qmlRegisterUncreatableMetaObject(Filter::staticMetaObject, "Measurement", 1, 0, "FilterFrequency",
                                     "Error: only enums");
    qmlRegisterType<Measurement>("Measurement", 1, 0, "Measurement");
    qmlRegisterType<Union>("OpenForkMeasure", 1, 0, "UnionSource");
    qmlRegisterType<Stored>("Stored", 1, 0, "Stored");
    qmlRegisterType<StandardLine>("StandardLine", 1, 0, "StandardLine");
    qmlRegisterType<SourceModel>("SourceModel", 1, 0, "SourceModel");
    qmlRegisterUncreatableType<SourceList>("SourceModel", 1, 0, "SourceList",
                                           QStringLiteral("SourceList should not be created in QML"));
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    qmlRegisterUncreatableType<Shared::Source>("OpenForkMeasure", 1, 0, "sourceShared",
                                               QStringLiteral("sourceShared should not be created in QML"));
#else
    qmlRegisterUncreatableType<Shared::Source>("OpenForkMeasure", 1, 0, "SourceShared",
                                               QStringLiteral("SourceShared should not be created in QML"));
#endif
    qmlRegisterType<Settings>("Settings", 1, 0, "Settings");
    qmlRegisterType<Appearance>("OpenForkMeasure", 1, 0, "Appearance");
    qmlRegisterType<Notifier>("OpenForkMeasure", 1, 0, "Notifier");
    qmlRegisterType<Chart::MeterPlot>("OpenForkMeasure", 1, 0, "MeterPlot");
    qmlRegisterType<Source::Group>("OpenForkMeasure", 1, 0, "SourceGroup");
#ifdef OPENFORKMEASURE_MANUAL_QML_ELEMENTS
    qmlRegisterType<RecentFilesModel>("OpenForkMeasureModule", 1, 0, "RecentFilesModel");
    qmlRegisterType<GeneratorChannelModel>("OpenForkMeasureModule", 1, 0, "GeneratorChannelModel");
    qmlRegisterType<MeterTableModel>("OpenForkMeasureModule", 1, 0, "MeterTableModel");
    qmlRegisterType<FilterSource>("OpenForkMeasureModule", 1, 0, "FilterSource");
    qmlRegisterType<Windowing>("OpenForkMeasureModule", 1, 0, "Windowing");
#endif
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

    engine.rootContext()->setContextProperty("autoSaver", &autoSaver);

    engine.rootContext()->setContextProperty("remoteServer", &server);
    engine.rootContext()->setContextProperty("remoteClient", &client);
    engine.load(QUrl(QStringLiteral("qrc:/main.qml")));

    if (engine.rootObjects().isEmpty())
        return -1;

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (qEnvironmentVariableIsSet("OPENFORKMEASURE_PROFILE_STARTUP")) {
        qInfo() << "Startup QML loaded:" << startupTimer.elapsed() << "ms";
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
            QObject::connect(window, &QQuickWindow::frameSwapped, window, [startupTimer]() {
                qInfo() << "Startup first frame:" << startupTimer.elapsed() << "ms";
            }, Qt::SingleShotConnection);
        }
    }
#endif

    return QApplication::exec();
}
