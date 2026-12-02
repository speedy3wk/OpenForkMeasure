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
#include <cmath>
#include "meter.h"
#include <QtGlobal>
#include <QDebug>

Meter::Meter(unsigned long size)
    : m_data(size), m_weighting(Weighting::Z), m_time(Fast), m_size(0), m_integrator(0.f), m_peak(0.f)
{
    m_peakWindowSamples = size;
}

Meter::Meter(Weighting w, Time time, Response response)
    : m_data(DEFAULT_SIZE), m_weighting(w), m_time(time), m_size(0), m_integrator(0.f), m_peak(0.f)
{
    setResponse(response);
}
void Meter::add(const data_t& data) noexcept
{
    addWeighted(filterSample(data));
}

float Meter::filterSample(float data) noexcept
{
    return m_weighting(data);
}

void Meter::addWeighted(const data_t& data) noexcept
{
    if (m_response == Exponential) {
        if (!m_valid)
            return;
        if (!std::isfinite(data)) {
            invalidate();
            return;
        }
        const double square = data * data;
        auto next = std::fma(m_exponentialGain, square - m_integrator, m_integrator);
        if (!std::isfinite(next) || next < 0.0) {
            invalidate();
            return;
        }
        // In the subnormal range the decay step rounds to zero and the integrator
        // would freeze at an arbitrary residue (about -3049 dB SPL at 48 kHz Slow).
        if (next < std::numeric_limits<double>::min())
            next = 0.0;
        m_integrator = next;
        m_maximum = std::max(m_maximum, next);
        updatePeak(square);
        m_size = 1;
        return;
    }
    data_t d = std::pow(data, 2);
    if (std::isnan(d)) {
        d = 0;
    }

    data_t p = m_data.replace(d);
    m_integrator -= p;

    //if (data > m_integrator) then subtruct float summation error from the result
    //to prevent stucking on low values
    data_t s, z, t = 0;
    if (d > m_integrator) {
        s = d + m_integrator;
        z = s - d;
        t = m_integrator - z;
        m_integrator = s;
        m_integrator -= t;
    } else {
        m_integrator += d;
    }

    updatePeak(d);

    if (m_integrator < 0.f)
        m_integrator = 0.f;

    if (m_size < m_data.size()) {
        ++m_size;
    }
}
void Meter::updatePeak(data_t square) noexcept
{
    while (!m_recentPeaks.empty() && m_peakSamples - m_recentPeaks.front().first >= m_peakWindowSamples)
        m_recentPeaks.pop_front();
    while (!m_recentPeaks.empty() && m_recentPeaks.back().second <= square)
        m_recentPeaks.pop_back();
    m_recentPeaks.emplace_back(m_peakSamples++, square);
    m_peak = m_recentPeaks.front().second;
}

Meter::data_t Meter::value() const noexcept
{
    if (m_response == Exponential)
        return valid() ? m_integrator : std::numeric_limits<data_t>::quiet_NaN();
    if (m_size == 0)
        return std::numeric_limits<data_t>::min();

    return m_integrator / m_size;
}
Meter::data_t Meter::dB() const noexcept
{
    // 20log(sqrt(v)) = 10log(v)
    return 10.f * std::log10(value());
}

Meter::data_t Meter::peakSquared() const noexcept
{
    if (m_response == Exponential && !valid())
        return std::numeric_limits<data_t>::quiet_NaN();
    return m_peak;
}

Meter::data_t Meter::peakdB() const noexcept
{
    return 10.f * std::log10(peakSquared());
}

Meter::data_t Meter::maximumSquared() const noexcept
{
    return m_response == Exponential && valid() ? m_maximum : std::numeric_limits<data_t>::quiet_NaN();
}

bool Meter::valid() const noexcept
{
    return m_valid && m_size > 0;
}
void Meter::invalidate() noexcept
{
    m_valid = false;
}

void Meter::reset() noexcept
{
    m_size = 0;
    m_integrator = 0.f;
    m_peak = 0.f;
    m_maximum = 0.0;
    m_recentPeaks.clear();
    m_peakSamples = 0;
    m_valid = true;
    m_data.clear();
    if (m_response == Exponential)
        m_weighting.setSampleRate(m_weighting.sampleRate());
}

void Meter::rescale(double amplitudeFactor) noexcept
{
    const auto energyFactor = amplitudeFactor * amplitudeFactor;
    m_weighting.scaleState(amplitudeFactor);
    m_integrator *= energyFactor;
    m_peak *= energyFactor;
    m_maximum *= energyFactor;
    for (auto& peak : m_recentPeaks)
        peak.second *= energyFactor;
    m_data.scale(energyFactor);
}

void Meter::setSampleRate(unsigned int sampleRate)
{
    if (sampleRate == 0) {
        qWarning() << "Meter requires a positive sample rate.";
        invalidate();
        return;
    }
    m_exponentialGain =
        -std::expm1(-1.0 / (sampleRate * (m_time == Fast ? fastTimeConstantSeconds : slowTimeConstantSeconds)));
    m_peakWindowSamples =
        std::max(1UL, static_cast<unsigned long>(sampleRate *
                                                 (m_time == Fast ? fastTimeConstantSeconds : slowTimeConstantSeconds)));
    if (m_response == RollingWindow) {
        switch (m_time) {
        case Fast:
            m_data.resize(std::max(1UL, static_cast<unsigned long>(fastTimeConstantSeconds * sampleRate)));
            break;
        case Slow:
            m_data.resize(sampleRate);
            break;
        }
    }
    m_weighting.setSampleRate(sampleRate);
    reset();
}

Meter::Response Meter::response() const noexcept
{
    return m_response;
}

void Meter::setResponse(Response response)
{
    if (response != RollingWindow && response != Exponential) {
        qWarning() << "Unsupported meter time response:" << response;
        return;
    }
    if (m_response == response)
        return;
    m_response = response;
    setSampleRate(m_weighting.sampleRate());
}

const std::map<Meter::Time, QString> Meter::m_timeMap = {{Meter::Fast, "Fast"}, {Meter::Slow, "Slow"}};

QStringList Meter::availableTimes()
{
    QStringList typeList;
    for (const auto& type : m_timeMap) {
        typeList << type.second;
    }
    return typeList;
}

QString Meter::timeName(Meter::Time time)
{
    try {
        return m_timeMap.at(time);
    } catch (std::exception& e) {
        qDebug() << __FILE__ << ":" << __LINE__ << e.what();
    }
    Q_ASSERT(false);
    return "";
}

Meter::Time Meter::timeByName(QString name)
{
    auto it = std::find_if(m_timeMap.begin(), m_timeMap.end(), [name](const auto& el) { return el.second == name; });
    if (it != m_timeMap.end()) {
        return it->first;
    }
    Q_ASSERT(false);
    return Time::Fast;
}
