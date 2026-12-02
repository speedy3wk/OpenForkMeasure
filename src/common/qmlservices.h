/**
 *  OpenForkMeasure
 *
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
#ifndef QMLSERVICES_H
#define QMLSERVICES_H

#include <QJSEngine>
#include <QPointer>
#include <QtQml/qqmlregistration.h>
#include "common/appearance.h"
#include "common/autosaver.h"
#include "common/settings.h"
#include "common/formatter.h"
#include "generator/generator.h"
#include "audio/eventaudioplayer.h"
#include "worker/workerclient.h"
#include "workspace/workspace.h"
#include "control/commands.h"
#include "remote/remoteclient.h"
#include "remote/server.h"
#include "source/sourcelist.h"
#include "model/targettrace.h"

class QQmlEngine;

// Application services owned by the host and exposed to QML as typed singletons.
// Each QML engine resolves the instance provided before the singleton is first used.
namespace qmlservices
{

template <typename T> class Instance
{
public:
    static void set(T* instance) { s_instance = instance; }
    static T* create(QJSEngine* engine)
    {
        T* instance = s_instance.data();
        if (instance) {
            Q_ASSERT(engine->thread() == instance->thread());
            QJSEngine::setObjectOwnership(instance, QJSEngine::CppOwnership);
        }
        return instance;
    }
private:
    static inline QPointer<T> s_instance;
};

template <typename T> void provide(T* instance)
{
    Instance<T>::set(instance);
}

} // namespace qmlservices

struct ApplicationSettingsSingleton {
    Q_GADGET
    QML_FOREIGN(Settings)
    QML_SINGLETON
    QML_NAMED_ELEMENT(ApplicationSettings)

public:
    static Settings* create(QQmlEngine*, QJSEngine* engine) { return qmlservices::Instance<Settings>::create(engine); }
};

struct FormatterSingleton {
    Q_GADGET
    QML_FOREIGN(Formatter)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Formatter)

public:
    static Formatter* create(QQmlEngine*, QJSEngine* engine)
    {
        static Formatter formatter;
        Q_ASSERT(engine->thread() == formatter.thread());
        QJSEngine::setObjectOwnership(&formatter, QJSEngine::CppOwnership);
        return &formatter;
    }
};

struct ApplicationAppearanceSingleton {
    Q_GADGET
    QML_FOREIGN(Appearance)
    QML_SINGLETON
    QML_NAMED_ELEMENT(ApplicationAppearance)

public:
    static Appearance* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<Appearance>::create(engine);
    }
};

struct SourcesSingleton {
    Q_GADGET
    QML_FOREIGN(SourceList)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Sources)

public:
    static SourceList* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<SourceList>::create(engine);
    }
};

struct GeneratorModelSingleton {
    Q_GADGET
    QML_FOREIGN(Generator)
    QML_SINGLETON
    QML_NAMED_ELEMENT(GeneratorModel)

public:
    static Generator* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<Generator>::create(engine);
    }
};

struct TargetTraceModelSingleton {
    Q_GADGET
    QML_FOREIGN(TargetTrace)
    QML_SINGLETON
    QML_NAMED_ELEMENT(TargetTraceModel)

public:
    static TargetTrace* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<TargetTrace>::create(engine);
    }
};

struct MeasurementWorkspaceSingleton {
    Q_GADGET
    QML_FOREIGN(workspace::Workspace)
    QML_SINGLETON
    QML_NAMED_ELEMENT(MeasurementWorkspace)

public:
    static workspace::Workspace* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<workspace::Workspace>::create(engine);
    }
};

struct MeasurementWorkerSingleton {
    Q_GADGET
    QML_FOREIGN(worker::WorkerClient)
    QML_SINGLETON
    QML_NAMED_ELEMENT(MeasurementWorker)

public:
    static worker::WorkerClient* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<worker::WorkerClient>::create(engine);
    }
};

struct HostCommandsSingleton {
    Q_GADGET
    QML_FOREIGN(control::Commands)
    QML_SINGLETON
    QML_NAMED_ELEMENT(HostCommands)

public:
    static control::Commands* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<control::Commands>::create(engine);
    }
};

struct EventAudioPlayerSingleton {
    Q_GADGET
    QML_FOREIGN(audio::EventAudioPlayer)
    QML_SINGLETON
    QML_NAMED_ELEMENT(EventAudioPlayer)

public:
    static audio::EventAudioPlayer* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<audio::EventAudioPlayer>::create(engine);
    }
};

struct AutoSaverSingleton {
    Q_GADGET
    QML_FOREIGN(AutoSaver)
    QML_SINGLETON
    QML_NAMED_ELEMENT(AutoSaver)

public:
    static AutoSaver* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<AutoSaver>::create(engine);
    }
};

struct RemoteServerSingleton {
    Q_GADGET
    QML_FOREIGN(remote::Server)
    QML_SINGLETON
    QML_NAMED_ELEMENT(RemoteServer)

public:
    static remote::Server* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<remote::Server>::create(engine);
    }
};

struct RemoteClientSingleton {
    Q_GADGET
    QML_FOREIGN(remote::Client)
    QML_SINGLETON
    QML_NAMED_ELEMENT(RemoteClient)

public:
    static remote::Client* create(QQmlEngine*, QJSEngine* engine)
    {
        return qmlservices::Instance<remote::Client>::create(engine);
    }
};

#endif // QMLSERVICES_H
