#include "dose.h"

#include <cmath>
#include <stdexcept>

namespace math {

bool DosimeterSettings::valid() const
{
    return std::isfinite(criterionLevelDb) && criterionHours > 0 && std::isfinite(criterionHours) &&
        exchangeRateDb > 0 && std::isfinite(exchangeRateDb) && twaLog10FactorDb > 0 &&
        std::isfinite(twaLog10FactorDb) && !std::isnan(thresholdDb) &&
        thresholdDb != std::numeric_limits<double>::infinity();
}

NoiseDose::NoiseDose(const DosimeterSettings &settings) : m_settings(settings)
{
    if (!settings.valid())
        throw std::invalid_argument("Invalid noise dosimeter settings.");
}

void NoiseDose::add(double levelDb, double seconds)
{
    if (!std::isfinite(seconds) || seconds < 0 || std::isnan(levelDb) ||
        levelDb == std::numeric_limits<double>::infinity())
        throw std::invalid_argument("Invalid noise dose level or duration.");
    if (seconds == 0 || levelDb < m_settings.thresholdDb)
        return;
    const double allowedSeconds = m_settings.criterionHours * 3600.0 /
        std::exp2((levelDb - m_settings.criterionLevelDb) / m_settings.exchangeRateDb);
    const double corrected = 100.0 * seconds / allowedSeconds - m_compensation;
    const double sum = m_dose + corrected;
    m_compensation = (sum - m_dose) - corrected;
    m_dose = sum;
}

double NoiseDose::percent() const
{
    return m_dose;
}

double NoiseDose::twaDb() const
{
    return m_dose > 0 ? m_settings.criterionLevelDb + m_settings.twaLog10FactorDb * std::log10(m_dose / 100.0) :
        -std::numeric_limits<double>::infinity();
}

} // namespace math
