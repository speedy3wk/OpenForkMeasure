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
#include "meterplot.h"
#include "sourcelist.h"
#include "measurement.h"//TODO: meta::measurement
#include "remote/items/measurementitem.h"
#include <QDebug>
#include <QMetaProperty>
#include <cmath>

namespace Chart {

const std::map<MeterPlot::Type, QString> MeterPlot::m_typesMap = {
    {MeterPlot::Type::RMS,   "RMS"  },
    {MeterPlot::Type::Peak,  "Peak" },
    {MeterPlot::Type::Crest, "Crest"},
    {MeterPlot::Type::THDN,  "THD+N"},
    {MeterPlot::Type::Time,  "Time" },
    {MeterPlot::Type::Leq,   "Leq"  },
    {MeterPlot::Type::Gain,  "Gain" },
    {MeterPlot::Type::Delay, "Delay"},
    {MeterPlot::Type::LeqRaster, "Leq Raster"},
};

MeterPlot::MeterPlot(QObject *parent) : QObject(parent), LevelObject(),
    m_source(nullptr), m_sourceList(nullptr), m_settings(nullptr), m_timer(this), m_type(RMS), m_threshold(0),
    m_peakHold(false)
{
    m_timer.setInterval(1000);
    connect(this, &MeterPlot::curveChanged, this, &MeterPlot::updateThreshold);
    connect(&m_timer, &QTimer::timeout, this, &MeterPlot::timeReadyRead);

    connect(this, &MeterPlot::typeChanged, this, &MeterPlot::titleChanged);
    connect(this, &MeterPlot::modeChanged, this, &MeterPlot::titleChanged);
    connect(this, &MeterPlot::curveChanged, this, &MeterPlot::titleChanged);
    connect(this, &MeterPlot::timeChanged, this, &MeterPlot::titleChanged);
    connect(this, &MeterPlot::thresholdChanged, this, &MeterPlot::valueChanged);
    connect(this, &MeterPlot::timeChanged, this, &MeterPlot::valueChanged);

    connect(this, &MeterPlot::sourceChanged, this, &MeterPlot::sourceNameChanged);
    connect(this, &MeterPlot::sourceChanged, this, &MeterPlot::titleChanged);
    connect(this, &MeterPlot::typeChanged, this, &MeterPlot::sourceNameChanged);
    connect(this, &MeterPlot::modeChanged, this, &MeterPlot::reset);
    connect(this, &MeterPlot::timeChanged, this, &MeterPlot::reset);
    const auto resetHistory = [this]() {
        m_leq.reset();
        reset();
    };
    connect(this, &MeterPlot::curveChanged, this, resetHistory);
    connect(this, &MeterPlot::typeChanged, this, resetHistory);

    reset();
    updateThreshold();
}

QUuid MeterPlot::source() const
{
    return m_source ? m_source->uuid() : QUuid{};
}

void MeterPlot::setSource(QUuid sourceId)
{
    if (!m_sourceList && !sourceId.isNull()) {
        m_pendingSourceId = sourceId;
        return;
    }
    m_pendingSourceId = QUuid{};
    auto source = m_sourceList ? m_sourceList->getByUUid(sourceId) : Shared::Source{};
    if (m_sourceList && !sourceId.isNull() && !source)
        qWarning() << "Numeric meter source is unavailable:" << sourceId;
    if (m_source != source) {
        if (m_source)
            disconnect(m_source.get(), nullptr, this, nullptr);

        m_source = source;

        if (m_source) {
            connect(m_source.get(), &Abstract::Source::readyRead, this, &MeterPlot::sourceReadyRead);
            connect(m_source.get(), &Abstract::Source::beforeDestroy, this, &MeterPlot::resetSource, Qt::DirectConnection);
            connect(m_source.get(), &Abstract::Source::nameChanged, this, &MeterPlot::sourceNameChanged);
            connect(m_source.get(), &Abstract::Source::activeChanged, this, &MeterPlot::updateLevelResponse);
            connect(m_source.get(), &Abstract::Source::splCorrectionChanged, this, &MeterPlot::reset);
            const auto liveIndex = m_source->metaObject()->indexOfSignal("liveLevelsReady()");
            if (liveIndex >= 0)
                connect(m_source.get(), m_source->metaObject()->method(liveIndex), this,
                        metaObject()->method(metaObject()->indexOfSlot("sourceReadyRead()")));
            const auto responseIndex = m_source->metaObject()->indexOfProperty("levelResponse");
            if (responseIndex >= 0) {
                const auto signal = m_source->metaObject()->property(responseIndex).notifySignal();
                const auto slot = metaObject()->method(metaObject()->indexOfSlot("updateLevelResponse()"));
                if (signal.isValid())
                    connect(m_source.get(), signal, this, slot);
            }
        }
        m_leq.setTime(m_leq.timeName());
        reset();
        emit sourceChanged(sourceId);
    }
}

QString MeterPlot::title() const
{
    if (!m_metric.isEmpty())
        return metricDescriptor().value(QStringLiteral("label"), m_metric).toString();
    switch (m_type) {
    case Time:
    case Gain:
    case Delay:
    case THDN:
        return typeName() + (m_peakHold ? " max" : "");
    case Crest:
        return typeName() + " " + curveName() + " " + timeName() + (m_peakHold ? " max" : "");
    case Leq:
        return "L" + curveName() + "eq " + (m_peakHold ? "Max" : "") + timeName();
    case LeqRaster:
        return "L" + curveName() + "eq Raster" + timeName();
    default:
        return typeName() + " " + modeName() + " " + curveName() + " " + timeName() +
            (m_peakHold ? " max" : "");
    }
}

QString MeterPlot::titleDetail() const
{
    if (!m_metric.isEmpty())
        return metricDescriptor().value(QStringLiteral("unit")).toString();
    // The detector and the Leq window are qualifiers of the reading, not part
    // of its name, so they sit on their own line under the title.
    const auto response = m_source ? m_source->property("levelResponse") : QVariant{};
    const auto detector = !response.isValid() ? QString{} :
                          response.toInt() == Meter::Exponential ? tr("exponential")
                                                                 : tr("moving average");
    switch (m_type) {
    case Leq:
        return tr("rolling");
    case LeqRaster:
        return {};
    case Time:
    case Gain:
    case Delay:
    case THDN:
        return {};
    default:
        return detector;
    }
}

void MeterPlot::updateLevelResponse()
{
    m_leq.setTime(m_leq.timeName());
    reset();
    emit titleChanged();
}

QString MeterPlot::value() const
{
    if (!m_metric.isEmpty()) {
        if (!m_source || !m_source->active())
            return tr("unavailable");
        const auto reading = m_source->measurementMetric(m_metric);
        const auto level = reading.value + (reading.correctionApplied ? 0 : m_source->splCorrection(curve()));
        return std::isnan(level) || level == std::numeric_limits<double>::infinity()
            ? tr("unavailable") : QString::number(level, 'f', 1);
    }
    if (m_type == Time)
        return timeValue();
    if (!m_source) {
        return "";
    }
    if (m_source->property("levelResponse").isValid() && !m_source->active())
        return tr("unavailable");
    switch (m_type) {
    case Time:
        return timeValue();
    case THDN:
        return thdnValue();
    case Delay:
        return delayValue();
    default:
        return dBValue();
    }
}

bool MeterPlot::sampleEnergyLeq() const
{
    return m_source && (m_type == Leq || m_type == LeqRaster) &&
           m_source->property("levelResponse").toInt() == Meter::Exponential;
}

math::Leq::LiveValue MeterPlot::liveLeq() const
{
    auto result = m_type == LeqRaster ? m_source->liveLeqWindow(curve(), rasterMinutes()) :
                                       m_source->liveLeq(curve(), timeName());
    if (result.sampleUtcMs && std::abs(QDateTime::currentMSecsSinceEpoch() - result.sampleUtcMs) > 2000)
        return {};
    return result;
}

QString MeterPlot::formatElapsed(double seconds)
{
    if (!std::isfinite(seconds) || seconds < 0)
        return {};
    const auto total = static_cast<qint64>(std::floor(seconds));
    const auto days = total / 86400;
    const auto hours = (total % 86400) / 3600;
    const auto minutes = (total % 3600) / 60;
    const auto secs = total % 60;
    if (days > 0)
        return tr("%1 d %2 h").arg(days).arg(hours, 2, 10, QLatin1Char('0'));
    if (hours > 0)
        return tr("%1 h %2 min").arg(hours).arg(minutes, 2, 10, QLatin1Char('0'));
    if (minutes > 0)
        return tr("%1 min %2 s").arg(minutes).arg(secs, 2, 10, QLatin1Char('0'));
    return tr("%1 s").arg(secs);
}

QString MeterPlot::statusText() const
{
    if (!m_metric.isEmpty()) {
        if (!m_source)
            return {};
        const auto reading = m_source->measurementMetric(m_metric);
        if (std::isnan(reading.value))
            return reading.historical ? tr("No valid recorded value") : tr("Waiting for a valid measurement");
        const auto basis = metricDescriptor().value(QStringLiteral("basis")).toString();
        if (!reading.valid)
            return tr("Invalid input in this window · not usable for assessment");
        if (m_metric.startsWith(QLatin1StringView("clock30m")))
            return reading.historical
                ? (reading.complete ? tr("Recorded maximum · complete 30 min windows")
                                    : tr("Recorded maximum · observed windows only; no complete 30 min window"))
                : (reading.complete ? tr("Complete 30 min window")
                                    : tr("Observed: %1 / 30 min").arg(formatElapsed(reading.observedSeconds)));
        return reading.historical
            ? (basis == QLatin1StringView("recording-maximum") || m_metric == QLatin1StringView("shortLeqADb")
               ? tr("Recorded maximum") : tr("Whole recording"))
            : QString{};
    }
    if (m_type == LeqRaster && !sampleEnergyLeq())
        return tr("Select exponential Fast / Slow in Measurement settings");
    if (!sampleEnergyLeq())
        return {};
    const auto live = liveLeq();
    if (m_type == LeqRaster) {
        if (std::isnan(live.windowDb))
            return live.windowSeconds > 0 ? tr("No value: clock discontinuity in this window")
                                          : tr("Waiting for timed audio");
        const auto window = timeName().trimmed();
        if (!live.windowValid)
            return tr("Invalid input in this window · %1 observed").arg(formatElapsed(live.windowSeconds));
        return (live.windowCovered ? tr("Elapsed: %1 / %2") : tr("Observed: %1 / %2"))
            .arg(formatElapsed(live.windowSeconds), window);
    }
    if (std::isnan(live.db))
        return tr("Waiting for audio");
    return live.complete ? QString{} :
        tr("Provisional: %1 / %2").arg(formatElapsed(live.seconds), m_leq.timeName().trimmed());
}

QString MeterPlot::indication() const
{
    if (!m_metric.isEmpty())
        return std::isnan(m_source ? m_source->measurementMetric(m_metric).value :
                         std::numeric_limits<double>::quiet_NaN()) ? QStringLiteral("unknown") : QString{};
    if (value().isEmpty() || value() == tr("unavailable") || value() == "N/A")
        return "unknown";
    if (m_type != LeqRaster)
        return {};
    if (!sampleEnergyLeq() || curve() != Weighting::A)
        return "unknown";
    const auto live = liveLeq();
    if (live.windowSeconds <= 0 || std::isnan(live.windowDb))
        return "unknown";
    switch (live.budget(threshold() - SPL_OFFSET - m_source->splCorrection(curve()))) {
    case math::Leq::LiveValue::Safe: return "green";
    case math::Leq::LiveValue::Reduce: return "yellow";
    case math::Leq::LiveValue::Exhausted: return "red";
    default: return "unknown";
    }
}

QString MeterPlot::previewText() const
{
    if (!m_metric.isEmpty())
        return {};
    if (m_type != LeqRaster || !sampleEnergyLeq() || curve() != Weighting::A)
        return {};
    const auto live = liveLeq();
    if (!live.windowEndUtcMs)
        return std::isnan(live.db) ? tr("Window forecast: waiting for audio") :
                                   tr("Window forecast: timing unavailable");
    if (std::isnan(live.projectedEndDb))
        return tr("Window forecast: insufficient valid audio");
    const auto start = QDateTime::fromMSecsSinceEpoch(live.windowStartUtcMs).toLocalTime().toString("HH:mm");
    const auto end = QDateTime::fromMSecsSinceEpoch(live.windowEndUtcMs).toLocalTime().toString("HH:mm");
    // Two short lines instead of one long one: the tile is narrow, and a single
    // line would run into the border.
    return tr("%1-%2 forecast: %3 dB(A)\nlimit %4 dB")
        .arg(start, end)
        .arg(live.projectedEndDb + SPL_OFFSET + m_source->splCorrection(curve()), 0, 'f', 1)
        .arg(threshold(), 0, 'f', 1);
}

QString MeterPlot::previewVerdict() const
{
    if (!m_metric.isEmpty())
        return {};
    if (m_type != LeqRaster || !sampleEnergyLeq() || curve() != Weighting::A)
        return {};
    const auto live = liveLeq();
    if (!live.windowEndUtcMs || std::isnan(live.projectedEndDb))
        return {};
    switch (live.budget(threshold() - SPL_OFFSET - m_source->splCorrection(curve()))) {
    case math::Leq::LiveValue::Safe: return tr("Below forecast limit");
    case math::Leq::LiveValue::Reduce: return tr("Reduce level");
    case math::Leq::LiveValue::Exhausted: return tr("Energy budget exhausted");
    default: return tr("Earlier exposure unknown");
    }
}

QString MeterPlot::budget() const
{
    if (!m_metric.isEmpty())
        return {};
    if (m_type != LeqRaster || !sampleEnergyLeq() || curve() != Weighting::A)
        return {};
    const auto live = liveLeq();
    if (!live.windowEndUtcMs || std::isnan(live.projectedEndDb))
        return {};
    switch (live.budget(threshold() - SPL_OFFSET - m_source->splCorrection(curve()))) {
    case math::Leq::LiveValue::Safe: return "safe";
    case math::Leq::LiveValue::Reduce: return "reduce";
    case math::Leq::LiveValue::Exhausted: return "exhausted";
    default: return "unknown";
    }
}

QString MeterPlot::sourceName() const
{
    switch (m_type) {
    case Time:
        return "System";
    default:
        return m_source ? QStringLiteral("(%1)").arg(m_source->name()) : QString{};
    }
}

QString MeterPlot::dBValue() const
{
    float level = 0;
    switch (m_type) {
    case RMS:
        level = (mode() == SPL ? SPL_OFFSET + m_source->splCorrection(curve()) : 0 ) + m_source->level(curve(), time());
        break;
    case Peak:
        level = (mode() == SPL ? SPL_OFFSET + m_source->splCorrection(curve()) : 0 ) + m_source->peak(curve(), time());
        break;
    case Crest:
        level = m_source->peak(curve(), time()) - m_source->level(curve(), time());
        break;
    case Leq:
        level = m_source->currentLeq(curve(), timeName(), m_leq).db + SPL_OFFSET + m_source->splCorrection(curve());
        break;
    case LeqRaster:
        level = sampleEnergyLeq() ? liveLeq().windowDb + SPL_OFFSET + m_source->splCorrection(curve()) :
                                   std::numeric_limits<float>::quiet_NaN();
        break;
    case Gain:
        level = m_source->level(Weighting::Z, Meter::Slow) - m_source->referenceLevel();
        break;
    default:
        qDebug() << "not db value";
        Q_ASSERT(false);
        return "";
    }

    if (std::isnan(level) || level == std::numeric_limits<float>::infinity())
        return tr("unavailable");
    if (m_peakHold && m_type != LeqRaster) {
        m_peakLevel = std::max(m_peakLevel, level);
        level = m_peakLevel;
    }

    return QString("%1").arg(level, 0, 'f', 1);
}

QString MeterPlot::timeValue() const
{
    return QTime::currentTime().toString("HH:mm");
}

QString MeterPlot::thdnValue() const
{
    auto level = m_source->level(Weighting::Curve::Z, Meter::Time::Slow) - m_source->referenceLevel();//Ref: Z Slow
    if (!std::isfinite(level) && level != -std::numeric_limits<float>::infinity())
        return tr("unavailable");
    level = 100 * std::pow(10, level / 20);
    if (!std::isfinite(level))
        return tr("unavailable");
    if (level < 1) {
        return QString("%1").arg(level * 10, 0, 'f', 1) + QString::fromUtf8("‰");
    } else {
        return QString("%1\%" ).arg(level, 0, 'f', 1);
    }
}

QString MeterPlot::delayValue() const
{
    if (auto measurement = std::dynamic_pointer_cast<Measurement>(m_source)) {
        auto delay = measurement->estimatedDelta();
        if (!measurement->sampleRate())
            return QString("N/A");
        return QString("%1" ).arg(delay * 1000.f / measurement->sampleRate(), 0, 'f', 1);
    }
    if (auto measurement = std::dynamic_pointer_cast<remote::MeasurementItem>(m_source)) {
        if (!measurement->hasEstimatedDelay() || !measurement->sampleRate())
            return QString("N/A");
        return QString("%1").arg(measurement->estimatedDelta() * 1000.0 / measurement->sampleRate(), 0, 'f', 1);
    }
    return QString("N/A");
}

bool MeterPlot::peakHold() const
{
    return m_peakHold;
}

void MeterPlot::setPeakHold(bool newPeakHold)
{
    if (m_peakHold == newPeakHold)
        return;
    m_peakHold = newPeakHold;
    reset();
    emit peakHoldChanged();
    emit titleChanged();
}

void MeterPlot::reset()
{
    m_peakLevel = -std::numeric_limits<float>::infinity();
    emit valueChanged();
}

void MeterPlot::setSettings(Settings *newSettings)
{
    if (m_settings == newSettings)
        return;
    m_settings = newSettings;
    setMetric(m_settings->reactValue<MeterPlot, QString>("metric", this, &MeterPlot::metricChanged,
                                                        metric()).toString());

    setSource(
        m_settings->reactValue<MeterPlot, QUuid>("source", this, &MeterPlot::sourceChanged, source()).toUuid()
    );
    setCurve(
        m_settings->reactValue<MeterPlot, QString>("curve", this, &MeterPlot::curveChanged, curveName()).toString()
    );
    setType(
        m_settings->reactValue<MeterPlot, QString>("type", this, &MeterPlot::typeChanged, typeName()).toString()
    );
    setTime(
        m_settings->reactValue<MeterPlot, QString>("time", this, &MeterPlot::timeChanged, timeName()).toString()
    );
    setMode(
        m_settings->reactValue<MeterPlot, Chart::LevelObject::Mode>("mode", this, &MeterPlot::modeChanged, mode()).toInt()
    );
    setThreshold(
        m_settings->reactValue<MeterPlot, float>("threshold", this, &MeterPlot::thresholdChanged, threshold()).toFloat()
    );
    setPause(
        m_settings->reactValue<MeterPlot, bool>("pause", this, &MeterPlot::pauseChanged, pause()).toBool()
    );
    setPeakHold(m_settings->value("peakHold", peakHold()).toBool());
    connect(this, &MeterPlot::peakHoldChanged, m_settings, [this]() {
        m_settings->setValue("peakHold", peakHold());
    });
    const auto descriptor = metricDescriptor();
    if (descriptor.contains(QStringLiteral("correction"))) {
        const auto correction = descriptor.value(QStringLiteral("correction")).toString();
        setCurve(correction.isEmpty() ? QStringLiteral("Z") : correction);
    }
}

SourceList *MeterPlot::sourceList() const
{
    return m_sourceList;
}

void MeterPlot::setSourceList(SourceList *sourceList)
{
    if (m_sourceList == sourceList) {
        return;
    }
    m_sourceList = sourceList;
    emit sourceListChanged();

    if (sourceList && !m_pendingSourceId.isNull()) {
        setSource(m_pendingSourceId);
    } else if (sourceList && source().isNull()) {
        setSource(sourceList->firstSource());
    }
}

float MeterPlot::threshold() const
{
    return m_threshold;
}

void MeterPlot::setThreshold(float threshold)
{
    if (!qFuzzyCompare(m_threshold, threshold)) {
        m_threshold = threshold;
        emit thresholdChanged(m_threshold);
    }
}

QVariant MeterPlot::getAvailableTypes() const
{
    QStringList typeList;
    for (const auto &type : m_typesMap) {
        if (type.first == LeqRaster)
            continue;
        typeList << type.second;
        if (type.first == Leq)
            typeList << m_typesMap.at(LeqRaster);
    }
    return typeList;
}

QVariant MeterPlot::getAvailableTimes() const
{
    switch (m_type) {
    case Type::Leq:
        return math::Leq::availableTimes();
    case Type::LeqRaster:
        return rasterTimes();
    default:
        break;
    }
    return LevelObject::getAvailableTimes();
}

QStringList MeterPlot::rasterTimes()
{
    QStringList times;
    for (const auto minutes : math::Leq::supportedWindowMinutes) {
        if (minutes >= 5 && minutes <= 30)
            times << QStringLiteral("%1 min").arg(int(minutes), 3);
    }
    return times;
}

unsigned int MeterPlot::rasterMinutes() const
{
    const auto name = m_rasterTime.trimmed();
    bool ok = false;
    const auto minutes = name.split(' ').first().toUInt(&ok);
    return ok && minutes >= 5 && math::Leq::supportsWindowMinutes(minutes) && minutes <= 30 ? minutes : 30;
}

QString MeterPlot::timeName() const
{
    switch (m_type) {
    case Type::Leq:
        return m_leq.timeName();
    case Type::LeqRaster:
        return m_rasterTime;
    default:
        break;
    }
    return LevelObject::timeName();
}

void MeterPlot::setTime(const QString &time)
{
    switch (m_type) {
    case LeqRaster:
        if (m_rasterTime != time && rasterTimes().contains(time)) {
            m_rasterTime = time;
            emit timeChanged(timeName());
            emit valueChanged();
        }
        break;
    case Leq:
        m_leq.setTime(time);
        emit timeChanged(timeName());
        break;
    default:
        LevelObject::setTime(time);
        break;
    }
}

void MeterPlot::updateThreshold()
{
    switch (curve()) {

    case Weighting::A:
    case Weighting::B:
    case Weighting::K:
        setThreshold(99);
        break;

    case Weighting::C:
    case Weighting::Z:
        setThreshold(135);
        break;
    }
}

void MeterPlot::resetSource()
{
    setSource(QUuid {});
}

void MeterPlot::sourceReadyRead()
{
    if (!m_metric.isEmpty()) {
        emit valueChanged();
        return;
    }
    switch (m_type) {
    case RMS:
    case Peak:
    case Crest:
    case THDN:
    case Gain:
    case Delay:
        emit valueChanged();
        break;
    case Leq:
    case LeqRaster:
        if (m_source && m_source->property("levelResponse").toInt() == Meter::Exponential)
            emit valueChanged();
        break;
    case Time:
    {/*ignore*/}
    }
}

QString MeterPlot::metric() const { return m_metric; }
QVariantList MeterPlot::metricOptions() const { return m_metricOptions; }

QVariantMap MeterPlot::metricDescriptor() const
{
    for (const auto &entry : m_metricOptions) {
        const auto descriptor = entry.toMap();
        if (descriptor.value(QStringLiteral("id")).toString() == m_metric)
            return descriptor;
    }
    return {};
}

void MeterPlot::setMetric(const QString &metric)
{
    if (m_metric == metric)
        return;
    m_metric = metric;
    const auto descriptor = metricDescriptor();
    const auto correction = descriptor.value(QStringLiteral("correction")).toString();
    if (descriptor.contains(QStringLiteral("correction")))
        setCurve(correction.isEmpty() ? QStringLiteral("Z") : correction);
    emit metricChanged(metric);
    emit titleChanged();
    emit valueChanged();
}

void MeterPlot::setMetricOptions(const QVariantList &options)
{
    if (m_metricOptions == options)
        return;
    m_metricOptions = options;
    const auto descriptor = metricDescriptor();
    const auto correction = descriptor.value(QStringLiteral("correction")).toString();
    if (descriptor.contains(QStringLiteral("correction")))
        setCurve(correction.isEmpty() ? QStringLiteral("Z") : correction);
    emit metricOptionsChanged();
    emit titleChanged();
    emit valueChanged();
}

void MeterPlot::timeReadyRead()
{
    if (!m_metric.isEmpty())
        return;
    if (m_type == Leq || m_type == LeqRaster) {
        if (m_source && m_source->active() &&
            m_type == Leq && m_source->property("levelResponse").toInt() != Meter::Exponential)
            m_leq.addOneSecondValue(m_source->level(curve(), Meter::Time::Fast));
        emit valueChanged();
    } else if (m_type == Time) {
        emit valueChanged();
    }
}

const MeterPlot::Type &MeterPlot::type() const
{
    return m_type;
}

QString MeterPlot::typeName() const noexcept
{
    try {
        return m_typesMap.at(m_type);
    } catch (const std::out_of_range &) {}

    return "";
}

void MeterPlot::setType(const Type &type)
{
    if (m_type == type)
        return;
    m_type = type;

    emit typeChanged(typeName());
    emit valueChanged();
    emit timeChanged(timeName());

    if (m_type == Time || m_type == Leq || m_type == LeqRaster) {
        m_timer.start();
    } else {
        m_timer.stop();
    }
}

void MeterPlot::setType(const QString &type)
{
    for (const auto &entry : m_typesMap) {
        if (entry.second == type) {
            setType(entry.first);
            return;
        }
    }
}

} // namespace chart
