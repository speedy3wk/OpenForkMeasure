#include "autoshotanalysis.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <vector>

#include "source/sourcelist.h"
#include "model/targettrace.h"
#include "math/systemtuning.h"
#include "source/equalizer.h"
#include "source/filtersource.h"
#include "source/stored.h"
#include "source/union.h"

namespace {

constexpr float TOP_SUB_MAX_DELAY_MS = 10;

QString decibels(double value)
{
    return QString::number(value, 'f', 1);
}

AutoShotAnalysis::Outcome failure(const QString &reason)
{
    return {false, reason};
}

AutoShotAnalysis::Outcome success(const QString &result)
{
    return {true, result};
}

} // namespace

AutoShotAnalysis::Outcome AutoShotAnalysis::alignTopSub(SourceList &sources, const Shared::Source &topSource,
                                                         const Shared::Source &subSource, double crossoverLow,
                                                         double crossoverHigh)
{
    auto top = std::dynamic_pointer_cast<Stored>(topSource);
    auto sub = std::dynamic_pointer_cast<Stored>(subSource);
    if (!top || !sub || top->sampleRate() != sub->sampleRate() ||
            top->frequencyDomainSize() != sub->frequencyDomainSize())
        return failure(tr("The top and sub captures are not comparable."));

    std::vector<math::tuning::AlignmentBin> bins;
    for (unsigned i = 0; i < top->frequencyDomainSize(); ++i) {
        const auto frequency = top->frequency(i);
        const auto subFrequency = sub->frequency(i);
        if (!std::isfinite(frequency) || !std::isfinite(subFrequency) ||
                std::abs(frequency - subFrequency) > std::max(1e-4f, frequency * 1e-5f))
            return failure(tr("The top and sub captures use different frequency grids."));
        if (frequency < crossoverLow || frequency > crossoverHigh)
            continue;
        bins.push_back({frequency, top->phase(i) * top->magnitudeRaw(i), sub->phase(i) * sub->magnitudeRaw(i),
                        std::min(top->coherence(i), sub->coherence(i))});
    }
    const auto alignment = math::tuning::alignTopSub(bins, float(crossoverLow), float(crossoverHigh),
                                                     TOP_SUB_MAX_DELAY_MS);
    if (!alignment.valid)
        return failure(tr("Not enough coherent data between %1 and %2 Hz to align top and sub. "
                          "Raise the test level or reduce the noise and repeat.")
                       .arg(crossoverLow).arg(crossoverHigh));

    auto suggestedSub = std::dynamic_pointer_cast<Stored>(sub->clone());
    if (alignment.delayMs >= 0)
        suggestedSub->setDelay(sub->delay() + alignment.delayMs);
    suggestedSub->setPolarity(alignment.invertSub != sub->polarity());
    suggestedSub->setName(tr("Sub (suggested)"));
    suggestedSub->setActive(true);
    const Shared::Source suggestedSubSource(std::static_pointer_cast<Abstract::Source>(suggestedSub));
    sources.appendItem(suggestedSubSource, true);

    Shared::Source predictedTopSource = topSource;
    if (alignment.delayMs < 0) {
        auto suggestedTop = std::dynamic_pointer_cast<Stored>(top->clone());
        suggestedTop->setDelay(top->delay() - alignment.delayMs);
        suggestedTop->setName(tr("Top (suggested)"));
        suggestedTop->setActive(true);
        predictedTopSource = std::static_pointer_cast<Abstract::Source>(suggestedTop);
        sources.appendItem(predictedTopSource, true);
    }

    if (auto sum = std::dynamic_pointer_cast<Union>(sources.addUnion())) {
        sum->setAutoName(false);
        sum->setCount(2);
        sum->setOperation(Union::Summation);
        sum->setType(Union::Vector);
        sum->setSource(0, predictedTopSource);
        sum->setSource(1, suggestedSubSource);
        sum->setName(tr("Top + sub (predicted)"));
    }

    const auto delay = QString::number(std::abs(alignment.delayMs), 'f', 2);
    return success((alignment.delayMs >= 0 ? tr("Delay the sub by %1 ms.") : tr("Delay the top by %1 ms.")).arg(delay) +
                   QLatin1Char(' ') +
                   (alignment.invertSub ? tr("Invert the sub polarity.") : tr("Keep the sub polarity.")) +
                   QLatin1Char('\n') +
                   tr("Summation %1–%2 Hz: now %3 dB, suggested %4 dB (0 dB = ideal in-phase sum at the measured magnitudes). "
                      "Remaining phase difference: %5°.")
                       .arg(crossoverLow).arg(crossoverHigh)
                       .arg(decibels(alignment.currentSummationDb), decibels(alignment.summationDb))
                       .arg(qRound(alignment.phaseDifferenceDeg)) +
                   QLatin1Char('\n') +
                   tr("Check the phase traces: in a narrow band, delays one period apart can sum similarly."));
}

