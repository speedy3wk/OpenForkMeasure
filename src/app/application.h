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
#ifndef APP_APPLICATION_H
#define APP_APPLICATION_H

#include <QObject>
#include <QString>
#include <QTimer>
#include <memory>

class QGuiApplication;
class Settings;
class Appearance;
class ShortcutRegistry;
class SourceList;
class Generator;
class TargetTrace;
class AutoSaver;

namespace Shared
{
class Source;
}
namespace audio
{
class Client;
}
namespace workspace
{
class Workspace;
}
namespace control
{
class Commands;
class Host;
}
namespace worker
{
class WorkerClient;
}
namespace audio
{
class EventAudioPlayer;
}
namespace remote
{
class Server;
class Client;
}

namespace app
{

//! Command-line configuration shared by the windowed and the headless entry point.
struct Options {
    bool headless = false;
    bool remoteControl = false;
    bool remoteGenerator = false;
    bool printPairingCode = false;
    //! 0 keeps the configured or default port.
    int remotePort = 0;
    QString dataDirectory;
};

//! Owns every application service and the wiring between them. The windowed
//! entry point adds QML on top; the headless entry point only starts the server.
class Application : public QObject
{
    Q_OBJECT

public:
    Application(QGuiApplication* app, const Options& options, QObject* parent = nullptr);
    ~Application() override;

    //! False when a service could not be wired; startupError() explains why.
    bool ready() const { return m_startupError.isEmpty(); }
    QString startupError() const { return m_startupError; }

    bool startRemoteServer(QString& error);
    QString pairingCode() const;
    int remotePort() const;

    Settings* settings() const { return m_settings; }
    Appearance* appearance() const { return m_appearance; }
    ShortcutRegistry* shortcuts() const { return m_shortcuts; }
    SourceList* sourceList() const { return m_sourceList.get(); }
    Generator* generator() const { return m_generator.get(); }
    TargetTrace* targetTrace() const { return m_targetTrace; }
    workspace::Workspace* workspace() const { return m_workspace; }
    control::Commands* commands() const { return m_commands; }
    control::Host* host() const { return m_host; }
    worker::WorkerClient* worker() const { return m_worker; }
    audio::EventAudioPlayer* eventAudioPlayer() const { return m_eventAudioPlayer; }
    AutoSaver* autoSaver() const { return m_autoSaver; }
    remote::Server* server() const { return m_server; }
    remote::Client* client() const { return m_client; }

private:
    void wireServices();
    void wireWorkspaceResolvers();
    void wireInputSourceResolvers();
    void wireRecordingPositionReader();
    void wireCheckGuards();
    void wireSourceAccessors();
    void wireMeasurementDeletionGuard();
    void wireSourceConfiguration();
    void configureSourceList(SourceList* list);
    void configureSource(const Shared::Source& item);
    void wireGeneratorSignals();

    QGuiApplication* m_app;
    Options m_options;
    QString m_startupError;

    Settings* m_settings = nullptr;
    Appearance* m_appearance = nullptr;
    ShortcutRegistry* m_shortcuts = nullptr;
    std::shared_ptr<SourceList> m_sourceList;
    std::shared_ptr<Generator> m_generator;
    TargetTrace* m_targetTrace = nullptr;
    workspace::Workspace* m_workspace = nullptr;
    control::Commands* m_commands = nullptr;
    control::Host* m_host = nullptr;
    worker::WorkerClient* m_worker = nullptr;
    audio::EventAudioPlayer* m_eventAudioPlayer = nullptr;
    AutoSaver* m_autoSaver = nullptr;
    remote::Server* m_server = nullptr;
    remote::Client* m_client = nullptr;

    QString m_workerDirectory;
    QTimer m_calibrationRefresh;
};

} // namespace app

#endif // APP_APPLICATION_H
