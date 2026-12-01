/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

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
#ifndef METER_H
#define METER_H

#include <queue>
#include <deque>
#include <cstdint>
#include <map>
#include <vector>
#include <QVariant>
#include "container/circular.h"
#include "weighting.h"
class Meter
{
    Q_GADGET
public:
    enum Time {
        Fast = 0,
        Slow = 1
    };
    enum Response {
        RollingWindow = 0,
        Exponential = 1
    };
    Q_ENUM(Response)
    typedef double data_t;

    Meter(unsigned long size = DEFAULT_SIZE);
    Meter(Weighting w, Time time, Response response = RollingWindow);
    static const unsigned long DEFAULT_SIZE = 100;
    static constexpr double fastTimeConstantSeconds = 0.125;
    static constexpr double slowTimeConstantSeconds = 1.0;

    void  add(const data_t &data) noexcept;
    float filterSample(float data) noexcept;
    void addWeighted(const data_t &data) noexcept;
    data_t value() const noexcept;   //! mean squared value
    data_t dB() const noexcept;
    data_t peakSquared() const noexcept;
    data_t peakdB() const noexcept;
    data_t maximumSquared() const noexcept; // Exponential response maximum, not sampled peak.
    bool valid() const noexcept;
    void invalidate() noexcept;
    void  reset() noexcept;
    void  resetMaximum() noexcept { m_maximum = 0.0; }
    //! Linear calibration change: state becomes what amplitudeFactor-scaled input would have produced.
    void rescale(double amplitudeFactor) noexcept;

    void setSampleRate(unsigned int sampleRate);
    Response response() const noexcept;
    void setResponse(Response response);
    static constexpr Time allTimes[] = {Fast, Slow};

    static QStringList availableTimes();
    static QString timeName(Time time);
    static Time timeByName(QString name);

private:
    void updatePeak(data_t square) noexcept;
    Container::Circular<data_t> m_data;
    Weighting m_weighting;
    Time m_time;
    unsigned long m_size;
    data_t m_integrator, m_peak;
    Response m_response = RollingWindow;
    double m_exponentialGain = 0.0;
    double m_maximum = 0.0;
    std::deque<std::pair<std::uint64_t, data_t>> m_recentPeaks;
    std::uint64_t m_peakSamples = 0;
    unsigned long m_peakWindowSamples = DEFAULT_SIZE;
    bool m_valid = true;

    static const std::map<Time, QString> m_timeMap;
};

#endif // METER_H
