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
#ifndef AUDIO_WINAUDIO_H
#define AUDIO_WINAUDIO_H

#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <map>
#include <mutex>
#include "../plugin.h"

namespace audio
{

class WasapiNotificationClient;
class WasapiVolumeCallback;

// Balances CoInitializeEx on the current thread. A thread already initialised in the
// other apartment model (RPC_E_CHANGED_MODE) can still use COM and is left untouched.
class ComScope
{
public:
    explicit ComScope(DWORD model);
    ~ComScope();
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

    bool usable() const { return m_usable; }

private:
    bool m_uninitialize = false;
    bool m_usable = false;
};

class WasapiPlugin : public audio::Plugin
{
    Q_OBJECT

public:
    WasapiPlugin();
    ~WasapiPlugin() override;

    QString name() const override;
    DeviceInfo::List getDeviceInfoList() const override;
    DeviceInfo::Id defaultDeviceId(const Direction& mode) const override;

    Format deviceFormat(const DeviceInfo::Id& id, const Direction& mode) const override;
    Stream* open(const DeviceInfo::Id& id, const Direction& mode, const Format& format, QIODevice* endpoint) override;
    QJsonObject inputGain(const DeviceInfo::Id& id, int channel) const override;
    InputGainControl inputGainControl(const DeviceInfo::Id& id, int channel) const override;
    bool setInputGain(const DeviceInfo::Id& id, int channel, double value) override;

signals:
    void stopStreams(QPrivateSignal);

private:
    ComScope m_com;
    IMMDeviceEnumerator* m_enumerator = nullptr;
    WasapiNotificationClient* m_notifications = nullptr;
    // Endpoint volumes stay registered for change notifications until the plugin is destroyed.
    mutable std::mutex m_volumeMutex;
    mutable std::map<QString, IAudioEndpointVolume*> m_volumes;
    mutable WasapiVolumeCallback* m_volumeCallback = nullptr;
};

} // namespace audio

#endif // AUDIO_WINAUDIO_H
