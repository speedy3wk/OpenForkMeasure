#pragma once

#include <QTemporaryDir>
#include <memory>

#include "common/autosaver.h"
#include "common/qmlservices.h"
#include "common/settings.h"
#include "generator/generator.h"
#include "measurement/eventaudioplayer.h"
#include "measurement/worker/workerclient.h"
#include "measurement/workspace.h"
#include "remote/remoteclient.h"
#include "remote/server.h"
#include "sourcelist.h"
#include "targettrace.h"

class TestQmlServices
{
public:
    TestQmlServices()
        : sources(std::make_shared<SourceList>(nullptr, false)),
          generator(settings.getGroup("generator")),
          targetTrace(settings.getGroup("targettrace")),
          workspace(directory.filePath("workspace.sqlite")),
          worker(directory.filePath("worker"), {}, {}),
          eventAudioPlayer(&workspace, directory.filePath("worker"), {}),
          autoSaver(settings.getGroup("autosaver"), sources),
          remoteClient(settings.getGroup("remoteClient")),
          remoteGenerator(std::make_shared<Generator>(settings.getGroup("remoteGenerator"))),
          remoteServer(remoteGenerator),
          workspaceProxy(&workspace)
    {
        workspace.initialize();
        autoSaver.stop();
        remoteServer.setSourceList(sources);
        remoteServer.setMeasurementServices(&workspace, &worker);
    }

    QTemporaryDir directory;
    Settings settings{"qmlTest/services"};
    std::shared_ptr<SourceList> sources;
    Generator generator;
    TargetTrace targetTrace;
    soundlevel::Workspace workspace;
    soundlevel::WorkerClient worker;
    soundlevel::EventAudioPlayer eventAudioPlayer;
    AutoSaver autoSaver;
    remote::Client remoteClient;
    std::shared_ptr<Generator> remoteGenerator;
    remote::Server remoteServer;
    soundlevel::WorkspaceProxy workspaceProxy;
};

inline void provideTestQmlServices()
{
    static auto *services = new TestQmlServices;
    qmlservices::provide(&services->settings);
    qmlservices::provide(services->sources.get());
    qmlservices::provide(&services->generator);
    qmlservices::provide(&services->targetTrace);
    qmlservices::provide(&services->workspace);
    qmlservices::provide(&services->workspaceProxy);
    qmlservices::provide(&services->worker);
    qmlservices::provide(&services->eventAudioPlayer);
    qmlservices::provide(&services->autoSaver);
    qmlservices::provide(&services->remoteClient);
    qmlservices::provide(&services->remoteServer);
}
