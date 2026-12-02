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
#include <utility>
#include "source/sourcelist.h"
#include "inputsource.h"
#include "remote/items/inputitem.h"
#include "assessment/assessment.h"
#include <QDebug>
#include <QMetaProperty>
#include <cmath>

namespace Chart
{

const std::map<MeterPlot::Type, QString> MeterPlot::m_typesMap = {
    {MeterPlot::Type::RMS, "RMS"},    {MeterPlot::Type::Peak, "Peak"},   {MeterPlot::Type::Crest, "Crest"},
    {MeterPlot::Type::THDN, "THD+N"}, {MeterPlot::Type::Time, "Time"},   {MeterPlot::Type::Leq, "Leq"},
    {MeterPlot::Type::Gain, "Gain"},  {MeterPlot::Type::Delay, "Delay"}, {MeterPlot::Type::LeqRaster, "Leq Raster"},
    {MeterPlot::Type::LE, "LE"},      {MeterPlot::Type::LEX, "LEX,8h"},
};

MeterPlot::MeterPlot(QObject* parent)
    : QObject(parent), LevelObject(), m_source(nullptr), m_sourceList(nullptr), m_settings(nullptr), m_timer(this),
      m_blockTimer(this), m_type(RMS), m_threshold(0)
{
    m_timer.setInterval(1000);
    m_blockTimer.setSingleShot(true);
    m_blockTimer.setInterval(50);
    connect(&m_blockTimer, &QTimer::timeout, this, [this]() {
        if (std::exchange(m_blockPending, false)) {
            emit valueChanged();
            m_blockTimer.start();
        }
    });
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
    connect(this, &MeterPlot::maximumChanged, this, &MeterPlot::titleChanged);
    connect(this, &MeterPlot::interpolatedChanged, this, &MeterPlot::titleChanged);
    connect(this, &MeterPlot::maximumChanged, this, &MeterPlot::valueChanged);
    connect(this, &MeterPlot::interpolatedChanged, this, &MeterPlot::valueChanged);
    connect(this, &MeterPlot::modeChanged, this, &MeterPlot::valueChanged);
    connect(this, &MeterPlot::curveChanged, this, [this]() { m_leq.reset(); });
    connect(this, &MeterPlot::typeChanged, this, [this]() { m_leq.reset(); });
    for (const auto signal : {&MeterPlot::typeChanged, &MeterPlot::curveChanged, &MeterPlot::timeChanged})
        connect(this, signal, this, &MeterPlot::profileChanged);
    connect(this, &MeterPlot::maximumChanged, this, &MeterPlot::profileChanged);
    connect(this, &MeterPlot::interpolatedChanged, this, &MeterPlot::profileChanged);
    connect(this, &MeterPlot::rulesChanged, this, &MeterPlot::profileChanged);
    connect(this, &MeterPlot::profileChanged, this, [this]() { emit thresholdChanged(threshold()); });
    connect(this, &MeterPlot::rulesChanged, this, &MeterPlot::choicesChanged);
    connect(this, &MeterPlot::thresholdChanged, this, [this]() {
        if (m_settings)
            m_settings->setValue(QStringLiteral("threshold"), m_threshold);
    });
    connect(this, &MeterPlot::measurementsModeChanged, this, &MeterPlot::choicesChanged);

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
            connect(m_source.get(), &Abstract::Source::beforeDestroy, this, &MeterPlot::resetSource,
                    Qt::DirectConnection);
            connect(m_source.get(), &Abstract::Source::nameChanged, this, &MeterPlot::sourceNameChanged);
            connect(m_source.get(), &Abstract::Source::activeChanged, this, &MeterPlot::updateLevelResponse);
            connect(m_source.get(), &Abstract::Source::splCorrectionChanged, this, &MeterPlot::valueChanged);
            const auto liveIndex = m_source->metaObject()->indexOfSignal("liveLevelsReady()");
            if (liveIndex >= 0)
                connect(m_source.get(), m_source->metaObject()->method(liveIndex), this,
                        metaObject()->method(metaObject()->indexOfSlot("sourceReadyRead()")));
            const auto cursorIndex = m_source->metaObject()->indexOfSignal("cursorMoved()");
            if (cursorIndex >= 0)
                connect(m_source.get(), m_source->metaObject()->method(cursorIndex), this,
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
        emit sourceChanged(sourceId);
        emit valueChanged();
    }
}

QString MeterPlot::title() const
{
    const auto max = maximumAvailable() && maximum();
    switch (m_type) {
    case Time:
    case Gain:
    case Delay:
    case THDN:
        return typeName();
    case Crest:
        return typeName() + " " + curveName() + " " + timeName();
    case Leq:
        return ("L" + curveName() + "eq " + (max ? "Max " : "") + (leqTotal() ? QString{} : timeName())).simplified();
    case LeqRaster:
        return ("L" + curveName() + "eq Raster " + (max ? "Max " : "") + timeName()).simplified();
    case LE:
        return "L" + curveName() + "E";
    case LEX:
        return "L" + curveName() + "EX,8h";
    default:
        return typeName() + " " + modeName() + " " + curveName() + " " + timeName() + (max ? " max" : "");
    }
}

QString MeterPlot::titleDetail() const
{
    // The detector and the Leq window are qualifiers of the reading, not part
    // of its name, so they sit on their own line under the title.
    const auto response = m_source ? m_source->property("levelResponse") : QVariant{};
    const auto detector = !response.isValid()                      ? QString{}
                          : response.toInt() == Meter::Exponential ? tr("exponential")
                                                                   : tr("moving average");
    switch (m_type) {
    case Leq:
        return leqTotal() ? tr("since start") : tr("rolling");
    case Peak:
        return maximum() && m_interpolated ? tr("interpolated") : detector;
    case LE:
        return tr("sound exposure");
    case LEX:
        return tr("8 h normalized exposure");
    case LeqRaster:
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
    emit valueChanged();
    emit titleChanged();
}

QString MeterPlot::value() const
{
    if (m_type == Time)
        return timeValue();
    if (!m_source) {
        return "";
    }
    if (m_source->property("levelResponse").isValid() && !m_source->active())
        return tr("unavailable");
    switch (m_type) {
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
    return m_source && (m_type == Leq || m_type == LeqRaster || m_type == LE || m_type == LEX) &&
           m_source->property("levelResponse").toInt() == Meter::Exponential;
}

math::Leq::LiveValue MeterPlot::liveLeq() const
{
    auto result = m_type == LeqRaster ? m_source->liveLeqWindow(curve(), rasterMinutes())
                                      : m_source->liveLeq(curve(), timeName());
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

QString MeterPlot::statisticStatus() const
{
    const auto value = reading();
    const auto exponential = m_source->property("levelResponse").toInt() == Meter::Exponential;
    if (std::isnan(value.value)) {
        if (value.historical)
            return m_type == Leq && maximum() ? tr("No full %1 window recorded").arg(timeName().trimmed())
                                              : tr("No valid recorded value");
        if (!exponential)
            return tr("Select exponential Fast / Slow in the input settings");
        if (m_type == Leq && maximum())
            return tr("No full %1 window yet").arg(timeName().trimmed());
        return tr("Waiting for a valid measurement");
    }
    if (!value.valid)
        return tr("Invalid input · not usable for assessment");
    const auto elapsed = formatElapsed(value.observedSeconds);
    if (!std::isnan(value.atSeconds)) {
        // A History cursor selects the value; it is a replay of the archive, not an assessment.
        const auto at = tr("At %1").arg(formatElapsed(value.atSeconds));
        switch (m_type) {
        case LeqRaster:
            return value.complete ? tr("%1 · complete %2 window").arg(at, timeName().trimmed())
                                  : tr("%1 · %2 of the %3 window observed").arg(at, elapsed, timeName().trimmed());
        case Leq:
        case LE:
        case LEX:
            return tr("%1 · since start").arg(at);
        default:
            return tr("%1 · maximum so far").arg(at);
        }
    }
    switch (m_type) {
    case LeqRaster: {
        const auto window = timeName().trimmed();
        if (value.historical)
            return value.complete ? tr("Recorded maximum · complete %1 windows").arg(window)
                                  : tr("Recorded maximum · partial %1 window, observed time only").arg(window);
        return value.complete ? tr("Highest complete %1 window").arg(window)
                              : tr("Highest observed · partial %1 window").arg(window);
    }
    case Leq:
        if (maximum() && !leqTotal())
            return value.historical ? tr("Recorded maximum")
                   : value.complete ? tr("Highest full window since start")
                                    : tr("No full %1 window yet · highest observed").arg(timeName().trimmed());
        [[fallthrough]];
    case LE:
    case LEX:
        return value.historical ? tr("Whole recording · %1").arg(elapsed) : tr("Since start · %1").arg(elapsed);
    default:
        return value.historical ? tr("Recorded maximum") : tr("Maximum since start · %1").arg(elapsed);
    }
}

QString MeterPlot::statusText() const
{
    if (!m_source)
        return {};
    if (usesStatistic())
        return statisticStatus();
    if (needsCursor())
        return tr("Move the mouse over the timeline");
    if (m_type == LeqRaster && !sampleEnergyLeq())
        return tr("Select exponential Fast / Slow in the input settings");
    if (m_type == RMS) {
        const auto at = m_source->cursorLevelSeconds(curve());
        return std::isnan(at) ? QString{} : tr("At %1").arg(formatElapsed(at));
    }
    if (!sampleEnergyLeq())
        return {};
    const auto live = liveLeq();
    if (m_type == Leq && !std::isnan(live.atSeconds))
        return live.complete
                   ? tr("At %1 · %2 window").arg(formatElapsed(live.atSeconds), timeName().trimmed())
                   : tr("At %1 · no full %2 window yet").arg(formatElapsed(live.atSeconds), timeName().trimmed());
    if (m_type == LeqRaster) {
        if (std::isnan(live.windowDb))
            return live.windowSeconds > 0 ? tr("No value: clock discontinuity in this window")
                                          : tr("Waiting for timed audio");
        const auto window = timeName().trimmed();
        if (!std::isnan(live.atSeconds)) {
            const auto at = tr("At %1").arg(formatElapsed(live.atSeconds));
            return live.windowComplete
                       ? tr("%1 · complete %2 window").arg(at, window)
                       : tr("%1 · %2 of the %3 window observed").arg(at, formatElapsed(live.windowSeconds), window);
        }
        if (!live.windowValid)
            return tr("Invalid input in this window · %1 observed").arg(formatElapsed(live.windowSeconds));
        return (live.windowCovered ? tr("Elapsed: %1 / %2") : tr("Observed: %1 / %2"))
            .arg(formatElapsed(live.windowSeconds), window);
    }
    if (std::isnan(live.db))
        return tr("Waiting for audio");
    return live.complete ? QString{}
                         : tr("Provisional: %1 / %2").arg(formatElapsed(live.seconds), m_leq.timeName().trimmed());
}

QString MeterPlot::indication() const
{
    if (value().isEmpty() || value() == tr("unavailable") || value() == "N/A" || needsCursor())
        return "unknown";
    if (m_type != LeqRaster || maximum())
        return {};
    if (!sampleEnergyLeq() || curve() != Weighting::A)
        return "unknown";
    const auto live = liveLeq();
    if (!std::isnan(live.atSeconds))
        return {};
    if (live.windowSeconds <= 0 || std::isnan(live.windowDb))
        return "unknown";
    switch (live.budget(threshold() - SPL_OFFSET - m_source->splCorrection(curve()))) {
    case math::Leq::LiveValue::Safe:
        return "green";
    case math::Leq::LiveValue::Reduce:
        return "yellow";
    case math::Leq::LiveValue::Exhausted:
        return "red";
    default:
        return "unknown";
    }
}

QString MeterPlot::previewText() const
{
    if (m_type != LeqRaster || maximum() || !sampleEnergyLeq() || curve() != Weighting::A)
        return {};
    const auto live = liveLeq();
    if (!std::isnan(live.atSeconds))
        return {};
    if (!live.windowEndUtcMs)
        return std::isnan(live.db) ? tr("Window forecast: waiting for audio")
                                   : tr("Window forecast: timing unavailable");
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
    if (m_type != LeqRaster || maximum() || !sampleEnergyLeq() || curve() != Weighting::A)
        return {};
    const auto live = liveLeq();
    if (!std::isnan(live.atSeconds))
        return {};
    if (!live.windowEndUtcMs || std::isnan(live.projectedEndDb))
        return {};
    switch (live.budget(threshold() - SPL_OFFSET - m_source->splCorrection(curve()))) {
    case math::Leq::LiveValue::Safe:
        return tr("Below forecast limit");
    case math::Leq::LiveValue::Reduce:
        return tr("Reduce level");
    case math::Leq::LiveValue::Exhausted:
        return tr("Energy budget exhausted");
    default:
        return tr("Earlier exposure unknown");
    }
}

QString MeterPlot::budget() const
{
    if (m_type != LeqRaster || maximum() || !sampleEnergyLeq() || curve() != Weighting::A)
        return {};
    const auto live = liveLeq();
    if (!std::isnan(live.atSeconds))
        return {};
    if (!live.windowEndUtcMs || std::isnan(live.projectedEndDb))
        return {};
    switch (live.budget(threshold() - SPL_OFFSET - m_source->splCorrection(curve()))) {
    case math::Leq::LiveValue::Safe:
        return "safe";
    case math::Leq::LiveValue::Reduce:
        return "reduce";
    case math::Leq::LiveValue::Exhausted:
        return "exhausted";
    default:
        return "unknown";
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

float MeterPlot::displayOffset() const
{
    return mode() == SPL ? SPL_OFFSET + m_source->splCorrection(curve()) : 0;
}

bool MeterPlot::leqTotal() const
{
    return m_type == Leq && m_leqTotal;
}

bool MeterPlot::needsCursor() const
{
    // Time-weighted levels and rolling windows of a recording exist at a time, not for the whole recording.
    if (!m_historyMode || !m_source)
        return false;
    if (m_type == RMS)
        return !usesStatistic() && std::isnan(m_source->cursorLevelSeconds(curve()));
    if (m_type == Leq)
        return !usesStatistic() && std::isnan(liveLeq().atSeconds);
    if (m_type == LeqRaster)
        return !usesStatistic() && std::isnan(liveLeq().atSeconds);
    return false;
}

bool MeterPlot::atCursor() const
{
    if (!m_source)
        return false;
    if (usesStatistic())
        return !std::isnan(reading().atSeconds);
    if (m_type == RMS)
        return !std::isnan(m_source->cursorLevelSeconds(curve()));
    return (m_type == Leq || m_type == LeqRaster) && sampleEnergyLeq() && !std::isnan(liveLeq().atSeconds);
}

bool MeterPlot::usesStatistic() const
{
    switch (m_type) {
    case LE:
    case LEX:
        return true;
    case Leq:
        return m_leqTotal || maximum();
    case RMS:
    case Peak:
    case LeqRaster:
        return maximum();
    default:
        return false;
    }
}

Abstract::StatisticReading MeterPlot::reading() const
{
    using Abstract::LevelStatistic;
    switch (m_type) {
    case RMS:
        return m_source->levelStatistic(LevelStatistic::Maximum, curve(), time(), 0);
    case Peak:
        return m_source->levelStatistic(m_interpolated ? LevelStatistic::InterpolatedPeak : LevelStatistic::SampledPeak,
                                        curve(), Meter::Fast, 0);
    case Leq:
        if (!m_leqTotal) {
            const auto minutes = timeName().trimmed().split(' ').first().toUInt();
            return m_source->levelStatistic(LevelStatistic::LeqMaximum, curve(), Meter::Fast, minutes);
        }
        [[fallthrough]];
    case LE:
    case LEX:
        return m_source->levelStatistic(LevelStatistic::Leq, curve(), Meter::Fast, 0);
    case LeqRaster:
        return m_source->levelStatistic(LevelStatistic::RasterMaximum, curve(), Meter::Fast, rasterMinutes());
    default:
        return {};
    }
}

QString MeterPlot::dBValue() const
{
    double level = 0;
    if (usesStatistic()) {
        const auto value = reading();
        level = value.value + displayOffset();
        if (m_type == LE || m_type == LEX) {
            if (value.observedSeconds <= 0)
                return tr("unavailable");
            level = m_type == LE ? math::Leq::exposureLevel(level, value.observedSeconds)
                                 : math::Leq::lex8h(level, value.observedSeconds);
        }
    } else if (needsCursor()) {
        // Not unavailable: the value exists once the cursor selects a time.
        return QString::fromUtf8("\u2014");
    } else {
        switch (m_type) {
        case RMS:
            level = displayOffset() + m_source->level(curve(), time());
            break;
        case Peak:
            level = displayOffset() + m_source->peak(curve(), time());
            break;
        case Crest:
            level = m_source->peak(curve(), time()) - m_source->level(curve(), time());
            break;
        case Leq:
            level = m_source->currentLeq(curve(), timeName(), m_leq).db + displayOffset();
            break;
        case LeqRaster:
            level = sampleEnergyLeq() ? liveLeq().windowDb + displayOffset() : std::numeric_limits<double>::quiet_NaN();
            break;
        case Gain:
            level = m_source->level(Weighting::Z, Meter::Slow) - m_source->referenceLevel();
            break;
        default:
            qDebug() << "not db value";
            Q_ASSERT(false);
            return "";
        }
    }

    if (std::isnan(level) || level == std::numeric_limits<double>::infinity())
        return tr("unavailable");
    return QString("%1").arg(level, 0, 'f', 1);
}

QString MeterPlot::timeValue() const
{
    return QTime::currentTime().toString("HH:mm");
}

QString MeterPlot::thdnValue() const
{
    auto level = m_source->level(Weighting::Curve::Z, Meter::Time::Slow) - m_source->referenceLevel(); //Ref: Z Slow
    if (!std::isfinite(level) && level != -std::numeric_limits<float>::infinity())
        return tr("unavailable");
    level = 100 * std::pow(10, level / 20);
    if (!std::isfinite(level))
        return tr("unavailable");
    if (level < 1) {
        return QString("%1").arg(level * 10, 0, 'f', 1) + QString::fromUtf8("‰");
    } else {
        return QString("%1\%").arg(level, 0, 'f', 1);
    }
}

QString MeterPlot::delayValue() const
{
    if (auto inputSource = std::dynamic_pointer_cast<InputSource>(m_source)) {
        auto delay = inputSource->estimatedDelta();
        if (!inputSource->sampleRate())
            return QString("N/A");
        return QString("%1").arg(delay * 1000.f / inputSource->sampleRate(), 0, 'f', 1);
    }
    if (auto inputSource = std::dynamic_pointer_cast<remote::InputItem>(m_source)) {
        if (!inputSource->hasEstimatedDelay() || !inputSource->sampleRate())
            return QString("N/A");
        return QString("%1").arg(inputSource->estimatedDelta() * 1000.0 / inputSource->sampleRate(), 0, 'f', 1);
    }
    return QString("N/A");
}

bool MeterPlot::maximum() const
{
    // The peak of a recorded archive is only known as a recorded maximum.
    return m_maximum || (m_historyMode && m_type == Peak);
}

void MeterPlot::setMaximum(bool maximum)
{
    if (m_maximum == maximum)
        return;
    m_maximum = maximum;
    emit maximumChanged(m_maximum);
}

bool MeterPlot::maximumAvailable() const
{
    if (m_historyMode && m_type == Peak)
        return false;
    return m_type == RMS || m_type == Peak || m_type == LeqRaster || (m_type == Leq && !m_leqTotal);
}

bool MeterPlot::interpolated() const
{
    return m_interpolated;
}

void MeterPlot::setInterpolated(bool interpolated)
{
    if (m_interpolated == interpolated)
        return;
    m_interpolated = interpolated;
    emit interpolatedChanged(m_interpolated);
}

bool MeterPlot::resettable() const
{
    return usesStatistic() && m_source && m_source->canResetLevelStatistics();
}

void MeterPlot::reset()
{
    if (m_source && m_source->resetLevelStatistics())
        emit valueChanged();
}

bool MeterPlot::historyMode() const
{
    return m_historyMode;
}

void MeterPlot::setHistoryMode(bool historyMode)
{
    if (m_historyMode == historyMode)
        return;
    m_historyMode = historyMode;
    if (m_historyMode && !getAvailableTypes().contains(typeName()))
        setType(RMS);
    if (m_historyMode && !getAvailableTimes().contains(m_rasterTime) && m_type == LeqRaster)
        m_rasterTime = QStringLiteral(" 30 min");
    emit historyModeChanged();
    emit measurementsModeChanged();
    emit titleChanged();
    emit valueChanged();
}

bool MeterPlot::measurementsMode() const
{
    return m_measurementsMode;
}

void MeterPlot::setMeasurementsMode(bool measurementsMode)
{
    if (m_measurementsMode == measurementsMode)
        return;
    m_measurementsMode = measurementsMode;
    if (m_measurementsMode) {
        setMode(SPL);
        if (!getAvailableTypes().contains(typeName()))
            setType(RMS);
    }
    emit measurementsModeChanged();
}

QVariantList MeterPlot::rules() const
{
    return m_rules;
}

QList<workspace::ProfileRule> MeterPlot::ruleEntries() const
{
    QList<workspace::ProfileRule> result;
    result.reserve(m_rules.size());
    for (const auto& entry : m_rules)
        result.append(workspace::ProfileRule::fromVariantMap(entry.toMap()));
    return result;
}

void MeterPlot::setRuleEntries(const QList<workspace::ProfileRule>& rules)
{
    QVariantList result;
    result.reserve(rules.size());
    for (const auto& rule : rules)
        result.append(rule.toVariantMap());
    setRules(result);
}

void MeterPlot::setRules(const QVariantList& rules)
{
    if (m_rules == rules)
        return;
    m_rules = rules;
    m_profileRules.clear();
    for (const auto& entry : rules) {
        const auto rule = entry.toMap();
        const auto meter = assessment::meterConfiguration(rule.value(QStringLiteral("metric")).toString(),
                                                          rule.value(QStringLiteral("windowMinutes")).toInt());
        bool limitValid = false;
        const auto limit = rule.value(QStringLiteral("limitDb")).toFloat(&limitValid);
        if (meter.isEmpty() || !limitValid)
            continue;
        m_profileRules.push_back({rule.value(QStringLiteral("label"), rule.value(QStringLiteral("metric"))).toString(),
                                  limit, meter.value("type").toString(), meter.value("curve").toString(),
                                  meter.value("time").toString(), meter.value("maximum").toBool(),
                                  meter.value("interpolated").toBool()});
    }
    emit rulesChanged();
}

bool MeterPlot::matches(const ProfileRule& rule) const
{
    if (rule.type != typeName() || rule.curve != curveName())
        return false;
    switch (m_type) {
    case RMS:
        return rule.time == timeName() && maximum() == rule.maximum;
    case Peak:
        // The peak window does not change the maximum.
        return maximum() == rule.maximum && (!maximum() || m_interpolated == rule.interpolated) &&
               (maximum() || rule.time == timeName());
    case Leq:
    case LeqRaster:
        // The limit applies to every window; the current window and the
        // highest window are both readings of the rule.
        return rule.time == timeName();
    default:
        return true;
    }
}

const MeterPlot::ProfileRule* MeterPlot::matchedRule() const
{
    for (const auto& rule : m_profileRules) {
        if (matches(rule))
            return &rule;
    }
    return nullptr;
}

bool MeterPlot::profileMatched() const
{
    return matchedRule();
}

QString MeterPlot::profileLabel() const
{
    const auto* rule = matchedRule();
    return rule ? rule->label : QString{};
}

QString MeterPlot::profileName() const
{
    if (!m_profileName.isEmpty())
        return m_profileName;
    for (const auto& entry : m_rules) {
        const auto name = entry.toMap().value(QStringLiteral("profileName")).toString();
        if (!name.isEmpty())
            return name;
    }
    return {};
}

void MeterPlot::setProfileName(const QString& profileName)
{
    if (m_profileName == profileName)
        return;
    m_profileName = profileName;
    emit profileNameChanged();
}

QStringList MeterPlot::profileChoices() const
{
    QStringList choices;
    for (const auto& rule : m_profileRules)
        choices << rule.label;
    return choices;
}

void MeterPlot::applyRule(const ProfileRule& rule)
{
    setType(rule.type);
    setCurve(rule.curve);
    if (!rule.time.isEmpty())
        setTime(rule.time);
    setMaximum(rule.maximum);
    setInterpolated(rule.interpolated);
    setMode(SPL);
}

QStringList MeterPlot::choices() const
{
    QStringList list;
    for (const auto& rule : m_profileRules)
        list << QStringLiteral("● ") + rule.label;
    return list + getAvailableTypes();
}

int MeterPlot::choiceIndex() const
{
    if (const auto* rule = matchedRule())
        return int(rule - m_profileRules.data());
    const auto index = getAvailableTypes().indexOf(typeName());
    return index < 0 ? -1 : int(m_profileRules.size() + std::size_t(index));
}

void MeterPlot::applyChoice(int index)
{
    if (index < 0)
        return;
    if (std::size_t(index) < m_profileRules.size()) {
        applyRule(m_profileRules[std::size_t(index)]);
        return;
    }
    const auto types = getAvailableTypes();
    const auto typeIndex = index - qsizetype(m_profileRules.size());
    if (typeIndex < types.size())
        setType(types[typeIndex]);
}

int MeterPlot::nearestProfileChoice() const
{
    int closest = -1;
    int closestScore = -1;
    for (std::size_t index = 0; index < m_profileRules.size(); ++index) {
        const auto& rule = m_profileRules[index];
        const int score =
            (rule.type == typeName() ? 4 : 0) + (rule.curve == curveName() ? 2 : 0) + (rule.time == timeName() ? 1 : 0);
        if (score > closestScore) {
            closest = int(index);
            closestScore = score;
        }
    }
    return closest;
}

void MeterPlot::setSettings(Settings* newSettings)
{
    if (m_settings == newSettings)
        return;
    m_settings = newSettings;

    setSource(m_settings->reactValue<MeterPlot, QUuid>("source", this, &MeterPlot::sourceChanged, source()).toUuid());
    setCurve(
        m_settings->reactValue<MeterPlot, QString>("curve", this, &MeterPlot::curveChanged, curveName()).toString());
    setType(m_settings->reactValue<MeterPlot, QString>("type", this, &MeterPlot::typeChanged, typeName()).toString());
    setTime(m_settings->reactValue<MeterPlot, QString>("time", this, &MeterPlot::timeChanged, timeName()).toString());
    setMode(m_settings->reactValue<MeterPlot, Chart::LevelObject::Mode>("mode", this, &MeterPlot::modeChanged, mode())
                .toInt());
    // A matched tile shows the rule's limit; the saved threshold stays the tile's own.
    setThreshold(m_settings->value(QStringLiteral("threshold"), m_threshold).toFloat());
    setPause(m_settings->reactValue<MeterPlot, bool>("pause", this, &MeterPlot::pauseChanged, pause()).toBool());
    setMaximum(
        m_settings->reactValue<MeterPlot, bool>("maximum", this, &MeterPlot::maximumChanged, maximum()).toBool());
    setInterpolated(
        m_settings->reactValue<MeterPlot, bool>("interpolated", this, &MeterPlot::interpolatedChanged, interpolated())
            .toBool());
    if (m_measurementsMode)
        setMode(SPL);
}

SourceList* MeterPlot::sourceList() const
{
    return m_sourceList;
}

void MeterPlot::setSourceList(SourceList* sourceList)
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
    // A tile showing a profile rule uses the rule's limit.
    const auto* rule = matchedRule();
    return rule ? rule->limit : m_threshold;
}

void MeterPlot::setThreshold(float threshold)
{
    if (!qFuzzyCompare(m_threshold, threshold)) {
        m_threshold = threshold;
        emit thresholdChanged(this->threshold());
    }
}

QStringList MeterPlot::getAvailableTypes() const
{
    // Level and Leq types first, then the analysis-only types.
    static const Type order[] = {RMS, Peak, Leq, LeqRaster, LE, LEX, Crest, Time, THDN, Gain, Delay};
    QStringList typeList;
    for (const auto type : order) {
        if (m_measurementsMode && (type == THDN || type == Gain || type == Delay))
            continue;
        // A recorded archive has neither a clock reading nor a crest factor.
        if (m_historyMode && (type == Time || type == Crest))
            continue;
        typeList << m_typesMap.at(type);
    }
    return typeList;
}

QStringList MeterPlot::getAvailableTimes() const
{
    switch (m_type) {
    case Type::Leq: {
        auto times = math::Leq::availableTimes();
        times << math::Leq::totalTimeName();
        return times;
    }
    case Type::LeqRaster:
        // A recording archives the clock windows its profiles use, which are the 30-minute ones.
        return m_historyMode ? QStringList{QStringLiteral(" 30 min")} : rasterTimes();
    case Type::LE:
    case Type::LEX:
    case Type::Time:
    case Type::THDN:
    case Type::Gain:
    case Type::Delay:
        return QStringList{};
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
        return m_leqTotal ? math::Leq::totalTimeName() : m_leq.timeName();
    case Type::LeqRaster:
        return m_rasterTime;
    default:
        break;
    }
    return LevelObject::timeName();
}

void MeterPlot::setTime(const QString& time)
{
    switch (m_type) {
    case LeqRaster:
        if (m_rasterTime != time && getAvailableTimes().contains(time)) {
            m_rasterTime = time;
            emit timeChanged(timeName());
            emit valueChanged();
        }
        break;
    case Leq:
        if (time == math::Leq::totalTimeName()) {
            if (m_leqTotal)
                break;
            m_leqTotal = true;
        } else if (math::Leq::availableTimes().contains(time)) {
            m_leqTotal = false;
            m_leq.setTime(time);
        } else {
            break;
        }
        emit timeChanged(timeName());
        break;
    default:
        LevelObject::setTime(time);
        break;
    }
}

void MeterPlot::updateThreshold()
{
    if (matchedRule())
        return;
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
    setSource(QUuid{});
}

void MeterPlot::sourceReadyRead()
{
    const auto changed = [this]() {
        if (m_blockTimer.isActive()) {
            m_blockPending = true;
            return;
        }
        emit valueChanged();
        m_blockTimer.start();
    };
    switch (m_type) {
    case RMS:
    case Peak:
    case Crest:
    case THDN:
    case Gain:
    case Delay:
        changed();
        break;
    case Leq:
    case LeqRaster:
    case LE:
    case LEX:
        if (m_source && m_source->property("levelResponse").toInt() == Meter::Exponential)
            changed();
        break;
    case Time: { /*ignore*/
    }
    }
}

void MeterPlot::timeReadyRead()
{
    if (m_type == Leq || m_type == LeqRaster || m_type == LE || m_type == LEX) {
        if (m_source && m_source->active() && m_type == Leq &&
            m_source->property("levelResponse").toInt() != Meter::Exponential)
            m_leq.addOneSecondValue(m_source->level(curve(), Meter::Time::Fast));
        emit valueChanged();
    } else if (m_type == Time) {
        emit valueChanged();
    }
}

const MeterPlot::Type& MeterPlot::type() const
{
    return m_type;
}

QString MeterPlot::typeName() const noexcept
{
    try {
        return m_typesMap.at(m_type);
    } catch (const std::out_of_range&) {
    }

    return "";
}

void MeterPlot::setType(const Type& type)
{
    if (m_type == type)
        return;
    m_type = type;

    emit typeChanged(typeName());
    emit valueChanged();
    emit titleChanged();
    emit timeChanged(timeName());

    if (m_type == Time || m_type == Leq || m_type == LeqRaster || m_type == LE || m_type == LEX) {
        m_timer.start();
    } else {
        m_timer.stop();
    }
}

void MeterPlot::setType(const QString& type)
{
    for (const auto& entry : m_typesMap) {
        if (entry.second == type) {
            setType(entry.first);
            return;
        }
    }
}

} // namespace chart
