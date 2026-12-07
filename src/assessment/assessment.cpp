#include "assessment.h"
#include "assessmenttext.h"
#include "math/dose.h"
#include "math/leq.h"
#include "math/locationcorrection.h"

#include <QSet>
#include <QFile>
#include <QJsonDocument>
#include <QJsonParseError>
#include <cmath>
#include <limits>

namespace assessment
{

namespace
{

struct MetricDescriptor {
    const char* id;
    const char* label; // A symbol; null when the label is the sentence `labelText`
    const char* unit;
    const char* correction;
    const char* basis;
    bool customRule;
    bool audienceRule;
    bool recordingAvailable;
    bool observationAvailable;
    EventTriggerMetric eventTrigger = EventTriggerMetric::Unavailable;
    Text labelText = Text::Count;
};

constexpr MetricDescriptor metricDescriptors[] = {
    {"leqADb", "LAeq", "dB(A)", "A", "recording", true, true, true, true},
    {"leqCDb", "LCeq", "dB(C)", "C", "recording", true, false, true, false},
    {"leqZDb", "LZeq", "dB(Z)", "", "recording", true, false, true, false},
    {"sampledPeakCDb", nullptr, "dB(C)", "C", "recording-maximum", true, false, true, false,
     EventTriggerMetric::SampledPeakC, Text::MetricSampledPeakC},
    {"fastMaximumADb", nullptr, "dB(A)", "A", "recording-maximum", true, true, true, false,
     EventTriggerMetric::Unavailable, Text::MetricFastMaximumA},
    {"slowMaximumADb", nullptr, "dB(A)", "A", "recording-maximum", true, true, true, false,
     EventTriggerMetric::Unavailable, Text::MetricSlowMaximumA},
    {"impulseMaximumADb", nullptr, "dB(A)", "A", "recording-maximum", true, false, false, false,
     EventTriggerMetric::Unavailable, Text::MetricImpulseMaximumA},
    {"laeDb", "LAE", "dB(A)", "A", "recording-exposure", true, false, true, false},
    {"lex8hDb", nullptr, "dB(A)", "A", "recording-contribution", true, false, true, false,
     EventTriggerMetric::Unavailable, Text::MetricLex8hContribution},
    {"clock30mA", "LAeq 30 min", "dB(A)", "A", "clock-30-minute", true, true, true, false,
     EventTriggerMetric::ClockLeqA},
    {"clock30mC", "LCeq 30 min", "dB(C)", "C", "clock-30-minute", true, true, true, false,
     EventTriggerMetric::ClockLeqC},
    {"lcpeakInterpolatedEstimateDb", "LCpeak", "dB(C)", "C", "recording-maximum", true, true, true, false,
     EventTriggerMetric::InterpolatedPeakC},
    {"rollingLeqADb", nullptr, "dB(A)", "A", "sliding", true, true, true, false, EventTriggerMetric::SlidingLeqA,
     Text::MetricRollingLeqA},
    {"rollingLeqCDb", nullptr, "dB(C)", "C", "sliding", true, true, true, false, EventTriggerMetric::SlidingLeqC,
     Text::MetricRollingLeqC},
    {"twaDb", nullptr, "dB(A)", "A", "recording-dose", false, false, true, false, EventTriggerMetric::Unavailable,
     Text::MetricTwaDosimeter}};

QString metricLabel(const MetricDescriptor& descriptor)
{
    return descriptor.labelText == Text::Count ? QString::fromLatin1(descriptor.label) : sentence(descriptor.labelText);
}

bool occupationalMetric(const QString& metric)
{
    return metric == QLatin1StringView("twaDb") || metric == QLatin1StringView("lex8hDb") ||
           metric == QLatin1StringView("lcpeakInterpolatedEstimateDb") || metric == QLatin1StringView("slowMaximumADb");
}

bool occupationalProfile(const QJsonObject& profile)
{
    return profile.value("kind") == QJsonValue("occupational");
}

double occupationalLimitDb(const QJsonObject& rule)
{
    return rule.contains("thresholdPa") ? 20.0 * std::log10(rule.value("thresholdPa").toDouble() / 20e-6)
                                        : rule.value("limitDb").toDouble();
}

bool dosimeterSettings(const QJsonValue& value, math::DosimeterSettings& settings)
{
    const auto object = value.toObject();
    const auto number = [&](const char* key, double& target) {
        const auto entry = object.value(QLatin1StringView(key));
        target = entry.toDouble();
        return entry.isDouble() && std::isfinite(target);
    };
    return value.isObject() && number("criterionLevelDb", settings.criterionLevelDb) &&
           number("criterionHours", settings.criterionHours) && number("exchangeRateDb", settings.exchangeRateDb) &&
           number("thresholdDb", settings.thresholdDb) && number("twaLog10FactorDb", settings.twaLog10FactorDb) &&
           settings.valid();
}

QString doseId(const math::DosimeterSettings& settings)
{
    const auto index = math::occupationalDoseIndex(settings);
    return index ? QString::fromLatin1(math::occupationalDoses[*index].id) : QString();
}

QJsonValue lex8hContribution(const QJsonObject& point)
{
    const auto leq = point.value("leqADb");
    const double seconds =
        point.value("durationSeconds").isDouble()
            ? point.value("durationSeconds").toDouble()
            : point.value("weightedASamples").toString().toDouble() / point.value("sampleRate").toDouble();
    if (leq == QJsonValue("-inf"))
        return leq;
    if (!leq.isDouble() || !std::isfinite(leq.toDouble()) || !(seconds > 0) || !std::isfinite(seconds))
        return QJsonValue::Null;
    return math::Leq::lex8h(leq.toDouble(), seconds);
}

const MetricDescriptor* metricDescriptor(const QString& id)
{
    for (const auto& metric : metricDescriptors)
        if (id == QLatin1StringView(metric.id))
            return &metric;
    return nullptr;
}

QJsonValue locationCorrectionDb(const QJsonObject& location, const QString& curve)
{
    if (location.value("enabled") == QJsonValue(false))
        return QJsonValue(0);
    const auto correction = math::LocationCorrection::fromJson(location);
    if (curve.isEmpty())
        return QJsonValue(0);
    for (const auto parsed : Weighting::allCurves)
        if (Weighting::curveName(parsed) == curve)
            return QJsonValue(correction.correctionDb(parsed));
    return QJsonValue(QJsonValue::Null);
}

QJsonArray embeddedProfiles();

QJsonObject customProfile()
{
    return {{"id", "custom"},
            {"name", "Custom / long-term monitoring"},
            {"scope", "User-configured thresholds only; no regulatory compliance claim."},
            {"source", ""},
            {"revision", 2},
            {"validation", "reference-only"},
            {"assessmentRules", QJsonArray{}}};
}

bool level(const QJsonValue& value, double& result)
{
    if (value.isString() && value.toString() == "-inf") {
        result = -std::numeric_limits<double>::infinity();
        return true;
    }
    if (!value.isDouble() || !std::isfinite(value.toDouble()))
        return false;
    result = value.toDouble();
    return true;
}

QJsonValue jsonLevel(double value)
{
    return std::isinf(value) && value < 0 ? QJsonValue("-inf") : QJsonValue(value);
}

bool sampleCount(const QJsonValue& value)
{
    if (!value.isString())
        return false;
    bool ok = false;
    value.toString().toULongLong(&ok);
    return ok;
}

// Clipping is not an evidence problem: the measured energy and peaks remain valid lower bounds.
QString evidenceProblem(const QJsonObject& point)
{
    if (!point.value("inputComplete").isBool() || !point.value("inputComplete").toBool())
        return sentence(Text::RecordingNotWholeInput);
    const auto duration = point.value("durationSeconds");
    if (!duration.isDouble() || !std::isfinite(duration.toDouble()) || duration.toDouble() <= 0)
        return sentence(Text::RecordingNoDuration);
    if (!sampleCount(point.value("clippedSamples")))
        return sentence(Text::ClippingCountUnknown);
    if (point.value("invalidSamples") != QJsonValue("0"))
        return sentence(Text::InputInvalidSamples);
    if (point.value("missingSamples") != QJsonValue("0"))
        return sentence(Text::InputSignalMissing);
    return {};
}

// Rolling-window rules compare the highest full window of the recording; the window
// comes from the archive's profile levels, like the clock windows.
bool rollingMetric(const MetricDescriptor* descriptor)
{
    return descriptor && QLatin1StringView(descriptor->basis) == QLatin1StringView("sliding");
}

struct RollingReading {
    QJsonValue maximum = QJsonValue::Null;
    QJsonValue current = QJsonValue::Null;
    bool exact = true;
    QString reason;
};

RollingReading rollingReading(const QJsonObject& point, const QJsonObject& rule)
{
    RollingReading reading;
    const auto* descriptor = metricDescriptor(rule.value("metric").toString());
    const auto minutes = rule.value("windowMinutes").toInt();
    const auto window =
        descriptor
            ? point.value("profileLevels")
                  .toObject()
                  .value(QStringLiteral("rolling%1m%2").arg(minutes).arg(QLatin1StringView(descriptor->correction)))
                  .toObject()
            : QJsonObject();
    double value = 0.0;
    if (window.isEmpty()) {
        reading.reason = sentence(Text::RollingWindowUnavailable);
    } else if (level(window.value("maximumFullDb"), value)) {
        reading.maximum = jsonLevel(value);
        reading.exact = window.value("maximumFullWindowExact").toBool(true);
    } else {
        reading.reason = sentence(Text::NoCompleteRollingWindow, {QString::number(minutes)});
    }
    if (window.value("valid").toBool() && window.value("fullWindow").toBool() &&
        level(window.value("currentDb"), value))
        reading.current = jsonLevel(value);
    return reading;
}

QString rollingLabel(const QJsonObject& rule, const MetricDescriptor& descriptor)
{
    return sentence(Text::RollingLeqWindow,
                    {QString::fromLatin1(descriptor.correction), QString::number(rule.value("windowMinutes").toInt())});
}

bool clipped(const QJsonObject& point)
{
    return point.value("clippedSamples") != QJsonValue("0");
}

QJsonObject measuredMetrics(const QJsonObject& point, bool usable)
{
    QJsonObject result;
    for (const auto& descriptor : metricDescriptors) {
        if (!descriptor.customRule)
            continue;
        const auto metric = QString::fromLatin1(descriptor.id);
        if (metric == "laeDb" || metric == "lex8hDb" || rollingMetric(&descriptor))
            continue;
        double value;
        const auto source =
            QLatin1StringView(descriptor.basis) == "clock-30-minute"
                ? point.value("profileLevels").toObject().value(metric).toObject().value("maximumCompleteDb")
                : point.value(metric);
        result.insert(metric, usable && level(source, value) ? jsonLevel(value) : QJsonValue(QJsonValue::Null));
    }
    double aDb = 0.0;
    if (usable && level(point.value("leqADb"), aDb)) {
        const double seconds = point.value("durationSeconds").toDouble();
        result.insert("laeDb", jsonLevel(math::Leq::exposureLevel(aDb, seconds)));
        result.insert("lex8hDb", jsonLevel(math::Leq::lex8h(aDb, seconds)));
    } else {
        result.insert("laeDb", QJsonValue::Null);
        result.insert("lex8hDb", QJsonValue::Null);
    }
    return result;
}

QString profileProblem(const QJsonObject& profile, bool& custom, QJsonArray& rules)
{
    custom = profile.value("id").toString() == "custom";
    if (profile.value("revision").toDouble() >= 3) {
        for (const auto& entry : embeddedProfiles()) {
            if (entry.toObject() == profile) {
                rules = profile.value("assessmentRules").toArray();
                return {};
            }
        }
        return sentence(Text::ProfileRevisionMismatch);
    }
    if (!profile.value("revision").isDouble() || profile.value("revision").toDouble() != 2.0)
        return sentence(Text::ProfileRevisionUnknown);
    if (!custom)
        return sentence(Text::ProfileUnsupported);
    if (!profile.value("assessmentRules").isArray())
        return sentence(Text::RulesInvalid);
    rules = profile.value("assessmentRules").toArray();
    if (rules.isEmpty())
        return sentence(Text::NoLimits);
    if (!profile.value("source").isString() || profile.value("source").toString().trimmed().isEmpty())
        return sentence(Text::CustomSourceRequired);
    QSet<QString> ids;
    for (const auto& entry : rules) {
        if (!entry.isObject())
            return sentence(Text::CustomRuleInvalid);
        const auto rule = entry.toObject();
        const auto id = rule.value("id").toString();
        const auto* metric = metricDescriptor(rule.value("metric").toString());
        if (id.trimmed().isEmpty() || ids.contains(id) || !metric || !metric->customRule ||
            !rule.value("limitDb").isDouble() || !std::isfinite(rule.value("limitDb").toDouble()) ||
            (rule.value("comparison") != "less-or-equal" && rule.value("comparison") != "less-than"))
            return sentence(Text::CustomRuleFields);
        if (rollingMetric(metric)) {
            const auto minutes = rule.value("windowMinutes");
            const auto whole = minutes.toInt(-1);
            if (!minutes.isDouble() || minutes.toDouble() != whole || whole <= 0 ||
                !math::Leq::supportsWindowMinutes(unsigned(whole)))
                return sentence(Text::RollingWindowLength);
        }
        ids.insert(id);
    }
    return {};
}

enum class Verdict { Unknown, Under, Warning, Over };

// Traffic light of a clock-window rule. Red needs certain evidence: a complete
// window over the limit or observed energy that alone, spread over the whole
// 30 minutes, exceeds it. A running window below that is provisional; yellow
// marks the warning level or a remaining energy budget below the current level.
Verdict clockWindowVerdict(QJsonObject& rule, const QJsonObject& window, double correctionDb, bool clippedInput)
{
    const auto limit = rule.value("limitDb").toDouble();
    const auto comparison = rule.value("comparison").toString();
    const auto corrected = [&](const char* key, double& value) {
        if (!level(window.value(QLatin1StringView(key)), value))
            return false;
        value += correctionDb;
        return true;
    };
    const auto finish = [&](Verdict verdict, const QString& reason) {
        rule["status"] = verdict == Verdict::Over      ? "over-limit"
                         : verdict == Verdict::Warning ? "warning"
                         : verdict == Verdict::Under   ? "under-limit"
                                                       : "not-assessable";
        if (!reason.isEmpty())
            rule["reason"] = reason;
        return verdict;
    };
    rule["window"] = window;
    rule["coverageNote"] = sentence(Text::ClockWindowCoverage);
    rule["currentDb"] = QJsonValue::Null;
    rule["observedDb"] = QJsonValue::Null;
    rule["lowerBoundDb"] = QJsonValue::Null;
    rule["remainingBudgetDb"] = QJsonValue::Null;
    rule["provisional"] = false;
    const bool valid = window.value("valid").toBool();
    rule["windowIncomplete"] = !valid;
    double completeDb = 0, certainDb = 0, runningDb = 0, currentLowerDb = 0;
    const bool hasComplete = corrected("maximumCompleteDb", completeDb);
    bool hasCertain = corrected("maximumLowerBoundDb", certainDb);
    if (hasComplete && (!hasCertain || completeDb >= certainDb)) {
        certainDb = completeDb;
        hasCertain = true;
    }
    const bool running = valid && corrected("currentDb", runningDb);
    const bool hasCurrentLower = corrected("currentLowerBoundDb", currentLowerDb);
    if (running)
        rule["currentDb"] = jsonLevel(runningDb);
    if (hasCurrentLower)
        rule["lowerBoundDb"] = jsonLevel(currentLowerDb);
    if (hasCertain) {
        const auto exceeded = exceedsLimit(certainDb, limit, comparison);
        if (!exceeded)
            return finish(Verdict::Unknown, sentence(Text::LimitComparisonInvalid));
        if (*exceeded) {
            rule["observedDb"] = jsonLevel(certainDb);
            const bool fromComplete = hasComplete && certainDb == completeDb;
            rule["assessedWindow"] = fromComplete ? "complete" : "observed-energy";
            return finish(Verdict::Over, clippedInput   ? sentence(Text::ClippedOverLimit)
                                         : fromComplete ? sentence(Text::CompleteWindowOverLimit)
                                                        : sentence(Text::ObservedEnergyOverLimit));
        }
    }
    if (!valid)
        return finish(Verdict::Unknown, window.value("currentBasis") == QJsonValue("invalid-input") ||
                                                window.contains("maximumCompleteDb")
                                            ? sentence(Text::WindowUncertain)
                                            : sentence(Text::WaitingForLevels));
    if (!running && !hasComplete)
        return finish(Verdict::Unknown, sentence(Text::WaitingForLevels));
    rule["observedDb"] = jsonLevel(hasComplete ? completeDb : runningDb);
    rule["assessedWindow"] = hasComplete ? "complete" : "running";
    if (clippedInput)
        return finish(Verdict::Unknown, sentence(Text::ClippedLowerBound));
    const bool provisional = running && !window.value("complete").toBool();
    rule["provisional"] = provisional;
    bool atRisk = false;
    if (provisional) {
        double remaining = 0;
        if (level(window.value("currentRemainingSeconds"), remaining) && remaining >= 0 && hasCurrentLower) {
            if (remaining > 0) {
                const double budget = std::pow(10.0, limit / 10.0) - std::pow(10.0, currentLowerDb / 10.0);
                const double budgetDb = budget > 0 ? 10.0 * std::log10(budget * 1800.0 / remaining)
                                                   : -std::numeric_limits<double>::infinity();
                rule["remainingBudgetDb"] = jsonLevel(budgetDb);
                // Same forecast as the live Leq raster: the recent minute continues
                // until the window ends; without it the running mean continues.
                double recentDb = 0;
                atRisk = budgetDb < (corrected("recentDb", recentDb) ? recentDb : runningDb);
            }
        } else {
            atRisk = exceedsLimit(runningDb, limit, comparison).value_or(false);
        }
    }
    const bool nearLimit =
        rule.value("warningDb").isDouble() && ((hasComplete && completeDb >= rule.value("warningDb").toDouble()) ||
                                               (running && runningDb >= rule.value("warningDb").toDouble()));
    if (atRisk || nearLimit)
        return finish(Verdict::Warning, atRisk        ? sentence(Text::RunningWindowAtRisk)
                                        : provisional ? sentence(Text::RunningWindowProvisional)
                                                      : QString());
    // Only a completed window establishes compliance; a running one alone stays open.
    return finish(hasComplete ? Verdict::Under : Verdict::Unknown,
                  provisional ? sentence(Text::RunningWindowProvisional) : QString());
}

struct PointFlags {
    bool over = false;
    bool warning = false;
    bool unknown = false;
    bool provisional = false;
};

const char* statusText(const PointFlags& flags)
{
    return flags.over ? "over-limit" : flags.unknown ? "not-assessable" : flags.warning ? "warning" : "under-limit";
}

QString pointReason(const QString& problem, bool lowerBound)
{
    return !problem.isEmpty() ? problem : lowerBound ? sentence(Text::ClippedLevelsLowerBounds) : QString();
}

struct AudienceRuleContext {
    const QJsonObject& point;
    const QString& problem;
    const QJsonObject& corrections;
    bool lowerBound;
    QString locationProblem;
    QJsonValue correctionDb;
};

void audienceWindowRule(QJsonObject& rule, const QString& metric, const AudienceRuleContext& context, PointFlags& flags)
{
    const auto window = context.point.value("profileLevels").toObject().value(metric).toObject();
    auto verdict = Verdict::Unknown;
    if (context.locationProblem.isEmpty())
        verdict = clockWindowVerdict(rule, window, context.correctionDb.toDouble(), context.lowerBound);
    if (!context.locationProblem.isEmpty() || (!context.problem.isEmpty() && verdict != Verdict::Over)) {
        rule["status"] = "not-assessable";
        rule["reason"] = !context.problem.isEmpty() ? context.problem : context.locationProblem;
        rule["observedDb"] = QJsonValue::Null;
        rule["currentDb"] = QJsonValue::Null;
        verdict = Verdict::Unknown;
    }
    flags.over |= verdict == Verdict::Over;
    flags.warning |= verdict == Verdict::Warning;
    flags.unknown |= verdict == Verdict::Unknown || rule.value("windowIncomplete").toBool();
    flags.provisional |= rule.value("provisional").toBool();
}

// Compares the corrected level with the rule limit; returns the reason when no verdict is possible.
QString audienceLimitComparison(QJsonObject& rule, double value, bool lowerBound, PointFlags& flags)
{
    const auto exceeded = exceedsLimit(value, rule.value("limitDb").toDouble(), rule.value("comparison").toString());
    if (!exceeded)
        return sentence(Text::LimitComparisonInvalid);
    rule["observedDb"] = jsonLevel(value);
    if (lowerBound) {
        if (!*exceeded)
            return sentence(Text::ClippedLowerBound);
        rule["status"] = "over-limit";
        rule["reason"] = sentence(Text::ClippedOverLimit);
        flags.over = true;
        return {};
    }
    const bool nearLimit = rule.value("warningDb").isDouble() && value >= rule.value("warningDb").toDouble();
    rule["status"] = *exceeded ? "over-limit" : nearLimit ? "warning" : "under-limit";
    flags.over |= *exceeded;
    flags.warning |= nearLimit;
    return {};
}

void audienceLevelRule(QJsonObject& rule, const QString& metric, const MetricDescriptor* descriptor,
                       const AudienceRuleContext& context, PointFlags& flags)
{
    const bool rolling = rollingMetric(descriptor);
    const auto reading = rolling ? rollingReading(context.point, rule) : RollingReading{};
    const auto observed = rolling ? reading.maximum : context.point.value(metric);
    QString reason = context.problem;
    double value = 0;
    if (reason.isEmpty())
        reason = context.locationProblem;
    if (reason.isEmpty() && !level(observed, value))
        reason = rolling ? reading.reason : sentence(Text::WaitingForLevels);
    if (rolling)
        rule["assessmentBasis"] = reading.exact ? "maximum-full-window" : "maximum-enclosing-full-window";
    rule["observedDb"] = QJsonValue::Null;
    rule["currentDb"] = QJsonValue::Null;
    rule["status"] = "not-assessable";
    double currentDb;
    if (context.problem.isEmpty() && context.locationProblem.isEmpty() &&
        level(rolling ? reading.current : observed, currentDb))
        rule["currentDb"] = jsonLevel(currentDb + context.correctionDb.toDouble());
    if (reason.isEmpty()) {
        value += context.correctionDb.toDouble();
        reason = audienceLimitComparison(rule, value, context.lowerBound, flags);
    }
    if (!reason.isEmpty()) {
        rule["reason"] = reason;
        flags.unknown = true;
    }
}

QJsonObject audienceRuleResult(const QJsonObject& profile, QJsonObject rule, AudienceRuleContext context,
                               PointFlags& flags)
{
    const auto metric = rule.value("metric").toString();
    if (context.corrections.value("enabled") == QJsonValue(true) && !rule.contains("correction"))
        rule["correction"] = correctionCurve(metric);
    const auto* descriptor = metricDescriptor(metric);
    context.correctionDb = locationCorrectionDb(context.corrections, rule.value("correction").toString());
    context.locationProblem = validateAudienceLocation(context.corrections);
    rule["correctionDb"] = context.correctionDb;
    rule["profileRevision"] = profile.value("revision");
    rule["profileSource"] = profile.value("source");
    if (context.lowerBound)
        rule["lowerBound"] = true;
    if (descriptor && QLatin1StringView(descriptor->basis) == "clock-30-minute")
        audienceWindowRule(rule, metric, context, flags);
    else
        audienceLevelRule(rule, metric, descriptor, context, flags);
    return rule;
}

QJsonObject audiencePointResult(const QJsonObject& profile, const QJsonObject& point, PointFlags& flags)
{
    const auto problem = evidenceProblem(point);
    const bool lowerBound = problem.isEmpty() && clipped(point);
    const auto corrections = point.value("audienceLocation").toObject();
    QJsonArray comparisons;
    flags.unknown = !problem.isEmpty();
    for (const auto& ruleValue : profile.value("assessmentRules").toArray()) {
        comparisons.append(audienceRuleResult(profile, ruleValue.toObject(),
                                              {point, problem, corrections, lowerBound, {}, {}}, flags));
    }
    return QJsonObject{{"id", point.value("id")},
                       {"status", statusText(flags)},
                       {"rules", comparisons},
                       {"metrics", measuredMetrics(point, problem.isEmpty())},
                       {"metricsCorrected", false},
                       {"audienceLocation", corrections},
                       {"lowerBound", lowerBound},
                       {"provisional", flags.provisional},
                       {"reason", pointReason(problem, lowerBound)}};
}

QJsonObject evaluateAudience(const QJsonObject& profile, const QJsonArray& points)
{
    QJsonArray results;
    PointFlags total;
    total.unknown = points.isEmpty();
    for (const auto& entry : points) {
        PointFlags flags;
        results.append(audiencePointResult(profile, entry.toObject(), flags));
        total.unknown |= flags.unknown;
        total.over |= flags.over;
        total.warning |= flags.warning;
        total.provisional |= flags.provisional;
    }
    return {{"profile", profile},
            {"points", results},
            {"status", statusText(total)},
            {"incompleteEvidence", total.unknown},
            {"provisional", total.provisional},
            {"scope", sentence(Text::AudienceScope)},
            {"durationBasis", sentence(Text::AudienceDurationBasis)}};
}

// Occupational rules assess the level at the microphone position over the recorded samples only.
// Dose, TWA, LEX,8h and peak values cannot decrease when more of the shift is recorded, so exceeding a rule is
// definitive while an undershoot only states the recorded contribution.
QString occupationalObservedValue(QJsonObject& rule, const QString& metric, const QJsonObject& point,
                                  std::optional<double>& value)
{
    double measured;
    if (metric == "twaDb") {
        math::DosimeterSettings settings;
        const auto id = dosimeterSettings(rule.value("dosimeter"), settings) ? doseId(settings) : QString();
        const auto percent = point.value("noiseDosePercent").toObject().value(id);
        if (id.isEmpty() || !percent.isDouble() || !std::isfinite(percent.toDouble()) || percent.toDouble() < 0)
            return sentence(Text::DoseUnavailable);
        rule["dosePercent"] = percent;
        value = percent.toDouble() > 0
                    ? settings.criterionLevelDb + settings.twaLog10FactorDb * std::log10(percent.toDouble() / 100.0)
                    : -std::numeric_limits<double>::infinity();
    } else if (level(metric == "lex8hDb" ? lex8hContribution(point) : point.value(metric), measured)) {
        value = measured;
    } else {
        return sentence(Text::WaitingForLevels);
    }
    return {};
}

// Returns the reason when the limit comparison is invalid or the lower bound cannot confirm compliance.
QString occupationalLimitVerdict(QJsonObject& rule, const QString& metric, double value, bool lowerBound,
                                 PointFlags& flags)
{
    const bool doseRule = metric == "twaDb";
    const auto exceeded = exceedsLimit(doseRule ? rule.value("dosePercent").toDouble() : value,
                                       rule.value(doseRule ? "doseLimitPercent" : "limitDb").toDouble(),
                                       rule.value("comparison").toString());
    if (!exceeded)
        return sentence(Text::LimitComparisonInvalid);
    const bool action = rule.value("action").toBool();
    if (lowerBound) {
        if (!*exceeded)
            return sentence(Text::ClippedLowerBound);
        rule["status"] = action ? "warning" : "over-limit";
        rule["reason"] = sentence(Text::ClippedOverLimit);
        (action ? flags.warning : flags.over) = true;
    } else if (*exceeded) {
        rule["status"] = action ? "warning" : "over-limit";
        (action ? flags.warning : flags.over) = true;
    } else {
        rule["status"] = "under-limit";
    }
    return {};
}

QJsonObject occupationalRuleResult(const QJsonObject& profile, QJsonObject rule, const QJsonObject& point,
                                   const QString& problem, bool lowerBound, PointFlags& flags)
{
    const auto metric = rule.value("metric").toString();
    QString reason = problem;
    std::optional<double> value;
    rule["limitDb"] = occupationalLimitDb(rule);
    rule["observedDb"] = QJsonValue::Null;
    rule["correctionDb"] = 0;
    rule["occupational"] = true;
    rule["status"] = "not-assessable";
    rule["profileRevision"] = profile.value("revision");
    rule["profileSource"] = profile.value("source");
    if (lowerBound)
        rule["lowerBound"] = true;
    math::DosimeterSettings ruleDosimeter;
    if (metric == "twaDb" && dosimeterSettings(rule.value("dosimeter"), ruleDosimeter) &&
        !doseId(ruleDosimeter).isEmpty())
        rule["doseId"] = doseId(ruleDosimeter);
    if (reason.isEmpty())
        reason = occupationalObservedValue(rule, metric, point, value);
    if (value) {
        rule["observedDb"] = jsonLevel(*value);
        rule["currentDb"] = jsonLevel(*value);
        if (rule.value("requiresHearingProtectionAttenuation").toBool())
            reason = sentence(Text::AttenuationNotSupplied);
        else
            reason = occupationalLimitVerdict(rule, metric, *value, lowerBound, flags);
    }
    if (!reason.isEmpty()) {
        rule["reason"] = reason;
        flags.unknown = true;
    }
    return rule;
}

QString occupationalScope(const QJsonObject& profile)
{
    return sentence(profile.value("id") == "eu-2003-10-ec" ? Text::OccupationalScopeEu : Text::OccupationalScope);
}

QJsonObject occupationalPointResult(const QJsonObject& profile, const QJsonObject& point, PointFlags& flags)
{
    const auto problem = evidenceProblem(point);
    const bool lowerBound = problem.isEmpty() && clipped(point);
    QJsonArray comparisons;
    flags.unknown = !problem.isEmpty();
    for (const auto& rule : profile.value("assessmentRules").toArray())
        comparisons.append(occupationalRuleResult(profile, rule.toObject(), point, problem, lowerBound, flags));
    return QJsonObject{{"id", point.value("id")},
                       {"status", statusText(flags)},
                       {"rules", comparisons},
                       {"metrics", measuredMetrics(point, problem.isEmpty())},
                       {"metricsCorrected", false},
                       {"lowerBound", lowerBound},
                       {"reason", pointReason(problem, lowerBound)}};
}

QJsonObject evaluateOccupational(const QJsonObject& profile, const QJsonArray& points)
{
    QJsonArray results;
    PointFlags total;
    total.unknown = points.isEmpty();
    for (const auto& entry : points) {
        PointFlags flags;
        results.append(occupationalPointResult(profile, entry.toObject(), flags));
        total.unknown |= flags.unknown;
        total.over |= flags.over;
        total.warning |= flags.warning;
    }
    return {{"profile", profile},
            {"points", results},
            {"status", statusText(total)},
            {"incompleteEvidence", total.unknown},
            {"scope", occupationalScope(profile)},
            {"durationBasis", sentence(Text::OccupationalDurationBasis)}};
}

} // namespace

namespace
{

QJsonArray embeddedProfiles()
{
    static const QJsonArray catalog = [] {
        QFile file(QStringLiteral(":/measurement/profiles/catalog.json"));
        if (!file.open(QIODevice::ReadOnly))
            qFatal("Cannot open the measurement profile catalog.");
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(file.readAll(), &error);
        if (error.error != QJsonParseError::NoError || !document.isArray())
            qFatal("The measurement profile catalog is invalid JSON.");
        auto result = document.array();
        QSet<QString> ids;
        for (const auto& entry : result) {
            const auto p = entry.toObject();
            const auto id = p.value("id").toString();
            const auto revision = p.value("revision").toDouble();
            const auto key = id + "/" + QString::number(revision);
            if (id.isEmpty() || ids.contains(key) || !p.value("revision").isDouble() || revision < 3 ||
                revision > 100000 || std::floor(revision) != revision ||
                (p.value("kind") != "audience" && p.value("kind") != "occupational") ||
                p.value("name").toString().isEmpty() || p.value("source").toString().isEmpty() ||
                p.value("assessmentRules").toArray().isEmpty())
                qFatal("The measurement profile catalog contains an invalid profile.");
            ids.insert(key);
            QSet<QString> ruleIds;
            for (const auto& value : p.value("assessmentRules").toArray()) {
                const auto rule = value.toObject();
                const auto ruleId = rule.value("id").toString();
                const auto curve = rule.value("correction").toString();
                const auto* metric = metricDescriptor(rule.value("metric").toString());
                if (occupationalProfile(p)) {
                    math::DosimeterSettings settings;
                    const bool dose = rule.value("metric") == "twaDb";
                    if (ruleId.isEmpty() || ruleIds.contains(ruleId) || !metric ||
                        !occupationalMetric(rule.value("metric").toString()) || !rule.value("limitDb").isDouble() ||
                        !std::isfinite(rule.value("limitDb").toDouble()) ||
                        (rule.value("comparison") != "less-or-equal" && rule.value("comparison") != "less-than") ||
                        rule.contains("correction") || rule.contains("warningDb") ||
                        (rule.contains("action") && !rule.value("action").isBool()) ||
                        (rule.contains("requiresHearingProtectionAttenuation") &&
                         !rule.value("requiresHearingProtectionAttenuation").isBool()) ||
                        (rule.contains("thresholdPa") &&
                         (!rule.value("thresholdPa").isDouble() || !(rule.value("thresholdPa").toDouble() > 0) ||
                          std::abs(20.0 * std::log10(rule.value("thresholdPa").toDouble() / 20e-6) -
                                   rule.value("limitDb").toDouble()) > 0.0005)) ||
                        dose != rule.contains("dosimeter") ||
                        (dose && (!rule.value("doseLimitPercent").isDouble() ||
                                  !(rule.value("doseLimitPercent").toDouble() > 0))) ||
                        (dose && (!dosimeterSettings(rule.value("dosimeter"), settings) || doseId(settings).isEmpty() ||
                                  (settings.criterionLevelDb != rule.value("limitDb").toDouble() &&
                                   !rule.value("action").toBool()))) ||
                        rule.value("label").toString().isEmpty() || rule.value("unit").toString().isEmpty())
                        qFatal("The measurement profile catalog contains an invalid occupational rule.");
                    ruleIds.insert(ruleId);
                    continue;
                }
                if (ruleId.isEmpty() || ruleIds.contains(ruleId) || !metric || !metric->audienceRule ||
                    !rule.value("limitDb").isDouble() || !std::isfinite(rule.value("limitDb").toDouble()) ||
                    rule.value("comparison") != "less-or-equal" || (curve != "A" && curve != "C") ||
                    curve != QLatin1StringView(metric->correction) ||
                    (rollingMetric(metric) &&
                     (!rule.value("windowMinutes").isDouble() ||
                      !math::Leq::supportsWindowMinutes(unsigned(rule.value("windowMinutes").toInt())) ||
                      rule.value("windowMinutes").toDouble() != rule.value("windowMinutes").toInt())) ||
                    (rule.contains("warningDb") &&
                     (!rule.value("warningDb").isDouble() || !std::isfinite(rule.value("warningDb").toDouble()) ||
                      rule.value("warningDb").toDouble() > rule.value("limitDb").toDouble())) ||
                    rule.value("label").toString().isEmpty() || rule.value("unit").toString().isEmpty())
                    qFatal("The measurement profile catalog contains an invalid rule.");
                ruleIds.insert(ruleId);
            }
        }
        result.append(customProfile());
        return result;
    }();
    return catalog;
}

} // namespace

QJsonArray metricCatalog()
{
    QJsonArray result;
    for (const auto& metric : metricDescriptors) {
        QJsonObject descriptor{{"id", QLatin1StringView(metric.id)},
                               {"label", metricLabel(metric)},
                               {"unit", QLatin1StringView(metric.unit)},
                               {"correction", QLatin1StringView(metric.correction)},
                               {"basis", QLatin1StringView(metric.basis)},
                               {"customRule", metric.customRule},
                               {"audienceRule", metric.audienceRule},
                               {"recordingAvailable", metric.recordingAvailable},
                               {"observationAvailable", metric.observationAvailable}};
        descriptor["eventTriggerAvailable"] = metric.eventTrigger != EventTriggerMetric::Unavailable;
        switch (metric.eventTrigger) {
        case EventTriggerMetric::SampledPeakC:
        case EventTriggerMetric::InterpolatedPeakC:
            descriptor["eventTriggerBasis"] = "current-block";
            break;
        case EventTriggerMetric::SlidingLeqA:
        case EventTriggerMetric::SlidingLeqC:
            descriptor["eventTriggerBasis"] = "complete-sliding-window";
            break;
        case EventTriggerMetric::ClockLeqA:
        case EventTriggerMetric::ClockLeqC:
            descriptor["eventTriggerBasis"] = "completed-clock-window";
            break;
        case EventTriggerMetric::Unavailable:
            break;
        }
        if (metric.observationAvailable)
            descriptor["observationBasis"] = "sliding-1-minute";
        if (rollingMetric(&metric)) {
            descriptor["windowConfiguration"] = "windowMinutes";
            descriptor["assessmentBasis"] = "maximum-full-window-over-whole-intervals";
            QJsonArray options;
            for (const auto minutes : math::Leq::supportedWindowMinutes)
                options.append(int(minutes));
            descriptor["windowOptionsMinutes"] = options;
        }
        result.append(descriptor);
    }
    return result;
}

QStringList availableChartTypes(const QJsonObject& profile)
{
    // Every measurement view shows levels over time, so the numeric readouts and
    // the level history are always available. A spectrum is only offered for an
    // audience profile, where the frequency content explains the level; an
    // occupational profile assesses exposure and has no use for it.
    QStringList types{QStringLiteral("Timeline"), QStringLiteral("Numeric")};
    if (profile.isEmpty() || profile.value("kind").toString() == QLatin1StringView("audience"))
        types.append(QStringLiteral("Spectrogram"));
    return types;
}

QString correctionCurve(const QString& metric)
{
    const auto* descriptor = metricDescriptor(metric);
    return descriptor ? QString::fromLatin1(descriptor->correction) : QString();
}

QJsonObject meterConfiguration(const QString& metric, int windowMinutes)
{
    const auto* descriptor = metricDescriptor(metric);
    if (!descriptor)
        return {};
    const auto correction = QString::fromLatin1(descriptor->correction);
    const auto meter = [&](const char* type, const QString& time, bool maximum = false, bool interpolated = false) {
        return QJsonObject{{"type", QLatin1StringView(type)},
                           {"curve", correction.isEmpty() ? "Z" : correction},
                           {"time", time},
                           {"maximum", maximum},
                           {"interpolated", interpolated}};
    };
    if (metric == "leqADb" || metric == "leqCDb" || metric == "leqZDb")
        return meter("Leq", math::Leq::totalTimeName());
    if (metric == "sampledPeakCDb")
        return meter("Peak", "Fast", true);
    if (metric == "lcpeakInterpolatedEstimateDb")
        return meter("Peak", "Fast", true, true);
    if (metric == "fastMaximumADb")
        return meter("RMS", "Fast", true);
    if (metric == "slowMaximumADb")
        return meter("RMS", "Slow", true);
    if (metric == "laeDb")
        return meter("LE", {});
    if (metric == "lex8hDb")
        return meter("LEX,8h", {});
    if (metric == "clock30mA" || metric == "clock30mC")
        return meter("Leq Raster", math::Leq::windowTimeName(30));
    if (rollingMetric(descriptor) && windowMinutes > 0 && math::Leq::supportsWindowMinutes(unsigned(windowMinutes)))
        return meter("Leq", math::Leq::windowTimeName(unsigned(windowMinutes)), true);
    return {};
}

std::optional<bool> exceedsLimit(double value, double limit, const QString& comparison)
{
    if ((!std::isfinite(value) && !(std::isinf(value) && value < 0)) || !std::isfinite(limit))
        return std::nullopt;
    if (comparison == QLatin1StringView("less-than"))
        return value >= limit;
    if (comparison == QLatin1StringView("less-or-equal"))
        return value > limit;
    return std::nullopt;
}

bool eventTriggerRules(const QJsonObject& profile, const QJsonObject& location, QVector<EventTriggerRule>& rules,
                       QStringList& unavailable, QString& error)
{
    rules.clear();
    unavailable.clear();
    bool custom = false;
    QJsonArray savedRules;
    error = profileProblem(profile, custom, savedRules);
    if (!error.isEmpty())
        return false;
    const bool corrected = !occupationalProfile(profile) && (!custom || location.value("enabled") == QJsonValue(true));
    if (corrected && !(error = validateAudienceLocation(location)).isEmpty())
        return false;
    for (const auto& entry : savedRules) {
        const auto rule = entry.toObject();
        const auto metric = rule.value("metric").toString();
        const auto* descriptor = metricDescriptor(metric);
        if (!descriptor || descriptor->eventTrigger == EventTriggerMetric::Unavailable) {
            unavailable.append(rule.value("id").toString());
            continue;
        }
        const auto correction =
            corrected ? locationCorrectionDb(location, QString::fromLatin1(descriptor->correction)).toDouble() : 0.0;
        rules.append({rule.value("id").toString(), metric, descriptor->eventTrigger,
                      occupationalProfile(profile) ? occupationalLimitDb(rule) : rule.value("limitDb").toDouble(),
                      rule.value("comparison").toString(), correction, rule.value("windowMinutes").toInt()});
    }
    return true;
}

QJsonArray profileCatalog()
{
    QJsonArray result;
    for (const auto& entry : embeddedProfiles()) {
        const auto candidate = entry.toObject();
        qsizetype existing = -1;
        for (qsizetype i = 0; i < result.size(); ++i)
            if (result.at(i).toObject().value("id") == candidate.value("id")) {
                existing = i;
                break;
            }
        if (existing < 0)
            result.append(candidate);
        else if (result.at(existing).toObject().value("revision").toDouble() < candidate.value("revision").toDouble())
            result[existing] = candidate;
    }
    return result;
}

QString validateProfile(const QJsonObject& profile)
{
    bool custom = false;
    QJsonArray rules;
    return profileProblem(profile, custom, rules);
}

QString validateAudienceLocation(const QJsonObject& location)
{
    if (location.contains("enabled") && !location.value("enabled").isBool())
        return sentence(Text::LocationEnabledNotBoolean);
    return validateAudienceLocation(math::LocationCorrection::fromJson(location));
}

QString validateAudienceLocation(const math::LocationCorrection& location)
{
    if (location.measurementLocation.trimmed().isEmpty() || location.referenceLocation.trimmed().isEmpty() ||
        location.method.trimmed().isEmpty())
        return sentence(Text::LocationNotDocumented);
    if (location.method != "direct" && location.method != "transfer")
        return sentence(Text::LocationMethodMissing);
    if (location.method == "direct") {
        if (!location.bands.isEmpty() || location.referenceLocation != location.measurementLocation)
            return sentence(Text::DirectMeasurementCoincident);
    } else {
        if (location.evidence.trimmed().isEmpty())
            return sentence(Text::TransferNotDescribed);
        if (!location.valid())
            return sentence(Text::TransferBandsInvalid);
    }
    return {};
}

namespace
{

bool invalidInputSamples(const QJsonObject& point)
{
    return point.value("levelsValid") == QJsonValue(false) || point.value("invalidSamples").toString() != "0" ||
           point.value("droppedFrames").toString() != "0";
}

QJsonObject occupationalPreview(const QJsonObject& profile, const QJsonObject& rule, const QJsonObject& point,
                                bool current)
{
    const bool observation = point.value("observation").toBool();
    QString reason;
    if (!current)
        reason = "Waiting for current input.";
    else if (observation)
        reason = "Occupational exposure requires a recording.";
    else if (invalidInputSamples(point))
        reason = "The input dropped or delivered invalid samples.";
    PointFlags flags;
    auto preview = occupationalRuleResult(profile, rule, point, reason, clipped(point), flags);
    preview["referenceOnly"] = true;
    if (const auto* descriptor = metricDescriptor(preview.value("metric").toString()))
        preview["basis"] = QString::fromLatin1(descriptor->basis);
    return preview;
}

struct AudiencePreview {
    QString metric;
    const MetricDescriptor* descriptor = nullptr;
    bool windowMetric = false;
    bool rolling = false;
    QJsonObject window;
    RollingReading rollingCurrent;
    QString curve;
    QJsonValue correction;
    bool observation = false;
    bool lowerBound = false;
};

AudiencePreview audiencePreviewState(QJsonObject& rule, const QJsonObject& point)
{
    AudiencePreview state;
    state.metric = rule.value("metric").toString();
    state.descriptor = metricDescriptor(state.metric);
    state.windowMetric = state.descriptor && QLatin1StringView(state.descriptor->basis) == "clock-30-minute";
    state.rolling = rollingMetric(state.descriptor);
    state.window = point.value("profileLevels").toObject().value(state.metric).toObject();
    state.rollingCurrent = state.rolling ? rollingReading(point, rule) : RollingReading{};
    if (point.value("audienceLocation").toObject().value("enabled") == QJsonValue(true) && !rule.contains("correction"))
        rule["correction"] = correctionCurve(rule.value("metric").toString());
    state.curve = rule.value("correction").toString();
    state.correction = locationCorrectionDb(point.value("audienceLocation").toObject(), state.curve);
    state.observation = point.value("observation").toBool();
    state.lowerBound = !state.observation && clipped(point);
    return state;
}

// Also reads the live value of the rule's metric into `value` when it is assessable.
QString audienceNotAssessableReason(const AudiencePreview& state, const QJsonObject& point, bool current, double& value)
{
    if (!current)
        return "Waiting for current input.";
    if (!state.descriptor || (state.observation && !state.descriptor->observationAvailable && !state.windowMetric) ||
        (state.windowMetric && state.window.isEmpty()) || (state.rolling && state.rollingCurrent.current.isNull()))
        return "This metric is unavailable in the current live view.";
    if (!state.observation && invalidInputSamples(point))
        return "The input dropped or delivered invalid samples.";
    if (!state.curve.isEmpty() && (!state.correction.isDouble() || !std::isfinite(state.correction.toDouble())))
        return "The documented location correction is unavailable.";
    if (state.rolling)
        level(state.rollingCurrent.current, value);
    else if (!state.windowMetric && !level(point.value(state.metric), value))
        return "This metric is unavailable in the current live view.";
    return {};
}

void applyAudienceDefaultFields(QJsonObject& rule, const AudiencePreview& state)
{
    if (!rule.contains("label"))
        rule["label"] = state.observation && state.metric == "leqADb" ? QStringLiteral("LAeq 1 min")
                        : state.rolling                               ? rollingLabel(rule, *state.descriptor)
                        : state.descriptor                            ? metricLabel(*state.descriptor)
                                                                      : state.metric;
    if (!rule.contains("unit"))
        rule["unit"] = state.descriptor ? QString::fromLatin1(state.descriptor->unit) : QString();
    if (state.descriptor)
        rule["basis"] = state.observation && state.descriptor->observationAvailable
                            ? QStringLiteral("sliding-1-minute")
                            : QString::fromLatin1(state.descriptor->basis);
}

// Returns the reason the limit comparison is not possible, or an empty string.
QString applyAudienceLimitComparison(QJsonObject& rule, const AudiencePreview& state, double value)
{
    if (state.windowMetric) {
        const auto correctionDb = state.curve.isEmpty() ? 0.0 : state.correction.toDouble();
        if (!rule.value("limitDb").isDouble())
            return sentence(Text::LimitComparisonInvalid);
        clockWindowVerdict(rule, state.window, correctionDb, state.lowerBound);
        return {};
    }
    value += state.curve.isEmpty() ? 0 : state.correction.toDouble();
    const auto exceeded = rule.value("limitDb").isDouble() ? exceedsLimit(value, rule.value("limitDb").toDouble(),
                                                                          rule.value("comparison").toString())
                                                           : std::nullopt;
    if (!exceeded)
        return sentence(Text::LimitComparisonInvalid);
    rule["currentDb"] = jsonLevel(value);
    rule["observedDb"] = jsonLevel(value);
    const bool nearLimit = rule.value("warningDb").isDouble() && value >= rule.value("warningDb").toDouble();
    rule["status"] = *exceeded          ? "over-limit"
                     : state.lowerBound ? "not-assessable"
                     : nearLimit        ? "warning"
                                        : "under-limit";
    if (state.lowerBound)
        return *exceeded ? sentence(Text::ClippedOverLimit) : sentence(Text::ClippedLowerBound);
    return {};
}

QJsonObject audiencePreview(QJsonObject rule, const QJsonObject& point, bool current)
{
    const auto state = audiencePreviewState(rule, point);
    double value = 0;
    QString reason = audienceNotAssessableReason(state, point, current, value);
    rule["currentDb"] = QJsonValue::Null;
    rule["observedDb"] = QJsonValue::Null;
    rule["referenceOnly"] = true;
    rule["correctionDb"] = state.curve.isEmpty()         ? QJsonValue(0)
                           : state.correction.isDouble() ? state.correction
                                                         : QJsonValue(QJsonValue::Null);
    rule["status"] = "not-assessable";
    if (state.lowerBound)
        rule["lowerBound"] = true;
    applyAudienceDefaultFields(rule, state);
    if (reason.isEmpty())
        reason = applyAudienceLimitComparison(rule, state, value);
    if (!reason.isEmpty())
        rule["reason"] = reason;
    return rule;
}

} // namespace

QJsonArray previewRules(const QJsonObject& profile, const QJsonObject& point, bool current)
{
    QJsonArray result;
    const bool occupational = occupationalProfile(profile);
    for (const auto& entry : profile.value("assessmentRules").toArray())
        result.append(occupational ? occupationalPreview(profile, entry.toObject(), point, current)
                                   : audiencePreview(entry.toObject(), point, current));
    return result;
}

QString metricBasis(const QString& metric)
{
    const auto* descriptor = metricDescriptor(metric);
    return descriptor ? QString::fromLatin1(descriptor->basis) : QString();
}

bool usesClockWindows(const QJsonObject& profile)
{
    for (const auto& entry : profile.value("assessmentRules").toArray()) {
        const auto* descriptor = metricDescriptor(entry.toObject().value("metric").toString());
        if (descriptor && QLatin1StringView(descriptor->basis) == QLatin1StringView("clock-30-minute"))
            return true;
    }
    return false;
}

QJsonObject measurementRange(const QJsonObject& profile, const QJsonObject& location, double pascalsPerFullScale)
{
    if (!std::isfinite(pascalsPerFullScale) || pascalsPerFullScale <= 0)
        return {};
    const double clipDb = 20.0 * std::log10(pascalsPerFullScale / 20e-6);
    QJsonArray shortfalls;
    for (const auto& entry : profile.value("assessmentRules").toArray()) {
        const auto rule = entry.toObject();
        const auto metric = rule.value("metric").toString();
        const auto* descriptor = metricDescriptor(metric);
        if (!descriptor || !rule.value("limitDb").isDouble())
            continue;
        const bool peak = metric.contains("Peak", Qt::CaseInsensitive);
        const auto curve = occupationalProfile(profile)  ? QString()
                           : rule.contains("correction") ? rule.value("correction").toString()
                                                         : QString::fromLatin1(descriptor->correction);
        const auto correction = curve.isEmpty() ? QJsonValue(0) : locationCorrectionDb(location, curve);
        const double requiredDb =
            (occupationalProfile(profile) ? occupationalLimitDb(rule) : rule.value("limitDb").toDouble()) -
            correction.toDouble();
        const double availableDb = peak ? clipDb : clipDb - 3.0;
        if (availableDb < requiredDb)
            shortfalls.append(QJsonObject{
                {"label", rule.contains("label") ? rule.value("label").toString() : metricLabel(*descriptor)},
                {"unit", QString::fromLatin1(descriptor->unit)},
                {"limitDb", rule.value("limitDb")},
                {"requiredDb", requiredDb},
                {"availableDb", availableDb}});
    }
    return {{"clipLevelDb", clipDb}, {"sufficient", shortfalls.isEmpty()}, {"shortfalls", shortfalls}};
}

namespace
{

struct Flags {
    bool unknown = false;
    bool over = false;
    bool warning = false;
    bool provisional = false;
};

struct LegacyPoint {
    QJsonObject point;
    QJsonObject location;
    QJsonObject values;
    QString problem;
    QString evidence;
    QString correctionProblem;
    bool lowerBound = false;
    bool locationEnabled = false;
    Flags flags;

