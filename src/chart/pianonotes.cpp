#include "pianonotes.h"
#include "abstract/data.h"

#include <QDebug>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Chart::Piano {
namespace {

// Cent offsets from equal temperament per pitch class, normalised so that A
// (pitch class 9) is zero: the reference pitch always tunes A. Every table
// closes the circle of fifths on exactly 8400 cents.
constexpr std::array<std::array<double, 12>, TemperamentCount> offsets{{
    // Equal
    {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    // Just (5-limit)
    {15.641, 27.373, 19.551, 31.283, 1.955, 13.686,
     5.865, 17.596, 29.328, 0.0, 33.238, 3.910},
    // Pythagorean (3-limit)
    {-5.865, 7.820, -1.955, -11.730, 1.955, -7.820,
     5.865, -3.910, 9.775, 0.0, -9.775, 3.910},
    // Meantone (quarter-comma)
    {10.265, -13.686, 3.422, 20.530, -3.421, 13.687,
     -10.265, 6.843, 23.951, 0.0, 17.108, -6.843},
    // Werckmeister III
    {11.730, 1.955, 3.910, 5.865, 1.955, 9.775,
     0.0, 7.820, 3.910, 0.0, 7.820, 3.910},
    // Kirnberger III
    {10.265, 0.490, 3.422, 4.400, -3.421, 8.310,
     0.489, 6.843, 2.445, 0.0, 6.356, -1.466},
    // Young (well-tempered)
    {10.300, 4.200, 5.900, 8.100, 2.000, 10.200,
     2.200, 8.300, 6.300, 0.0, 6.400, 0.500},
}};

int pitchClass(int note)
{
    return (note % 12 + 12) % 12;
}

double offsetFor(int note, Temperament temperament)
{
    const auto index = static_cast<std::size_t>(temperament);
    if (index >= offsets.size())
        return 0.0;
    return offsets[index][static_cast<std::size_t>(pitchClass(note))];
}

}

std::array<double, 12> temperamentOffsets(Temperament temperament)
{
    const auto index = static_cast<std::size_t>(temperament);
    if (index >= offsets.size())
        return {};
    return offsets[index];
}

std::optional<Pitch> pitch(double frequency, double reference, Temperament temperament)
{
    if (!std::isfinite(frequency) || frequency <= 0 ||
        !std::isfinite(reference) || reference <= 0)
        return std::nullopt;

    const double value = 69.0 + 12.0 * (std::log2(frequency) - std::log2(reference));
    if (!std::isfinite(value) || value < std::numeric_limits<int>::min() + 2.0 ||
        value > std::numeric_limits<int>::max() - 2.0)
        return std::nullopt;

    // Equal temperament keeps the closed-form result so the existing note and
    // cent values stay bit-identical.
    if (temperament == Temperament::Equal) {
        const int note = static_cast<int>(std::floor(value + 0.5));
        return Pitch{note, (value - note) * 100.0};
    }

    // Other temperaments shift each note by up to ~34 cents, so the note that
    // owns the frequency is within one semitone of the equal-tempered estimate.
    // Pick the candidate whose band actually contains the frequency.
    const int estimate = static_cast<int>(std::floor(value));
    for (int candidate = estimate - 1; candidate <= estimate + 2; ++candidate) {
        const double low = bandEdge(candidate, reference, temperament);
        const double high = bandEdge(candidate + 1, reference, temperament);
        if (!std::isfinite(low) || !std::isfinite(high) || high <= low)
            continue;
        if (frequency < low || frequency >= high)
            continue;
        const double noteFrequency = Chart::Piano::frequency(candidate, reference, temperament);
        const double cents = 1200.0 * std::log2(frequency / noteFrequency);
        if (!std::isfinite(cents))
            return std::nullopt;
        return Pitch{candidate, cents};
    }
    return std::nullopt;
}

double frequency(int note, double reference, Temperament temperament)
{
    const double equal = reference * std::exp2((note - 69.0) / 12.0);
    if (temperament == Temperament::Equal)
        return equal;
    return equal * std::exp2(offsetFor(note, temperament) / 1200.0);
}

double frequency(double note, double reference, Temperament temperament)
{
    if (temperament == Temperament::Equal)
        return reference * std::exp2((note - 69.0) / 12.0);
    // Interpolate the cent offset between the two neighbouring notes so a
    // fractional note lands on the straight line between their frequencies.
    const double lower = std::floor(note);
    const double fraction = note - lower;
    const int lowNote = static_cast<int>(lower);
    const double low = frequency(lowNote, reference, temperament);
    const double high = frequency(lowNote + 1, reference, temperament);
    return low * std::exp2(fraction * std::log2(high / low));
}

double bandEdge(int note, double reference, Temperament temperament)
{
    if (temperament == Temperament::Equal)
        return frequency(note, reference, temperament) * std::exp2(-1.0 / 24.0);
    // Geometric midpoint between this note and the previous one, which is the
    // visual boundary between the two keys on a logarithmic axis.
    const double low = frequency(note - 1, reference, temperament);
    const double high = frequency(note, reference, temperament);
    return std::sqrt(low * high);
}

QString name(int note)
{
    static const char *names[] = {"C", "C#", "D", "D#", "E", "F",
                                  "F#", "G", "G#", "A", "A#", "B"};
    int octave = note / 12;
    int index = note % 12;
    if (index < 0) {
        index += 12;
        --octave;
    }
    return QString::fromLatin1(names[index]) + QString::number(octave - 1);
}

QString label(double frequency, double reference, Temperament temperament)
{
    const auto value = pitch(frequency, reference, temperament);
    if (!value)
        return {};
    const double cents = std::abs(value->cents) < 0.05 ? 0.0 : value->cents;
    return QStringLiteral("%1 %2%3 c")
        .arg(name(value->note), cents >= 0 ? QStringLiteral("+") : QString())
        .arg(cents, 0, 'f', 1);
}

Bands collect(const Abstract::Data &data, double reference, int firstNote, int lastNote,
              Temperament temperament)
{
    Bands result;
    result.firstNote = firstNote;
    if (!std::isfinite(reference) || reference <= 0 || firstNote > lastNote ||
        static_cast<qint64>(lastNote) - firstNote > 1024) {
        qWarning() << "Invalid piano frequency band range or reference pitch.";
        result.validFrequencyAxis = false;
        return result;
    }

    const auto count = static_cast<std::size_t>(lastNote - firstNote + 1);
    result.values.resize(count);
    std::vector<double> edges(count + 1);
    if (temperament == Temperament::Equal) {
        // Keep the incremental construction so equal-tempered band edges stay
        // bit-identical to the previous implementation.
        edges[0] = frequency(firstNote, reference, temperament) * std::exp2(-1.0 / 24.0);
        const double step = std::exp2(1.0 / 12.0);
        for (std::size_t i = 1; i < edges.size(); ++i)
            edges[i] = edges[i - 1] * step;
    } else {
        for (std::size_t i = 0; i < edges.size(); ++i)
            edges[i] = bandEdge(firstNote + static_cast<int>(i), reference, temperament);
    }

    for (unsigned int i = 0; i < data.frequencyDomainSize(); ++i) {
        const double binFrequency = data.frequency(i);
        if (!std::isfinite(binFrequency) || binFrequency < 0) {
            result.validFrequencyAxis = false;
            return result;
        }
        if (binFrequency < edges.front() || binFrequency >= edges.back())
            continue;

        const auto edge = std::upper_bound(edges.cbegin(), edges.cend(), binFrequency);
        auto &band = result.values[static_cast<std::size_t>(edge - edges.cbegin() - 1)];
        ++band.bins;
        const double mean = data.meanSquared(i);
        const double peak = data.peakSquared(i);
        if (!std::isfinite(mean) || mean < 0) {
            band.meanAvailable = false;
        } else {
            band.meanSquared += mean;
            if (!std::isfinite(band.meanSquared))
                band.meanAvailable = false;
        }
        if (!std::isfinite(peak) || peak < 0 ||
            (peak == 0 && (!std::isfinite(mean) || mean > 0))) {
            band.peakAvailable = false;
        } else {
            band.peakSquared = std::max(band.peakSquared, peak);
        }
    }
    return result;
}

}
