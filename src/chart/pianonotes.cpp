#include "pianonotes.h"
#include "abstract/data.h"

#include <QDebug>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Chart::Piano {

std::optional<Pitch> pitch(double frequency, double reference)
{
    if (!std::isfinite(frequency) || frequency <= 0 ||
        !std::isfinite(reference) || reference <= 0)
        return std::nullopt;

    const double value = 69.0 + 12.0 * (std::log2(frequency) - std::log2(reference));
    if (!std::isfinite(value) || value < std::numeric_limits<int>::min() + 1.0 ||
        value > std::numeric_limits<int>::max() - 1.0)
        return std::nullopt;
    const int note = static_cast<int>(std::floor(value + 0.5));
    return Pitch{note, (value - note) * 100.0};
}

double frequency(int note, double reference)
{
    return reference * std::exp2((note - 69.0) / 12.0);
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

QString label(double frequency, double reference)
{
    const auto value = pitch(frequency, reference);
    if (!value)
        return {};
    const double cents = std::abs(value->cents) < 0.05 ? 0.0 : value->cents;
    return QStringLiteral("%1 %2%3 c")
        .arg(name(value->note), cents >= 0 ? QStringLiteral("+") : QString())
        .arg(cents, 0, 'f', 1);
}

Bands collect(const Abstract::Data &data, double reference, int firstNote, int lastNote)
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
    edges[0] = frequency(firstNote, reference) * std::exp2(-1.0 / 24.0);
    const double step = std::exp2(1.0 / 12.0);
    for (std::size_t i = 1; i < edges.size(); ++i)
        edges[i] = edges[i - 1] * step;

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