    QString reason() const { return !problem.isEmpty() ? problem : !evidence.isEmpty() ? evidence : correctionProblem; }
};

double correctedDb(const LegacyPoint& state, const MetricDescriptor* descriptor, double value)
{
    if (state.locationEnabled && descriptor && *descriptor->correction)
        value += locationCorrectionDb(state.location, QString::fromLatin1(descriptor->correction)).toDouble();
    return value;
}

LegacyPoint legacyPointState(const QJsonValue& entry, const QString& problem)
{
    LegacyPoint state;
    state.problem = problem;
    state.point = entry.toObject();
    state.evidence = evidenceProblem(state.point);
    state.lowerBound = state.evidence.isEmpty() && clipped(state.point);
    state.values = measuredMetrics(state.point, entry.isObject() && state.evidence.isEmpty());
    state.location = state.point.value("audienceLocation").toObject();
    state.locationEnabled = state.location.value("enabled") == QJsonValue(true);
    if (state.locationEnabled) {
        state.correctionProblem = validateAudienceLocation(state.location);
        for (auto it = state.values.begin(); it != state.values.end(); ++it) {
            const auto curve = correctionCurve(it.key());
            double value = 0.0;
            if (!curve.isEmpty() && level(it.value(), value))
                it.value() = state.correctionProblem.isEmpty()
                                 ? jsonLevel(value + locationCorrectionDb(state.location, curve).toDouble())
                                 : QJsonValue(QJsonValue::Null);
        }
    }
    state.flags.unknown = !problem.isEmpty() || !state.evidence.isEmpty() || !entry.isObject();
    return state;
}

QJsonObject legacyComparison(const QJsonObject& profile, const QJsonValue& rule, const LegacyPoint& state)
{
    auto comparison = rule.toObject();
    if (state.locationEnabled) {
        comparison["correction"] = correctionCurve(comparison.value("metric").toString());
        comparison["correctionDb"] = locationCorrectionDb(state.location, comparison.value("correction").toString());
    }
    comparison.insert("profileRevision", profile.value("revision"));
    comparison.insert("profileSource", profile.value("source"));
    const auto* descriptor = metricDescriptor(comparison.value("metric").toString());
    if (descriptor && !comparison.contains("label"))
        comparison["label"] = rollingMetric(descriptor) && comparison.value("windowMinutes").toInt() > 0
                                  ? rollingLabel(comparison, *descriptor)
                                  : metricLabel(*descriptor);
    if (descriptor && !comparison.contains("unit"))
        comparison["unit"] = QString::fromLatin1(descriptor->unit);
    return comparison;
}

void evaluateClockWindowRule(QJsonObject& comparison, LegacyPoint& state, const MetricDescriptor* descriptor,
                             const QString& reason)
{
    const auto window =
        state.point.value("profileLevels").toObject().value(comparison.value("metric").toString()).toObject();
    auto verdict = Verdict::Unknown;
    if (state.problem.isEmpty() && state.correctionProblem.isEmpty())
        verdict = clockWindowVerdict(comparison, window, correctedDb(state, descriptor, 0.0), state.lowerBound);
    if (!reason.isEmpty() && verdict != Verdict::Over) {
        comparison["status"] = "not-assessable";
        comparison["reason"] = reason;
        comparison["observedDb"] = QJsonValue::Null;
        comparison["currentDb"] = QJsonValue::Null;
        verdict = Verdict::Unknown;
    }
    state.flags.over |= verdict == Verdict::Over;
    state.flags.warning |= verdict == Verdict::Warning;
    state.flags.unknown |= verdict == Verdict::Unknown || comparison.value("windowIncomplete").toBool();
    state.flags.provisional |= comparison.value("provisional").toBool();
}

void compareLegacyLimit(QJsonObject& comparison, LegacyPoint& state, const QJsonValue& observed, QString& reason)
{
    double value = 0.0;
    if (reason.isEmpty() && !level(observed, value))
        reason = sentence(Text::ValueUnavailable);
    if (!reason.isEmpty())
        return;
    const auto exceeded =
        exceedsLimit(value, comparison.value("limitDb").toDouble(), comparison.value("comparison").toString());
    if (!exceeded) {
        reason = sentence(Text::LimitComparisonInvalid);
        return;
    }
    comparison["observedDb"] = observed;
    if (state.lowerBound && !*exceeded) {
        reason = sentence(Text::ClippedLowerBound);
        return;
    }
    comparison.insert("status", *exceeded ? "over-limit" : "under-limit");
    if (state.lowerBound)
        comparison.insert("reason", sentence(Text::ClippedOverLimit));
    state.flags.over |= *exceeded;
}

void evaluateLegacyRule(QJsonObject& comparison, LegacyPoint& state)
{
    const auto metric = comparison.value("metric").toString();
    const auto* descriptor = metricDescriptor(metric);
    const bool windowMetric = descriptor && QLatin1StringView(descriptor->basis) == "clock-30-minute";
    const bool rolling = rollingMetric(descriptor);
    const auto reading = rolling ? rollingReading(state.point, comparison) : RollingReading{};
    double rollingValue;
    const auto observed = !rolling ? state.values.value(metric)
                          : level(reading.maximum, rollingValue)
                              ? jsonLevel(correctedDb(state, descriptor, rollingValue))
                              : QJsonValue(QJsonValue::Null);
    comparison.insert("observedDb", observed);
    if (rolling)
        comparison["assessmentBasis"] = reading.exact ? "maximum-full-window" : "maximum-enclosing-full-window";
    comparison.insert("status", "not-assessable");
    if (state.lowerBound)
        comparison["lowerBound"] = true;
    QString reason = state.reason();
    if (windowMetric) {
        evaluateClockWindowRule(comparison, state, descriptor, reason);
        return;
    }
    if (rolling) {
        comparison["currentDb"] = QJsonValue::Null;
        double currentDb;
        if (reason.isEmpty() && level(reading.current, currentDb))
            comparison["currentDb"] = jsonLevel(correctedDb(state, descriptor, currentDb));
        if (reason.isEmpty() && observed.isNull())
            reason = reading.reason;
    }
    compareLegacyLimit(comparison, state, observed, reason);
    if (!reason.isEmpty()) {
        comparison.insert("reason", reason);
        state.flags.unknown = true;
    }
}

QJsonObject legacyPointResult(const LegacyPoint& state, const QJsonArray& comparisons)
{
    const auto& flags = state.flags;
    const QString status = flags.unknown   ? "not-assessable"
                           : flags.over    ? "over-limit"
                           : flags.warning ? "warning"
                                           : "under-limit";
    const QString pointReason = !state.problem.isEmpty()    ? state.problem
                                : !state.evidence.isEmpty() ? state.evidence
                                : state.lowerBound          ? sentence(Text::ClippedLevelsLowerBounds)
                                : flags.unknown             ? sentence(Text::PointValuesUnavailable)
                                                            : QString();
    const auto& point = state.point;
    return QJsonObject{{"id", point.value("id")},
                       {"status", status},
                       {"reason", pointReason},
                       {"durationSeconds", point.value("durationSeconds")},
                       {"inputComplete", point.value("inputComplete")},
                       {"lowerBound", state.lowerBound},
                       {"clippedSamples", point.value("clippedSamples")},
                       {"invalidSamples", point.value("invalidSamples")},
                       {"missingSamples", point.value("missingSamples")},
                       {"provisional", flags.provisional},
                       {"metrics", state.values},
                       {"metricsCorrected", state.locationEnabled},
                       {"rules", comparisons}};
}

QJsonObject legacyProfileResult(const QJsonObject& profile, const QString& problem, bool custom, bool noPoints,
                                const Flags& all, const QJsonArray& results)
{
    return {{"profile", profile},
            {"status", all.unknown   ? "not-assessable"
                       : all.over    ? "over-limit"
                       : all.warning ? "warning"
                                     : "under-limit"},
            {"provisional", all.provisional},
            {"reason", !problem.isEmpty() ? problem
                       : noPoints         ? sentence(Text::NoRecordedPoints)
                       : all.unknown      ? sentence(Text::PointsNotAssessable)
                                          : ""},
            {"scope", custom ? sentence(Text::CustomScope) : sentence(Text::UnsupportedScope)},
            {"durationBasis", sentence(Text::CustomDurationBasis)},
            {"lex8hScope", sentence(Text::Lex8hScope)},
            {"points", results}};
}

} // namespace

QJsonObject evaluate(const QJsonObject& profile, const QJsonArray& points)
{
    bool custom = false;
    QJsonArray rules;
    const auto problem = profileProblem(profile, custom, rules);
    if (problem.isEmpty() && profile.value("revision").toDouble() >= 3)
        return occupationalProfile(profile) ? evaluateOccupational(profile, points) : evaluateAudience(profile, points);
    QJsonArray results;
    Flags all;
    all.unknown = points.isEmpty() || !problem.isEmpty();
    for (const auto& entry : points) {
        auto state = legacyPointState(entry, problem);
        QJsonArray comparisons;
        for (const auto& rule : rules) {
            auto comparison = legacyComparison(profile, rule, state);
            evaluateLegacyRule(comparison, state);
            comparisons.append(comparison);
        }
        all.unknown |= state.flags.unknown;
        all.over |= state.flags.over;
        all.warning |= state.flags.warning;
        all.provisional |= state.flags.provisional;
        results.append(legacyPointResult(state, comparisons));
    }
    return legacyProfileResult(profile, problem, custom, points.isEmpty(), all, results);
}

} // namespace assessment
