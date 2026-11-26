/**
 *  OSM
 *  Copyright (C) 2025  Pavel Smokotnin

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

#ifndef ABSTRACT_SOURCE_H
#define ABSTRACT_SOURCE_H

#include <atomic>

#include <QObject>
#include <QColor>
#include <QJsonObject>
#include <QUuid>
#include <limits>

#include "abstract/data.h"
#include "math/energyinterval.h"
#include "math/locationcorrection.h"
#include "shared/source_shared.h"

class SourceList;

namespace Abstract {

class Source : public QObject, public Data
{
    Q_OBJECT
    QML_NAMED_ELEMENT(AbstractSource)
    QML_UNCREATABLE("Sources are created by the source list")

    Q_PROPERTY(QString  name       READ name       WRITE setName       NOTIFY nameChanged)
    Q_PROPERTY(QColor   color      READ color      WRITE setColor      NOTIFY colorChanged FINAL)
    Q_PROPERTY(bool     active     READ active     WRITE setActive     NOTIFY activeChanged)
    Q_PROPERTY(unsigned sampleRate READ sampleRate WRITE setSampleRate NOTIFY sampleRateChanged)

    Q_PROPERTY(QUuid    uuid       READ uuid       CONSTANT)
    Q_PROPERTY(bool     cloneable  READ cloneable  CONSTANT)

public:
    explicit         Source(QObject *parent = nullptr);
    virtual         ~Source();

    virtual             Shared::Source      clone() const = 0;
    virtual Q_INVOKABLE Shared::Source      store();
    virtual             void                destroy(); //!< Emits beforeDestroy and disconnects every signal of the source.
    virtual             QJsonObject         toJSON() const noexcept;
    virtual             void                fromJSON(QJsonObject data, const SourceList * = nullptr) noexcept;
    virtual             QJsonObject         levels();
    virtual             void                setLevels(const QJsonObject &data);
    virtual std::shared_ptr<const math::EnergyTimeline> timelineSnapshot() const;
    //! IANA id of the zone the timeline's clock times belong to; empty selects this computer's zone.
    virtual QByteArray timelineTimeZoneId() const;
    //! Whether the timeline is the display history of a live input rather than a recording.
    virtual bool liveInputTimeline() const;
    //! Calls f(statistic, time, minutes) for every level statistic a source can report.
    template <typename F> static void forEachStatistic(F &&f)
    {
        for (const auto time : Meter::allTimes)
            f(LevelStatistic::Maximum, time, 0u);
        f(LevelStatistic::SampledPeak, Meter::Fast, 0u);
        f(LevelStatistic::InterpolatedPeak, Meter::Fast, 0u);
        f(LevelStatistic::Leq, Meter::Fast, 0u);
        for (const auto minutes : math::Leq::supportedWindowMinutes) {
            f(LevelStatistic::LeqMaximum, Meter::Fast, minutes);
            f(LevelStatistic::RasterMaximum, Meter::Fast, minutes);
        }
    }
    //! Per-curve correction in dB. Read from the render thread, so it stays atomic.
    float splCorrection(Weighting::Curve curve) const;
    math::Leq::LiveValue currentLeq(Weighting::Curve curve, const QString &time,
                                   const math::Leq &snapshots) const;


    QString          name() const;
    void             setName(const QString &newName);

    QColor           color() const;
    void             setColor(const QColor &newColor);
    Q_INVOKABLE bool isColorValid();

    QUuid            uuid() const;
    void             setUuid(const QUuid &newUuid);

    unsigned int     sampleRate() const;
    void             setSampleRate(unsigned int newSampleRate);

    bool             active() const;
    virtual void     setActive(bool newActive);

    virtual bool     cloneable() const;

public slots:
    void    setGlobalColor(int globalValue);

signals:
    void    readyRead();
    void    activeChanged();
    void    nameChanged(QString);
    void    colorChanged(QColor);
    void    sampleRateChanged(unsigned int);
    void    beforeDestroy(Source *);   //!< Emitted by destroy() so that users drop their reference first.
    void    splCorrectionChanged();

protected:
    void setSplCorrections(const math::LocationCorrection &correction);
    //! Marks the correction unusable, so levels read as unavailable instead of uncorrected.
    void setSplCorrectionsUnavailable();
    bool setSampleRateWithoutNotification(unsigned int newSampleRate);
    bool setActiveWithoutNotification(bool newActive);

private:
    //! The measured transfer, kept for serialization and re-derivation.
    math::LocationCorrection m_locationCorrection;
    //! Derived per-curve corrections; the render thread reads these without a lock.
    std::array<std::atomic<float>, 5> m_splCorrection{};
    QString                 m_name;
    QColor                  m_color;
    QUuid                   m_uuid;
    std::atomic<unsigned>   m_sampleRate;
    std::atomic<bool>       m_active;
    bool                    m_cloneable;
};

} // namespace Abstract

#endif // ABSTRACT_SOURCE_H
