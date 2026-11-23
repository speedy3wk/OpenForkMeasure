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

#ifndef DATA_H
#define DATA_H

#include <mutex>
#include <unordered_map>
#include <vector>

#include "abstract/levelsdata.h"
#include "math/complex.h"
#include "math/leq.h"

namespace Abstract {

struct Data {

    explicit Data();
    virtual ~Data();

    struct FTData {
        float   frequency   = 0;
        float   module      = 0;
        float   magnitude   = 0;
        Complex phase       = 0;
        float   coherence   = 0;
        float   peakSquared = 0;
        float   meanSquared = NAN;
    };

    struct TimeData {
        float   time  = 0; //ms
        Complex value = 0;
    };


    void            lock();
    void            unlock();

    unsigned int    frequencyDomainSize() const noexcept;
    void            setFrequencyDomainSize(unsigned int size);
    float           frequency(   unsigned int i) const noexcept;
    virtual float   module(      unsigned int i) const noexcept;
    virtual float   magnitude(   unsigned int i) const noexcept;
    virtual float   magnitudeRaw(unsigned int i) const noexcept;
    virtual Complex phase(       unsigned int i) const noexcept;
    virtual float   coherence(   unsigned int i) const noexcept;
    virtual float   peakSquared( unsigned int i) const noexcept;
    virtual float   meanSquared( unsigned int i) const noexcept;
    virtual float   crestFactor( unsigned int i) const noexcept;

    unsigned int    timeDomainSize() const noexcept;
    void            setTimeDomainSize(unsigned int size);
    virtual float   impulseTime( unsigned int i) const noexcept;
    virtual float   impulseValue(unsigned int i) const noexcept;

    virtual float   level(const Weighting::Curve curve = Weighting::Z, const Meter::Time time = Meter::Fast) const;
    virtual float   peak( const Weighting::Curve curve = Weighting::Z, const Meter::Time time = Meter::Fast) const;
    virtual float   referenceLevel() const;
    virtual float   sampleLeq(Weighting::Curve curve, const QString &time) const;
    virtual math::Leq::LiveValue liveLeq(Weighting::Curve curve, const QString &time) const;
    //! Clock-aligned Leq window of the given length; only live sources provide it.
    virtual math::Leq::LiveValue liveLeqWindow(Weighting::Curve curve, unsigned int minutes) const;
    //! Recording time a History cursor selects the time-weighted level at; NaN when the source shows
    //! the whole recording or has no value there.
    virtual double cursorLevelSeconds(Weighting::Curve curve) const;
    //! time selects Fast/Slow for Maximum; minutes the window for LeqMaximum/RasterMaximum.
    virtual StatisticReading levelStatistic(LevelStatistic statistic, Weighting::Curve curve,
                                            Meter::Time time, unsigned int minutes) const;
    //! Restarts maxima and totals; false when the source cannot do so.
    virtual bool resetLevelStatistics();
    virtual bool canResetLevelStatistics() const;
    static QString statisticKey(LevelStatistic statistic, Meter::Time time, unsigned int minutes);

    void            copyTo(Data &dist) const;
    void            setFrequencyDomainData(std::vector<FTData> &&data);
    void            setTimeDomainData(std::vector<TimeData> &&data);

protected:
    std::vector<FTData>     m_ftdata;
    std::vector<TimeData>   m_impulseData;
    LevelsData              m_levelsData;

    mutable std::mutex      m_dataMutex;
};

}
#endif // DATA_H
