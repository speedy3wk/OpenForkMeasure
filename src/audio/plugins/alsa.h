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
#ifndef AUDIO_ALSAPLUGIN_H
#define AUDIO_ALSAPLUGIN_H

#define ALSA_PCM_NEW_HW_PARAMS_API
#define ALSA_PCM_NEW_SW_PARAMS_API
#include <alsa/asoundlib.h>
#undef ALSA_PCM_NEW_HW_PARAMS_API
#undef ALSA_PCM_NEW_SW_PARAMS_API

#include "../plugin.h"
#include <map>
#include <mutex>

class QSocketNotifier;

namespace audio
{
class AlsaPlugin : public Plugin
{
    Q_OBJECT

public:
    AlsaPlugin();
    ~AlsaPlugin() override;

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
    void watchCard(int card) const;

    // Guards only the cached list; never held while waiting for audio threads.
    mutable std::mutex m_listMutex;
    mutable DeviceInfo::List m_list;
    mutable QMap<Direction, DeviceInfo::Id> m_default;

    struct CardWatch {
        snd_ctl_t* ctl = nullptr;
        QSocketNotifier* notifier = nullptr;
    };
    // Control-change subscriptions per card, touched only from the plugin thread.
    mutable std::map<int, CardWatch> m_cardWatches;
};

} // namespace audio

#endif // AUDIO_ALSAPLUGIN_H