AutoShotAnalysis::Outcome AutoShotAnalysis::delayChange(const Shared::Source &main,
                                                         const Shared::Source &delaySpeaker,
                                                         long mainDelay, long speakerArrival)
{
    if (!main || !delaySpeaker || main->sampleRate() != delaySpeaker->sampleRate())
        return failure(tr("The arrival captures use different sample rates."));

    const auto sampleRate = delaySpeaker->sampleRate();
    const auto mainMs = 1000.0 * mainDelay / sampleRate;
    const auto differenceMs = 1000.0 * (speakerArrival - mainDelay) / sampleRate;
    auto result = tr("Main system arrival: %1 ms (applied to the input).").arg(QString::number(mainMs, 'f', 2)) +
                  QLatin1Char('\n') +
                  (differenceMs <= 0 ? tr("The delay speaker arrives %1 ms earlier than the main system here.")
                                     : tr("The delay speaker arrives %1 ms later than the main system here."))
                      .arg(QString::number(std::abs(differenceMs), 'f', 2)) +
                  QLatin1Char('\n') +
                  tr("Change the delay speaker's processor delay by %1 ms to align it with the main system at this position.")
                      .arg(QString::number(-differenceMs, 'f', 2));
    if (differenceMs > 0)
        result += QLatin1Char(' ') + tr("A negative change reduces its existing delay; without one, the main system needs more delay instead.");
    return success(result);
}

AutoShotAnalysis::Outcome AutoShotAnalysis::spatialAverage(SourceList &sources,
                                                            const QList<Shared::Source> &captures)
{
    auto average = std::dynamic_pointer_cast<Union>(sources.addUnion());
    if (!average)
        return failure(tr("The spatial average could not be created."));
    average->setAutoName(false);
    average->setCount(int(captures.size()));
    average->setOperation(Union::Avg);
    average->setType(Union::Power);
    for (int i = 0; i < captures.size(); ++i)
        average->setSource(i, captures[i]);
    average->setName(tr("Spatial average (%1)").arg(captures.size()));
    return success(tr("%1 positions stored and power-averaged.").arg(captures.size()));
}

AutoShotAnalysis::Outcome AutoShotAnalysis::proposeEq(SourceList &sources, const Shared::Source &source,
                                                       double lowHz, double highHz)
{
    if (!source || !source->frequencyDomainSize())
        return failure(tr("The selected trace has no frequency data."));

    std::vector<math::tuning::EqPoint> points;
    source->lock();
    points.reserve(source->frequencyDomainSize());
    for (unsigned i = 0; i < source->frequencyDomainSize(); ++i)
        points.push_back({source->frequency(i), source->magnitude(i), source->coherence(i)});
    source->unlock();

    math::tuning::EqLimits limits;
    limits.lowHz = float(lowHz);
    limits.highHz = float(highHz);
    std::vector<QPointF> target;
    auto *trace = TargetTrace::getInstance();
    if (trace && trace->show() && trace->active()) {
        std::lock_guard<std::mutex> guard(trace->mutex());
        target = trace->points();
        limits.toleranceDb = std::max(0.5f, float(trace->width() / 2));
    }

    const auto proposal = math::tuning::proposeEq(points, target, limits);
    if (!proposal.valid)
        return failure(tr("Only %1 of %2 bands between %3 and %4 Hz reach coherence %5; no EQ was proposed. "
                          "Improve the signal-to-noise ratio and repeat.")
                       .arg(proposal.validBands).arg(proposal.bands).arg(lowHz).arg(highHz)
                       .arg(limits.minimumCoherence));

    const auto targetName = target.empty() ? tr("flat") : tr("the target trace");
    if (proposal.filters.empty()) {
        if (proposal.withinTolerance)
            return success(tr("The 1/6-octave-smoothed response shape of “%1” is within ±%2 dB of %3 over the "
                              "evaluated coherent bands; broadband level offset %4 dB was excluded. No filters are needed.")
                           .arg(source->name(), decibels(limits.toleranceDb), targetName,
                                decibels(proposal.levelOffsetDb)));
        return success(tr("No eligible filters were generated for “%1” against %2. "
                          "The maximum remaining shape deviation over evaluated coherent 1/6-octave-smoothed "
                          "bands is %3 dB at %4 Hz; broadband level offset %5 dB was excluded, and narrow dips "
                          "are not boosted.")
                       .arg(source->name(), targetName, decibels(proposal.worstResidualDb))
                       .arg(qRound(proposal.worstResidualHz)).arg(decibels(proposal.levelOffsetDb)));
    }

    if (auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(sources.addEqualizer())) {
        equalizer->setSampleRate(source->sampleRate());
        equalizer->setSize(unsigned(proposal.filters.size()));
        for (unsigned i = 0; i < proposal.filters.size(); ++i) {
            if (auto filter = std::dynamic_pointer_cast<FilterSource>(equalizer->sourceList()->get(int(i)))) {
                filter->setCornerFrequency(proposal.filters[i].frequency);
                filter->setGain(proposal.filters[i].gainDb);
                filter->setQ(proposal.filters[i].q);
            }
        }
        equalizer->setName(tr("EQ proposal for %1").arg(source->name()));
    }
    QStringList lines;
    lines << tr("EQ proposal for “%1” against %2:").arg(source->name(), targetName);
    for (const auto &filter : proposal.filters) {
        lines << tr("• %1 Hz, %2 dB, Q %3").arg(qRound(filter.frequency))
                     .arg(decibels(filter.gainDb), QString::number(filter.q, 'f', 1));
    }
    lines << tr("Shape deviation (RMS over coherent 1/6-octave-smoothed bands, %1–%2 Hz; broadband level offset excluded): %3 dB → %4 dB.")
                 .arg(lowHz).arg(highHz).arg(decibels(proposal.initialRmsDb), decibels(proposal.residualRmsDb));
    lines << tr("Ignored broadband offset %1 dB: set it with the system gain, not with the EQ.")
                 .arg(decibels(proposal.levelOffsetDb));
    lines << tr("This is a proposal: listen and measure again before applying it.");
    return success(lines.join(QLatin1Char('\n')));
}
