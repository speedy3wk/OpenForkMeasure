#pragma once

#include <cmath>
#include <algorithm>

namespace math
{

// Sample peak refined by a three-point parabola through each local maximum of
// the magnitude. Shared by the recorder and the live meters so both report the
// same interpolated peak; it is an estimate, not an IEC true-peak measurement.
class PeakInterpolator
{
public:
    // Raises maximum to |sample| and to the interpolated peak of the previous sample.
    void add(float sample, double& maximum) noexcept
    {
        if (!std::isfinite(sample)) {
            m_historySize = 0;
            return;
        }

        maximum = std::max(maximum, std::abs(double(sample)));
        if (m_historySize == 2) {
            const double direction = m_last < 0.0f ? -1.0 : 1.0;
            const double previous = direction * m_previous;
            const double center = direction * m_last;
            const double next = direction * sample;
            if (center >= previous && center >= next) {
                const double curvature = previous - 2.0 * center + next;
                if (curvature < 0.0) {
                    const double offset = 0.5 * (previous - next) / curvature;
                    if (std::isfinite(offset) && std::abs(offset) <= 0.5) {
                        const double peak = center - 0.25 * (previous - next) * offset;
                        if (std::isfinite(peak) && peak >= center)
                            maximum = std::max(maximum, peak);
                    }
                }
            }
        }

        if (m_historySize == 0) {
            m_last = sample;
            m_historySize = 1;
        } else {
            m_previous = m_last;
            m_last = sample;
            m_historySize = 2;
        }
    }

    // Forgets the neighbours, so no parabola spans a discontinuity.
    void reset() noexcept { m_historySize = 0; }

private:
    float m_previous = 0.0f;
    float m_last = 0.0f;
    unsigned int m_historySize = 0;
};

} // namespace math
