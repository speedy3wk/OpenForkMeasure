#pragma once

#include <QQmlEngine>
#include <QTemporaryDir>
#include <memory>

#include "common/autosaver.h"
#include "common/qmlservices.h"
#include "common/settings.h"
#include "generator/generator.h"
#include "audio/eventaudioplayer.h"
#include "worker/workerclient.h"
#include "workspace/workspace.h"
#include "remote/remoteclient.h"
#include "remote/server.h"
#include "source/sourcelist.h"
#include "model/targettrace.h"
#include "control/commands.h"
#include "control/host.h"

class TestQmlServices
{
public:
    TestQmlServices()
        : sources(std::make_shared<SourceList>(nullptr, false)), generator(settings.getGroup("generator")),
          targetTrace(TargetTrace::getInstance()), workspace(directory.filePath("workspace.sqlite")),
          worker(directory.filePath("worker"), {}, {}), eventAudioPlayer(&workspace, directory.filePath("worker"), {}),
          commands(&workspace, &worker, sources, std::shared_ptr<Generator>(&generator, [](Generator*) {})),
          host(&workspace, &worker, &commands, sources.get()), autoSaver(settings.getGroup("autosaver"), sources),
          remoteClient(settings.getGroup("remoteClient")),
          remoteGenerator(std::make_shared<Generator>(settings.getGroup("remoteGenerator"))),
          remoteServer(remoteGenerator)
    {
        workspace.initialize();
        autoSaver.stop();
        remoteServer.setSourceList(sources);
        remoteServer.setHostCommands(&commands);
        remoteServer.setWorkspaceServices(&workspace, &worker);
    }

    QTemporaryDir directory;
    Settings settings{"qmlTest/services"};
    std::shared_ptr<SourceList> sources;
    Generator generator;
    TargetTrace* targetTrace;
    workspace::Workspace workspace;
    worker::WorkerClient worker;
    audio::EventAudioPlayer eventAudioPlayer;
    control::Commands commands;
    control::Host host;
    AutoSaver autoSaver;
    remote::Client remoteClient;
    std::shared_ptr<Generator> remoteGenerator;
    remote::Server remoteServer;
};

inline TestQmlServices& testQmlServices()
{
    static auto* services = new TestQmlServices;
    return *services;
}

// The worker owns the fixture's commands and host, so they end with the test's worker.
inline control::Commands* provideTestHostCommands(workspace::Workspace* workspace, worker::WorkerClient* worker,
                                                  SourceList* sources)
{
    QObject* owner = worker;
    auto* commands =
        new control::Commands(workspace, worker, std::shared_ptr<SourceList>(sources, [](SourceList*) {}), {}, owner);
    qmlservices::provide(commands);
    qmlservices::provide(new control::Host(workspace, worker, commands, sources, owner));
    return commands;
}

inline control::Commands* provideTestHostCommands(workspace::Workspace* workspace, worker::WorkerClient* worker)
{
    return provideTestHostCommands(workspace, worker, testQmlServices().sources.get());
}

inline void provideTestQmlServices()
{
    auto* services = &testQmlServices();
    qmlservices::provide(&services->settings);
    qmlservices::provide(services->sources.get());
    qmlservices::provide(&services->generator);
    qmlservices::provide(services->targetTrace);
    qmlservices::provide(&services->workspace);
    qmlservices::provide(&services->worker);
    qmlservices::provide(&services->commands);
    qmlservices::provide(&services->host);
    qmlservices::provide(&services->eventAudioPlayer);
    qmlservices::provide(&services->autoSaver);
    qmlservices::provide(&services->remoteClient);
    qmlservices::provide(&services->remoteServer);
}

// Main.qml binds Theme.dark to the appearance setting; tests that load
// components without it set the theme directly.
inline void provideTestTheme(QQmlEngine& engine, bool dark)
{
    auto* theme = engine.singletonInstance<QObject*>("OpenForkMeasure.Design", "Theme");
    if (theme)
        theme->setProperty("dark", dark);
}
