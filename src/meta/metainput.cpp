/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "metainput.h"

namespace Meta
{

const std::map<Input::Mode, QString> Input::m_modeMap = {
    {Input::FFT10, "10"}, {Input::FFT11, "11"}, {Input::FFT12, "12"}, {Input::FFT13, "13"},
    {Input::FFT14, "14"}, {Input::FFT15, "15"}, {Input::FFT16, "16"}, {Input::LFT, "LTW"}};
const std::map<Input::InputFilter, QString> Input::m_inputFilterMap = {
    {Input::InputFilter::Z, "Z"},           {Input::InputFilter::A, "A"},
    {Input::InputFilter::C, "C"},           {Input::InputFilter::Notch, "Notch"},
    {Input::InputFilter::BP100, "BPF 100"}, {Input::InputFilter::LP200, "LPF 200"},
};
const std::map<Input::Mode, int> Input::m_FFTsizes = {{Input::FFT10, 10}, {Input::FFT11, 11}, {Input::FFT12, 12},
                                                      {Input::FFT13, 13}, {Input::FFT14, 14}, {Input::FFT15, 15},
                                                      {Input::FFT16, 16}};

Input::Input()
    : Base(), m_polarity(false), m_gain(1.f), m_offset(1.f), m_dataChanel(0), m_referenceChanel(1), m_delay(0),
      m_average(1), m_mode(FFT14), m_inputFilter(InputFilter::Z), m_averageType(AverageType::LPF),
      m_filtersFrequency(Filter::Frequency::FourthHz), m_windowFunctionType(WindowFunction::Type::Hann)
{
    qRegisterMetaType<Filter::Frequency>();
    qRegisterMetaType<Meta::Input::Mode>();
    qRegisterMetaType<Meta::Input::AverageType>();
    qRegisterMetaType<Meta::Input::InputFilter>();
    qRegisterMetaType<Meter::Response>();
    qRegisterMetaType<WindowFunction::Type>();
}

Meter::Response Input::levelResponse() const
{
    return m_levelResponse.load();
}

void Input::setLevelResponse(Meter::Response response)
{
    if (response != Meter::RollingWindow && response != Meter::Exponential) {
        qWarning() << "Unsupported Measurement level response:" << response;
        return;
    }
    if (m_levelResponse.exchange(response) != response)
        emit levelResponseChanged(response);
}

void Input::setLevelResponse(QVariant response)
{
    bool ok = false;
    const auto value = response.toInt(&ok);
    if (!ok || response.toDouble() != value || response.metaType().id() == QMetaType::Bool ||
        (value != Meter::RollingWindow && value != Meter::Exponential)) {
        qWarning() << "Invalid Input level response:" << response;
        return;
    }
    setLevelResponse(static_cast<Meter::Response>(value));
}

bool Input::polarity() const
{
    return m_polarity;
}

void Input::setPolarity(bool polarity)
{
    if (m_polarity != polarity) {
        m_polarity = polarity;
        emit polarityChanged(m_polarity);
    }
}

float Input::gain() const
{
    return 20 * std::log10(m_gain);
}

void Input::setGain(float gain)
{
    gain = std::pow(10, gain / 20.f);
    if (!qFuzzyCompare(m_gain, gain)) {
        m_gain = gain;
        emit gainChanged(m_gain);
    }
}

float Input::offset() const
{
    return 20 * std::log10(m_offset);
    ;
}

void Input::setOffset(float newOffset)
{
    newOffset = std::pow(10, newOffset / 20.f);
    if (qFuzzyCompare(m_offset, newOffset))
        return;
    m_offset = newOffset;
    emit offsetChanged(m_offset);
}

QStringList Input::getAvailableModes()
{
    QStringList typeList;
    for (const auto& type : m_modeMap) {
        typeList << type.second;
    }
    return typeList;
}

QStringList Input::getAvailableWindowTypes()
{
    return WindowFunction::getTypes();
}

QStringList Input::getAvailableInputFilters()
{
    QStringList typeList;
    for (const auto& type : m_inputFilterMap) {
        typeList << type.second;
    }
    return typeList;
}

Input::Mode Input::mode() const
{
    return m_mode;
}

void Input::setMode(const Mode& mode)
{
    if (m_mode != mode) {
        m_mode = mode;
        emit modeChanged(m_mode);
    }
}

void Input::setMode(QVariant mode)
{
    setMode(mode.value<Mode>());
}

QString Input::modeName() const
{
    try {
        return m_modeMap.at(mode());
    } catch (std::exception& e) {
        qDebug() << __FILE__ << ":" << __LINE__ << e.what();
    }
    Q_ASSERT(false);
    return "";
}

unsigned int Input::dataChanel() const
{
    return m_dataChanel;
}

void Input::setDataChanel(unsigned int dataChanel)
{
    if (dataChanel != m_dataChanel) {
        m_dataChanel = dataChanel;
        emit dataChanelChanged(m_dataChanel);
    }
}

unsigned int Input::referenceChanel() const
{
    return m_referenceChanel;
}

void Input::setReferenceChanel(unsigned int referenceChanel)
{
    if (referenceChanel != m_referenceChanel) {
        m_referenceChanel = referenceChanel;
        emit referenceChanelChanged(m_referenceChanel);
    }
}

Input::AverageType Input::averageType() const
{
    return m_averageType;
}

void Input::setAverageType(const AverageType& averageType)
{
    if (m_averageType != averageType) {
        m_averageType = averageType;
        emit averageTypeChanged(m_averageType);
    }
}

void Input::setAverageType(QVariant type)
{
    setAverageType(static_cast<AverageType>(type.toInt()));
}

unsigned int Input::average() const
{
    return m_average;
}

void Input::setAverage(unsigned int average)
{
    if (m_average != average) {
        m_average = average;
        emit averageChanged(m_average);
    }
}

WindowFunction::Type Input::windowFunctionType() const
{
    return m_windowFunctionType;
}

void Input::setWindowFunctionType(const WindowFunction::Type& windowFunctionType)
{
    if (m_windowFunctionType != windowFunctionType) {
        m_windowFunctionType = windowFunctionType;
        emit windowFunctionTypeChanged(m_windowFunctionType);
    }
}

void Input::setWindowFunctionType(QVariant type)
{
    setWindowFunctionType(static_cast<WindowFunction::Type>(type.toInt()));
}

Filter::Frequency Input::filtersFrequency() const
{
    return m_filtersFrequency;
}

void Input::setFiltersFrequency(const Filter::Frequency& filtersFrequency)
{
    if (m_filtersFrequency != filtersFrequency) {
        m_filtersFrequency = filtersFrequency;
        emit filtersFrequencyChanged(m_filtersFrequency);
    }
}

void Input::setFiltersFrequency(QVariant frequency)
{
    setFiltersFrequency(static_cast<Filter::Frequency>(frequency.toInt()));
}

int Input::delay() const
{
    return m_delay;
}

void Input::setDelay(int delay)
{
    if (m_delay != delay) {
        m_delay = delay;
        emit delayChanged(m_delay);
    }
}

Meta::Input::Input::InputFilter Input::inputFilter() const
{
    return m_inputFilter;
}

void Input::setInputFilter(InputFilter inputFilter)
{
    if (m_inputFilter == inputFilter) {
        return;
    }

    m_inputFilter = inputFilter;
    emit inputFilterChanged(m_inputFilter);
}

void Input::setInputFilter(QVariant inputFilter)
{
    setInputFilter(static_cast<InputFilter>(inputFilter.toInt()));
}

} // namespace meta
