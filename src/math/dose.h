#ifndef MATH_DOSE_H
#define MATH_DOSE_H

#include <array>
#include <limits>

namespace math {

// Noise dose as defined by OSHA 29 CFR 1910.95 and NIOSH 98-126:
// D = 100 * sum(C_n / T_n) with T(L) = criterionHours / 2^((L - criterionLevelDb) / exchangeRateDb),
// counting only levels at or above thresholdDb, and TWA = criterionLevelDb + twaLog10FactorDb * log10(D / 100).
struct DosimeterSettings
{
    double criterionLevelDb = 0;
    double criterionHours = 0;
    double exchangeRateDb = 0;
    double thresholdDb = -std::numeric_limits<double>::infinity();
    double twaLog10FactorDb = 0;

    bool valid() const;
};

inline constexpr std::array<DosimeterSettings, 3> occupationalDosimeters{{
    {85, 8, 3, 80, 10},
    {90, 8, 5, 90, 16.61},
    {90, 8, 5, 80, 16.61}
}};
inline constexpr std::array<const char *, 3> occupationalDoseIds{{"niosh", "oshaPel", "oshaHca"}};

class NoiseDose
{
public:
    explicit NoiseDose(const DosimeterSettings &settings);

    void add(double levelDb, double seconds);
    double percent() const;
    double twaDb() const;

private:
    DosimeterSettings m_settings;
    double m_dose = 0;
    double m_compensation = 0;
};

} // namespace math

#endif // MATH_DOSE_H
