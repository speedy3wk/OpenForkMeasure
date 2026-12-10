/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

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
#ifndef AUDIO_CLIENT_H
#define AUDIO_CLIENT_H

#include <QObject>
#include <QList>
#include <QIODevice>
#include <QSharedPointer>

#include "plugin.h"
#include "inputstreamregistry.h"
#include "outputstreamregistry.h"

class InputDevice;

namespace audio
{

class Plugin;
class Client : public QObject
{
    Q_OBJECT

public:
    static QSharedPointer<Client> getInstance();
    static DeviceInfo::Id defaultInputDeviceId();
    static DeviceInfo::Id defaultOutputDeviceId();

    DeviceInfo::List getDeviceList() const;
    DeviceInfo::Id defaultDeviceId(const Plugin::Direction& mode) const;

    bool isDevicePresent(const DeviceInfo::Id& id) const;
    QString deviceName(const DeviceInfo::Id& id) const;
    DeviceInfo::Id deviceIdByName(const QString& name, const Plugin::Direction direction) const;

    Format deviceOutputFormat(const DeviceInfo::Id& id) const;
    Stream* openOutput(const DeviceInfo::Id& id, QIODevice* source, const Format& format);
    bool eventAudioOutputSupported(const DeviceInfo::Id& id) const;
    QString outputDeviceKey(const DeviceInfo::Id& id) const;

    Format deviceInputFormat(const DeviceInfo::Id& id) const;
    Stream* openInput(const DeviceInfo::Id& id, InputDevice* source, const Format& format);
    Stream* openNativeInput(const DeviceInfo::Id& id, InputDevice* source, const Format& format);
    using InputOpener = std::function<Stream*(const QString&, InputDevice*, const Format&)>;
    bool setInputOpener(const InputOpener& opener);
    bool workerInputSupported(const DeviceInfo::Id& id) const;
    QString inputDeviceKey(const DeviceInfo::Id& id) const;
    DeviceInfo::Id inputDeviceId(const QString& key) const;
    QJsonObject inputGain(const DeviceInfo::Id& id, int channel) const;
    InputGainControl inputGainControl(const DeviceInfo::Id& id, int channel) const;
    bool setInputGain(const DeviceInfo::Id& id, int channel, double value);

private:
    explicit Client();
    void initPlugins();
    void refreshDeviceList();
    QSharedPointer<Plugin> plugin(const QString& name) const;
    QSharedPointer<Plugin> pluginForDevice(const DeviceInfo::Id& id) const;

    static QSharedPointer<Client> m_instance;
    QList<QSharedPointer<Plugin>> m_plugins;
    DeviceInfo::List m_deviceList;
    InputStreamRegistry m_inputs;
    OutputStreamRegistry m_outputs;
    InputOpener m_inputOpener;
    bool m_inputStarted = false;

signals:
    void deviceListChanged();
    void inputGainChanged();
};

} // namespace audio

#endif // AUDIO_CLIENT_H
