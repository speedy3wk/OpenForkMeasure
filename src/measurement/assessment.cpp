#include "assessment.h"

#include <QSet>
#include <limits>

namespace soundlevel::Assessment {
namespace {

const QSet<QString> metrics{
    "leqADb", "leqCDb", "leqZDb", "sampledPeakCDb", "fastMaximumADb",
    "slowMaximumADb", "impulseMaximumADb", "laeDb", "lex8hDb"
};

bool level(const QJsonValue &value, double &result)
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

QString evidenceProblem(const QJsonObject &point)
{
    if (!point.value("inputComplete").isBool() || !point.value("inputComplete").toBool())
        return "Incomplete or unknown input coverage.";
    const auto duration = point.value("durationSeconds");
    if (!duration.isDouble() || !std::isfinite(duration.toDouble()) || duration.toDouble() <= 0)
        return "A positive finite actual sample duration is required.";
    for (const auto *key : {"clippedSamples", "invalidSamples", "missingSamples"}) {
        const auto value = point.value(key);
        if (!value.isString() || value.toString() != "0")
            return QString("Nonzero, invalid or unknown %1; evidence is not assessable.").arg(key);
    }
    return {};
}

QJsonObject measuredMetrics(const QJsonObject &point, bool usable)
{
    QJsonObject result;
    for (const auto &metric : metrics) {
        if (metric == "laeDb" || metric == "lex8hDb")
            continue;
        double value;
        result.insert(metric, usable && level(point.value(metric), value)
                      ? jsonLevel(value) : QJsonValue(QJsonValue::Null));
    }
    double aDb;
    if (usable && level(point.value("leqADb"), aDb)) {
        const double seconds = point.value("durationSeconds").toDouble();
        result.insert("laeDb", jsonLevel(aDb + 10.0 * std::log10(seconds)));
        result.insert("lex8hDb", jsonLevel(aDb + 10.0 * (std::log10(seconds) - std::log10(28800.0))));
    } else {
        result.insert("laeDb", QJsonValue::Null);
        result.insert("lex8hDb", QJsonValue::Null);
    }
    return result;
}

QString profileProblem(const QJsonObject &profile, bool &custom, QJsonArray &rules)
{
    custom = profile.value("id").toString() == "custom";
    if (!profile.value("revision").isDouble() || profile.value("revision").toDouble() != 2.0)
        return "Unknown or missing profile revision.";
    QJsonObject known;
    for (const auto &entry : profileCatalog()) {
        if (entry.toObject().value("id") == profile.value("id")) {
            known = entry.toObject();
            break;
        }
    }
    if (known.isEmpty())
        return "Unknown profile.";
    if (!profile.value("assessmentRules").isArray())
        return "Missing or invalid assessment rules.";
    rules = profile.value("assessmentRules").toArray();
    if (!custom) {
        if (profile.value("source") != known.value("source") ||
            rules != known.value("assessmentRules"))
            return "The built-in profile evidence or rules differ from the supported revision.";
        if (profile.value("id") != "occupational-eu")
            return "The required DIN or site-specific immission procedure is not implemented.";
        return {};
    }
    if (!profile.value("source").isString() || profile.value("source").toString().trimmed().isEmpty())
        return "Custom thresholds require a saved source or user rationale.";
    if (rules.isEmpty())
        return "No custom thresholds were saved in the session profile.";
    QSet<QString> ids;
    for (const auto &entry : rules) {
        if (!entry.isObject())
            return "Invalid custom rule.";
        const auto rule = entry.toObject();
        const auto id = rule.value("id").toString();
        if (id.trimmed().isEmpty() || ids.contains(id) ||
            !metrics.contains(rule.value("metric").toString()) ||
            !rule.value("limitDb").isDouble() || !std::isfinite(rule.value("limitDb").toDouble()) ||
            rule.value("comparison") != "less-or-equal")
            return "Custom rules require unique IDs, a supported metric, finite limitDb and less-or-equal comparison.";
        ids.insert(id);
    }
    return {};
}

} // namespace

QString validateProfile(const QJsonObject &profile)
{
    bool custom = false;
    QJsonArray rules;
    return profileProblem(profile, custom, rules);
}

QJsonObject evaluate(const QJsonObject &profile, const QJsonArray &points)
{
    bool custom = false;
    QJsonArray rules;
    const auto problem = profileProblem(profile, custom, rules);
    QJsonArray results;
    bool anyUnknown = points.isEmpty() || !problem.isEmpty();
    bool anyOver = false;
    for (const auto &entry : points) {
        const auto point = entry.toObject();
        const auto evidence = evidenceProblem(point);
        const auto values = measuredMetrics(point, entry.isObject() && evidence.isEmpty());
        QJsonArray comparisons;
        bool pointUnknown = !problem.isEmpty() || !evidence.isEmpty() || !entry.isObject();
        bool pointOver = false;
        for (const auto &ruleEntry : rules) {
            auto comparison = ruleEntry.toObject();
            comparison.insert("profileRevision", profile.value("revision"));
            comparison.insert("profileSource", profile.value("source"));
            const auto metric = comparison.value("metric").toString();
            const auto observed = values.value(metric);
            comparison.insert("observedDb", observed);
            comparison.insert("status", "not-assessable");
            QString reason = !problem.isEmpty() ? problem : evidence;
            double value;
            if (reason.isEmpty() && !level(observed, value))
                reason = "Required metric is unavailable or invalid.";
            if (reason.isEmpty()) {
                const double limit = comparison.value("limitDb").toDouble();
                const bool under = comparison.value("comparison") == "less-than"
                    ? value < limit : value <= limit;
                if (custom) {
                    comparison.insert("status", under ? "under-limit" : "over-limit");
                    pointOver |= !under;
                } else {
                    comparison.insert("referenceStatus", under ? "below-reference" : "at-or-above-reference");
                    if (comparison.value("comparison") == "less-or-equal")
                        comparison.insert("referenceStatus", under ? "within-reference" : "above-reference");
                    reason = "Fixed-point recorded contribution is not personal daily exposure. "
                             "Sampled C peak is not a certified instantaneous peak. Hearing-protector "
                             "attenuation, national procedure and measurement uncertainty are not assessed.";
                }
            }
            if (!reason.isEmpty()) {
                comparison.insert("reason", reason);
                pointUnknown = true;
            }
            comparisons.append(comparison);
        }
        anyUnknown |= pointUnknown;
        anyOver |= pointOver;
        const QString status = pointUnknown ? "not-assessable" : pointOver ? "over-limit" : "under-limit";
        const QString pointReason = !problem.isEmpty() ? problem : !evidence.isEmpty() ? evidence
            : !custom ? "Fixed-point references do not establish personal exposure or regulatory conformity."
            : pointUnknown ? "One or more required metrics are unavailable or invalid." : "";
        results.append(QJsonObject{{"id", point.value("id")}, {"status", status},
                                   {"reason", pointReason},
                                   {"durationSeconds", point.value("durationSeconds")},
                                   {"inputComplete", point.value("inputComplete")},
                                   {"clippedSamples", point.value("clippedSamples")},
                                   {"invalidSamples", point.value("invalidSamples")},
                                   {"missingSamples", point.value("missingSamples")},
                                   {"metrics", values}, {"rules", comparisons}});
    }
    return {{"profile", profile}, {"status", anyUnknown ? "not-assessable" : anyOver ? "over-limit" : "under-limit"},
            {"reason", !problem.isEmpty() ? problem : points.isEmpty() ? "No recorded points."
                       : anyUnknown ? "One or more recorded points or rules are not assessable." : ""},
            {"scope", custom ? "Saved custom thresholds; no regulatory compliance claim."
                             : "Reference-only; not a personal-exposure or regulatory conformity assessment."},
            {"durationBasis", "Actual recorded samples only; no gap filling, shift extrapolation or point summation."},
            {"lex8hScope", "Eight-hour-normalized contribution of this recording, not established daily personal exposure."},
            {"points", results}};
}

} // namespace soundlevel::Assessment
