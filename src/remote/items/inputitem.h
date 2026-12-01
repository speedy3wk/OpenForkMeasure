/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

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
#ifndef REMOTE_INPUTITEM_H
#define REMOTE_INPUTITEM_H

#include <mutex>
#include <item.h>
#include "meta/metainput.h"

namespace remote {

class InputItem : public remote::Item, public Meta::Input
{
    Q_OBJECT
    //meta properties
    Q_PROPERTY(bool polarity READ polarity WRITE setPolarity NOTIFY polarityChanged)
    Q_PROPERTY(float gain READ gain WRITE setGain NOTIFY gainChanged)
    Q_PROPERTY(float offset READ offset WRITE setOffset NOTIFY offsetChanged)
    Q_PROPERTY(int dataChanel READ dataChanel WRITE setDataChanel NOTIFY dataChanelChanged)
    Q_PROPERTY(int referenceChanel READ referenceChanel WRITE setReferenceChanel NOTIFY
               referenceChanelChanged)
    Q_PROPERTY(int delay READ delay WRITE setDelay NOTIFY delayChanged)
    Q_PROPERTY(int average READ average WRITE setAverage NOTIFY averageChanged)
    Q_PROPERTY(Meta::Input::Mode mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(Meta::Input::AverageType averageType READ averageType WRITE setAverageType NOTIFY averageTypeChanged)
    Q_PROPERTY(Meter::Response levelResponse READ levelResponse WRITE setLevelResponse NOTIFY levelResponseChanged)
    Q_PROPERTY(Filter::Frequency filtersFrequency READ filtersFrequency WRITE setFiltersFrequency NOTIFY
               filtersFrequencyChanged)
    Q_PROPERTY(WindowFunction::Type window READ windowFunctionType WRITE setWindowFunctionType NOTIFY
               windowFunctionTypeChanged)

    //constant meta properties
    Q_PROPERTY(QStringList modes READ getAvailableModes CONSTANT)
    Q_PROPERTY(QStringList inputFilters READ getAvailableInputFilters CONSTANT)
    Q_PROPERTY(QStringList windows READ getAvailableWindowTypes CONSTANT)

    Q_PROPERTY(long estimated READ estimated WRITE setEstimated NOTIFY estimatedChanged)
    Q_PROPERTY(long estimatedDelta READ estimatedDelta WRITE setEstimatedDelta NOTIFY estimatedChanged)

    Q_PROPERTY(Meta::Input::InputFilter inputFilter READ inputFilter WRITE setInputFilter NOTIFY inputFilterChanged)

public:
    InputItem(QObject *parent = nullptr);

    long estimated() const;
    void setEstimated(long estimated);

    long estimatedDelta() const;
    void setEstimatedDelta(long estimatedDelta);
    bool hasEstimatedDelay() const { return m_hasEstimatedDelay; }

    Q_INVOKABLE void resetAverage() noexcept override;
    Q_INVOKABLE Shared::Source store() override;
    Q_INVOKABLE void applyAutoGain(const float reference) override;
    Q_INVOKABLE QJsonObject liveObservation() const
    {
        return QJsonObject::fromVariantMap(m_liveObservation);
    }
    void setLiveObservation(const QVariantMap &snapshot) { m_liveObservation = snapshot; }
    math::Leq::LiveValue liveLeq(Weighting::Curve curve, const QString &time) const override;
    math::Leq::LiveValue liveLeqWindow(Weighting::Curve curve, unsigned int minutes) const override;
    void setLiveLeq(const QJsonObject &values);
    void setLiveLeqWindows(const QJsonObject &values) { m_liveLeqWindows = values; }
    void setTimeline(const QJsonArray &intervals, unsigned int sampleRate = 0);
    std::shared_ptr<const math::EnergyTimeline> timelineSnapshot() const override;
    bool liveInputTimeline() const override { return true; }
    //! The measurement computer's zone, so a remote view shows the host's clock times.
    QByteArray timelineTimeZoneId() const override { return m_timeZoneId; }
    void setTimeZoneId(const QByteArray &id) { m_timeZoneId = id; }

signals:
    void polarityChanged(bool) override;
    void gainChanged(float)  override;
    void offsetChanged(float) override;
    void modeChanged(Meta::Input::Mode)  override;
    void averageChanged(unsigned int)  override;
    void dataChanelChanged(unsigned int)  override;
    void referenceChanelChanged(unsigned int)  override;
    void averageTypeChanged(Meta::Input::AverageType)  override;
    void windowFunctionTypeChanged(WindowFunction::Type)  override;
    void filtersFrequencyChanged(Filter::Frequency) override;
    void delayChanged(int) override;
    void inputFilterChanged(Meta::Input::InputFilter) override;
    void levelResponseChanged(Meter::Response) override;

    void estimatedChanged();

private:
    long m_estimated, m_estimatedDelta;
    bool m_hasEstimatedDelay = false;
    QVariantMap m_liveObservation;
    QJsonObject m_liveLeq;
    QJsonObject m_liveLeqWindows;
    QByteArray m_timeZoneId;
    std::shared_ptr<const math::EnergyTimeline> m_timeline =
        std::make_shared<const math::EnergyTimeline>();
};

} // namespace remote

#endif // REMOTE_INPUTITEM_H
