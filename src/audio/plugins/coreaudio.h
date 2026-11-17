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
#include <map>
#include <mutex>
#include <set>
#include <tuple>
#include <vector>

namespace audio {

class CoreaudioPlugin : public Plugin
{
    Q_OBJECT

public:
    CoreaudioPlugin();
    ~CoreaudioPlugin() override;

    QString name() const override;
    DeviceInfo::List getDeviceInfoList() const override;
    DeviceInfo::Id defaultDeviceId(const Direction &mode) const override;
    QString deviceKey(const DeviceInfo::Id &id) const override;

    Format deviceFormat(const DeviceInfo::Id &id, const Direction &mode) const override;
    Stream *open(const DeviceInfo::Id &id, const Direction &mode, const Format &format, QIODevice *endpoint) override;
    InputGainInfo inputGainInfo(const DeviceInfo::Id &id, int channel) const override;
    QList<InputGainInfo> inputGainInfos(const DeviceInfo::Id &id, int channel) const override;
    bool setInputGain(const DeviceInfo::Id &id, int channel, double valueDb, QString &error) override;

signals:
    void stopStreams(QPrivateSignal);

private:
    unsigned int getDeviceDefaultSampleRate(const int &deviceID) const;
    unsigned int getDeviceChannelCount(const int &deviceID, const Direction &direction) const;
    QStringList getDeviceChannelNames(const int &deviceID, const Direction &direction) const;
    bool watchDeviceProperty(AudioObjectID device, const AudioObjectPropertyAddress &address) const;
    void removeDeviceListenersLocked(AudioObjectID device) const;
    void reconcileDeviceListeners(const std::vector<AudioObjectID> &devices) const;

    using ListenerKey = std::tuple<AudioObjectID, AudioObjectPropertySelector, AudioObjectPropertyScope,
                                   AudioObjectPropertyElement>;
    // Per-device listeners are pruned on removal/reuse and at plugin destruction.
    mutable std::mutex m_listenerMutex;
    mutable std::set<ListenerKey> m_listeners;
    mutable std::map<AudioObjectID, QString> m_listenerDeviceUids;
};

} // namespace audio

#endif // AUDIO_MACOS_H
