#ifndef MATH_DOSE_H
#define MATH_DOSE_H

#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace math
{

// Noise dose as defined by OSHA 29 CFR 1910.95 and NIOSH 98-126:
// D = 100 * sum(C_n / T_n) with T(L) = criterionHours / 2^((L - criterionLevelDb) / exchangeRateDb),
// counting only levels at or above thresholdDb, and TWA = criterionLevelDb + twaLog10FactorDb * log10(D / 100).
struct DosimeterSettings {
    double criterionLevelDb = 0;
    double criterionHours = 0;
    double exchangeRateDb = 0;
    double thresholdDb = -std::numeric_limits<double>::infinity();
    double twaLog10FactorDb = 0;

    bool valid() const;
    // TWA of a dose percentage; -inf without dose.
    double twaDb(double dosePercent) const
    {
        return dosePercent > 0 ? criterionLevelDb + twaLog10FactorDb * std::log10(dosePercent / 100.0)
                               : -std::numeric_limits<double>::infinity();
    }
};

// The single table of integrated occupational doses. Every dose consumer (level
// detector, archive, live meters, timeline curves, assessment) is sized by it,
// so a further norm needs a row here and nothing else for the integration.
struct OccupationalDose {
    const char* id;
    const char* label;
    DosimeterSettings settings;
};

inline constexpr std::array<OccupationalDose, 4> occupationalDoses{{{"niosh", "NIOSH", {85, 8, 3, 80, 10}},
                                                                    {"oshaPel", "OSHA PEL", {90, 8, 5, 90, 16.61}},
                                                                    {"oshaHca", "OSHA HCA", {90, 8, 5, 80, 16.61}},
                                                                    {"nr15", "NR-15", {85, 8, 5, 85, 16.61}}}};
inline constexpr std::size_t occupationalDoseCount = occupationalDoses.size();
using DosePercents = std::array<double, occupationalDoseCount>;

// Index of the table entry that integrates exactly these settings.
inline std::optional<std::size_t> occupationalDoseIndex(const DosimeterSettings& settings)
{
    for (std::size_t i = 0; i < occupationalDoseCount; ++i) {
        const auto& supported = occupationalDoses[i].settings;
        if (settings.criterionLevelDb == supported.criterionLevelDb &&
            settings.criterionHours == supported.criterionHours &&
            settings.exchangeRateDb == supported.exchangeRateDb && settings.thresholdDb == supported.thresholdDb &&
            settings.twaLog10FactorDb == supported.twaLog10FactorDb)
            return i;
    }
    return std::nullopt;
}

class NoiseDose
{
public:
    explicit NoiseDose(const DosimeterSettings& settings);

    void add(double levelDb, double seconds);
    double percent() const;
    double twaDb() const;

private:
    DosimeterSettings m_settings;
    double m_dose = 0;
    double m_compensation = 0;
};

// All occupational doses of the table, integrated from the same A-weighted Slow levels.
class DoseBank
{
public:
    DoseBank();

    void add(double levelDb, double seconds);
    DosePercents percents() const;
    void reset();

private:
    std::array<NoiseDose, occupationalDoseCount> m_doses;
};

} // namespace math

#endif // MATH_DOSE_H
