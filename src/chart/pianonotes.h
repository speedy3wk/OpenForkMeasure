#ifndef CHART_PIANONOTES_H
#define CHART_PIANONOTES_H

#include <QString>
#include <array>
#include <optional>
#include <vector>

namespace Abstract {
struct Data;
}

namespace Chart::Piano {

struct Pitch {
    int note;
    double cents;
};

struct Band {
    double meanSquared = 0;
    double peakSquared = 0;
    unsigned int bins = 0;
    bool meanAvailable = true;
    bool peakAvailable = true;
};

struct Bands {
    int firstNote = 0;
    std::vector<Band> values;
    bool validFrequencyAxis = true;
};

// Historical temperaments, each a set of cent offsets from equal temperament
// per pitch class. A4 always sits on the reference pitch, so the offsets are
// normalised to A.
enum class Temperament {
    Equal,
    Just,
    Pythagorean,
    Meantone,
    WerckmeisterIII,
    KirnbergerIII,
    Young,
};

constexpr int TemperamentCount = 7;

std::array<double, 12> temperamentOffsets(Temperament temperament);
std::optional<Pitch> pitch(double frequency, double reference,
                           Temperament temperament = Temperament::Equal);
double frequency(int note, double reference, Temperament temperament = Temperament::Equal);
// Fractional notes address the space between two keys, e.g. a key edge at
// note - 0.5. The offset is interpolated between the neighbouring notes.
double frequency(double note, double reference, Temperament temperament = Temperament::Equal);
// Lower edge of a note's band: the geometric midpoint to the previous note.
// On a logarithmic axis this is the visual boundary between the two keys.
double bandEdge(int note, double reference, Temperament temperament = Temperament::Equal);
QString name(int note);
QString label(double frequency, double reference, Temperament temperament = Temperament::Equal);
Bands collect(const Abstract::Data &data, double reference, int firstNote, int lastNote,
              Temperament temperament = Temperament::Equal);

}

#endif // CHART_PIANONOTES_H
