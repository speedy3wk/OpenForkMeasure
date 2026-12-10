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
#ifndef AUDIO_MACOS_H
#define AUDIO_MACOS_H

#include "../plugin.h"
#include <CoreAudio/AudioHardware.h>
#include <mutex>
#include <set>
#include <tuple>

namespace audio
{

class CoreaudioPlugin : public Plugin
{
    Q_OBJECT

public:
    CoreaudioPlugin();
    ~CoreaudioPlugin() override;

    QString name() const override;
    DeviceInfo::List getDeviceInfoList() const override;
    DeviceInfo::Id defaultDeviceId(const Direction& mode) const override;
    QString deviceKey(const DeviceInfo::Id& id) const override;

    Format deviceFormat(const DeviceInfo::Id& id, const Direction& mode) const override;
    Stream* open(const DeviceInfo::Id& id, const Direction& mode, const Format& format, QIODevice* endpoint) override;
    QJsonObject inputGain(const DeviceInfo::Id& id, int channel) const override;
    InputGainControl inputGainControl(const DeviceInfo::Id& id, int channel) const override;
    bool setInputGain(const DeviceInfo::Id& id, int channel, double value) override;

signals:
    void stopStreams(QPrivateSignal);

private:
    unsigned int getDeviceDefaultSampleRate(const int& deviceID) const;
    unsigned int getDeviceChannelCount(const int& deviceID, const Direction& direction) const;
    QStringList getDeviceChannelNames(const int& deviceID, const Direction& direction) const;
    void watchDeviceProperty(AudioObjectID device, const AudioObjectPropertyAddress& address) const;

    using ListenerKey =
        std::tuple<AudioObjectID, AudioObjectPropertySelector, AudioObjectPropertyScope, AudioObjectPropertyElement>;
    // Per-device change listeners, registered once and removed with the plugin.
    mutable std::mutex m_listenerMutex;
    mutable std::set<ListenerKey> m_listeners;
};

} // namespace audio

#endif // AUDIO_MACOS_H
