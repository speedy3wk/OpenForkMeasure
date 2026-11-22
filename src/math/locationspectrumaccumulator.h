#ifndef SOUNDLEVEL_LOCATIONSPECTRUMACCUMULATOR_H
#define SOUNDLEVEL_LOCATIONSPECTRUMACCUMULATOR_H

#include "locationcorrection.h"

#include "fouriertransform.h"

#include <memory>
#include <vector>

namespace soundlevel {

//! Welch-averaged (Hann, 50 % overlap) third-octave spectrum of one location capture.
//!
//! The location comparison needs the transfer between two microphone
//! positions, not a broadband level: a single A or C difference cannot be
//! carried over to another weighting curve. This accumulator keeps the band
//! shape of the capture so the transfer can be weighted per curve afterwards.
//!
//! Each band also carries the quality of its estimate: the independent averages behind the
//! level and a reverse-arrangement count over equal time segments, so a drifting noise level
//! during the capture can be detected afterwards.
//!
//! Absolute calibration is not required for the correction itself, because the
//! monitoring spectrum only weights a ratio. The stored levels are nevertheless
//! reported in dB SPL so the evidence is readable.
class LocationSpectrumAccumulator
{
public:
    LocationSpectrumAccumulator(unsigned int sampleRate, double pascalsPerFullScale);

    void addSamples(const float *samples, std::size_t count);
    void markDiscontinuity();

    //! Averaged band levels in dB SPL, one per LocationCorrection::BandFrequencies.
    //! Bands whose upper edge exceeds the Nyquist frequency are unavailable and omitted.
    QVector<LocationBand> bands() const;
    //! Number of averaged frames; zero means no usable spectrum.
    std::size_t frames() const { return m_frames; }
    //! Upper bound of trend-test segments; merging keeps at least half of it once it is reached.
    static constexpr std::size_t MaximumGroups = 32;

private:
    void transformFrame();
    void closeGroup();
    void resetBuffer();

    unsigned int m_sampleRate;
    double m_pascalsPerFullScale;
    unsigned int m_size;
    double m_powerScale;
    std::unique_ptr<FourierTransform> m_transform;
    std::vector<float> m_buffer;
    std::size_t m_filled = 0;
    std::size_t m_frames = 0;
    std::vector<double> m_bandPower;
    std::vector<double> m_bandWeight;
    //! Independent bins per band: band width over the Hann noise bandwidth.
    std::vector<double> m_bandBins;
    //! Frame powers summed into at most MaximumGroups equal time segments for the trend test; the
    //! segment length doubles whenever the capture outgrows them, so memory stays bounded.
    std::vector<std::vector<double>> m_groups;
    std::vector<double> m_openGroup;
    std::size_t m_openFrames = 0;
    std::size_t m_groupFrames = 1;
};

} // namespace soundlevel

#endif // SOUNDLEVEL_LOCATIONSPECTRUMACCUMULATOR_H
