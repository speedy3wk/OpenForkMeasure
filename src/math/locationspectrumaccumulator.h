#ifndef SOUNDLEVEL_LOCATIONSPECTRUMACCUMULATOR_H
#define SOUNDLEVEL_LOCATIONSPECTRUMACCUMULATOR_H

#include "locationcorrection.h"

#include <vector>

namespace soundlevel {

//! Welch-averaged third-octave spectrum of one location capture.
//!
//! The location comparison needs the transfer between two microphone
//! positions, not a broadband level: a single A or C difference cannot be
//! carried over to another weighting curve. This accumulator keeps the band
//! shape of the capture so the transfer can be weighted per curve afterwards.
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
    //! Bands above the Nyquist frequency are unavailable and omitted.
    QVector<LocationBand> bands() const;
    //! Number of averaged frames; zero means no usable spectrum.
    std::size_t frames() const { return m_frames; }

private:
    void transformFrame();
    void resetBuffer();

    unsigned int m_sampleRate;
    double m_pascalsPerFullScale;
    unsigned int m_size;
    double m_powerScale;
    std::vector<float> m_buffer;
    std::size_t m_filled = 0;
    std::size_t m_frames = 0;
    std::vector<double> m_bandPower;
    std::vector<double> m_bandWeight;
};

} // namespace soundlevel

#endif // SOUNDLEVEL_LOCATIONSPECTRUMACCUMULATOR_H
