#include "locationspectrumaccumulator.h"

#include "fouriertransform.h"
#include "windowfunction.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace soundlevel {
namespace {

constexpr double ReferencePressure = 20e-6;
//! 10^(1/20): half a third-octave band, base ten.
const double BandEdgeRatio = std::pow(10.0, 0.05);
//! Welch's window-correlation correction for Hann at 50 % overlap: effective over raw averages.
constexpr double EffectiveAverageRatio = 0.95;
//! Equivalent noise bandwidth of the Hann window in bins.
constexpr double HannNoiseBandwidthBins = 1.5;

//! Welch frame length in seconds; the band resolution stays comparable across devices.
constexpr unsigned int TargetFrameSeconds = 1;

//! The transform requires a power-of-two size, so the frame is rounded up.
unsigned int frameSize(unsigned int sampleRate)
{
    unsigned int size = 1024;
    const auto target = quint64(sampleRate) * TargetFrameSeconds;
    while (size < target && size < (1u << 20))
        size <<= 1;
    return size;
}

//! Hann widens a tone over several bins, so the summed bin power overstates the
//! band energy by the equivalent noise bandwidth. The one-sided spectrum also
//! halves the power of a real signal, hence the factor two.
double windowPowerScale(unsigned int size)
{
    WindowFunction window(WindowFunction::Hann);
    window.setSize(size);
    double sumSquares = 0;
    for (unsigned int i = 0; i < size; ++i) {
        const double value = window.get(i);
        sumSquares += value * value;
    }
    const double enbw = sumSquares / double(size);
    return enbw > 0 ? 2.0 / enbw : 1.0;
}

} // namespace

LocationSpectrumAccumulator::LocationSpectrumAccumulator(unsigned int sampleRate, double pascalsPerFullScale) :
    m_sampleRate(sampleRate), m_pascalsPerFullScale(pascalsPerFullScale),
    m_size(frameSize(sampleRate)),
    m_powerScale(windowPowerScale(m_size)),
    m_bandPower(LocationCorrection::BandFrequencies.size(), 0.0),
    m_bandWeight(LocationCorrection::BandFrequencies.size(), 0.0),
    m_bandBins(LocationCorrection::BandFrequencies.size(), 0.0),
    m_openGroup(LocationCorrection::BandFrequencies.size(), 0.0)
{
    m_buffer.resize(m_size, 0.f);
}

void LocationSpectrumAccumulator::addSamples(const float *samples, std::size_t count)
{
    if (!samples || m_sampleRate == 0 || !(m_pascalsPerFullScale > 0))
        return;
    for (std::size_t i = 0; i < count; ++i) {
        m_buffer[m_filled++] = samples[i];
        if (m_filled == m_size) {
            transformFrame();
            // Welch with 50 % overlap: the second half starts the next frame.
            std::copy(m_buffer.begin() + m_size / 2, m_buffer.end(), m_buffer.begin());
            m_filled = m_size / 2;
        }
    }
}

void LocationSpectrumAccumulator::markDiscontinuity()
{
    // A gap invalidates the frame in progress; completed frames stay valid.
    resetBuffer();
}

void LocationSpectrumAccumulator::resetBuffer()
{
    std::fill(m_buffer.begin(), m_buffer.end(), 0.f);
    m_filled = 0;
}

void LocationSpectrumAccumulator::transformFrame()
{
    if (!m_transform) {
        m_transform = std::make_unique<FourierTransform>(m_size);
        m_transform->setSampleRate(m_sampleRate);
        m_transform->setWindowFunctionType(WindowFunction::Hann);
        m_transform->prepareFast();
    }
    auto &transform = *m_transform;
    // The transform reads the newest m_size samples in order, whatever its ring position.
    for (std::size_t i = 0; i < m_size; ++i)
        transform.add(m_buffer[i], 0.f);
    transform.transform();

    const double binWidth = double(m_sampleRate) / double(m_size);
    const auto nyquist = double(m_sampleRate) / 2.0;
    const auto &centres = LocationCorrection::BandFrequencies;
    std::vector<double> framePower(centres.size(), 0.0);
    for (std::size_t band = 0; band < centres.size(); ++band) {
        // IEC 61260-1 base-ten third-octave band edges around the exact midband.
        const double centre = LocationCorrection::midbandHz(band);
        const double lower = centre / BandEdgeRatio;
        const double upper = centre * BandEdgeRatio;
        // A band cut off by Nyquist would read too low, so it is not reported.
        if (upper > nyquist)
            continue;
        const auto first = std::max<unsigned int>(1, unsigned(std::ceil(lower / binWidth)));
        const auto last = std::min<unsigned int>(m_size / 2, unsigned(std::floor(upper / binWidth)));
        if (last < first)
            continue;
        double power = 0;
        for (auto bin = first; bin <= last; ++bin)
            power += transform.af(bin).absSquared();
        framePower[band] = power * m_powerScale;
        m_bandPower[band] += framePower[band];
        m_bandWeight[band] += 1.0;
        m_bandBins[band] = (upper - lower) / binWidth / HannNoiseBandwidthBins;
    }
    for (std::size_t band = 0; band < centres.size(); ++band)
        m_openGroup[band] += framePower[band];
    ++m_frames;
    if (++m_openFrames == m_groupFrames)
        closeGroup();
}

void LocationSpectrumAccumulator::closeGroup()
{
    m_groups.push_back(m_openGroup);
    std::fill(m_openGroup.begin(), m_openGroup.end(), 0.0);
    m_openFrames = 0;
    if (m_groups.size() <= MaximumGroups)
        return;
    // Merge neighbours into double-length segments; an odd last segment reopens as the
    // start of the next one.
    std::vector<std::vector<double>> merged;
    for (std::size_t i = 0; i + 1 < m_groups.size(); i += 2) {
        auto group = m_groups[i];
        for (std::size_t band = 0; band < group.size(); ++band)
            group[band] += m_groups[i + 1][band];
        merged.push_back(std::move(group));
    }
    if (m_groups.size() % 2) {
        m_openGroup = m_groups.back();
        m_openFrames = m_groupFrames;
    }
    m_groups = std::move(merged);
    m_groupFrames *= 2;
}

QVector<LocationBand> LocationSpectrumAccumulator::bands() const
{
    QVector<LocationBand> result;
    if (m_frames == 0)
        return result;
    const auto &centres = LocationCorrection::BandFrequencies;
    const double reference = ReferencePressure / m_pascalsPerFullScale;
    for (std::size_t band = 0; band < centres.size(); ++band) {
        if (!(m_bandWeight[band] > 0))
            continue;
        const double meanSquare = m_bandPower[band] / m_bandWeight[band];
        if (!(meanSquare > 0) || !std::isfinite(meanSquare))
            continue;
        LocationBand entry{centres[band], 0.0,
                           10.0 * std::log10(meanSquare / (reference * reference))};
        entry.independentEstimates = EffectiveAverageRatio * m_bandWeight[band] *
                                     std::max(1.0, m_bandBins[band]);
        // Segment powers in time order; ties are not reverse arrangements.
        if (m_groups.size() >= std::size_t(LocationBand::MinimumSegments)) {
            entry.segments = int(m_groups.size());
            for (std::size_t i = 0; i < m_groups.size(); ++i)
                for (std::size_t j = i + 1; j < m_groups.size(); ++j)
                    if (m_groups[i][band] > m_groups[j][band])
                        ++entry.reverseArrangements;
        }
        result.append(entry);
    }
    return result;
}

} // namespace soundlevel
