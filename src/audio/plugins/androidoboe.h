#pragma once

#include "../plugin.h"

#include <QJniObject>
#include <QMap>
#include <mutex>

namespace audio
{

class AndroidOboePlugin final : public Plugin
{
    Q_OBJECT

public:
    AndroidOboePlugin();
    ~AndroidOboePlugin() override;

    QString name() const override;
    DeviceInfo::List getDeviceInfoList() const override;
    DeviceInfo::Id defaultDeviceId(const Direction& mode) const override;
    Format deviceFormat(const DeviceInfo::Id& id, const Direction& mode) const override;
    Stream* open(const DeviceInfo::Id& id, const Direction& mode, const Format& format, QIODevice* endpoint) override;

signals:
    void stopStreams(QPrivateSignal);

private:
    void shutdownAndroid();

    QJniObject m_android;
    mutable std::mutex m_listMutex;
    mutable DeviceInfo::List m_list;
    mutable QMap<Direction, DeviceInfo::Id> m_default;
};

} // namespace audio
