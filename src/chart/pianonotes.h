#ifndef CHART_PIANONOTES_H
#define CHART_PIANONOTES_H

#include <QString>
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

std::optional<Pitch> pitch(double frequency, double reference);
double frequency(int note, double reference);
QString name(int note);
QString label(double frequency, double reference);
Bands collect(const Abstract::Data &data, double reference, int firstNote, int lastNote);

}

#endif // CHART_PIANONOTES_H
