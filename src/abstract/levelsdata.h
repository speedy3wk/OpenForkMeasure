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

#ifndef ABSTRACT_LEVELSDATA_H
#define ABSTRACT_LEVELSDATA_H

#include <cstdlib>
#include <limits>
#include <map>
#include <unordered_map>
#include <QString>

#include "math/meter.h"

namespace Abstract {

//! Level statistics over the observed period, as shown by the level meters.
enum class LevelStatistic {
    Maximum,            //!< highest Fast/Slow level since start
    SampledPeak,        //!< highest sample magnitude since start
    InterpolatedPeak,   //!< sampled peak refined between samples
    Leq,                //!< equivalent level since start
    LeqMaximum,         //!< highest full rolling Leq window
    RasterMaximum       //!< highest clock-aligned Leq window
};

struct StatisticReading {
    //! dB re full scale, like Data::level(); calibration offset and location correction are not applied.
    double value = std::numeric_limits<double>::quiet_NaN();
    double observedSeconds = 0;
    bool historical = false;
    bool complete = true;
    //! False when the value includes invalid input; it is shown but marked.
    bool valid = true;
    //! Recording time the value belongs to when a History cursor selects it; NaN for the whole recording.
    double atSeconds = std::numeric_limits<double>::quiet_NaN();
};

struct LevelsData {

    struct Key {
        Weighting::Curve curve;
        Meter::Time time;

        bool operator==(const Key &other) const;
        struct Hash {
            std::size_t operator()(const Key &k) const;
        };
    };

    typedef std::unordered_map<Key, float, Key::Hash> key_map;

    LevelsData();

    key_map::iterator begin();
    key_map::iterator end();

    key_map     m_data;
    key_map     m_peaks;
    std::map<Weighting::Curve, std::map<QString, float>> m_sampleLeq;
    std::map<Weighting::Curve, std::map<QString, StatisticReading>> m_statistics;
    float       m_referenceLevel;
};

} // namespace Abstract

#endif // ABSTRACT_LEVELSDATA_H
