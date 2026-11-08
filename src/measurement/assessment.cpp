#include "assessment.h"

#include <QSet>
#include <QFile>
#include <QJsonDocument>
#include <QJsonParseError>
#include <limits>

namespace soundlevel::Assessment {

QString correctionCurve(const QString &metric)
{
    if (metric.endsWith("ADb") || metric.endsWith("A") || metric == "laeDb" || metric == "lex8hDb")
        return "A";
    if (metric.endsWith("CDb") || metric.endsWith("C") || metric == "lcpeakInterpolatedEstimateDb")
        return "C";
    return {};
}

namespace {

QJsonValue locationCorrectionDb(const QJsonObject &location, const QString &curve)
{
    return location.value("enabled") == QJsonValue(false) ? QJsonValue(0) :
        location.value("correction" + curve + "Db");
}

QJsonArray embeddedProfiles();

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
    if (profile.value("revision").toDouble() >= 3) {
        for (const auto &entry : embeddedProfiles()) {
            if (entry.toObject() == profile) {
                rules = profile.value("assessmentRules").toArray();
                return {};
            }
        }
        return "The selected measurement procedure does not match a supported profile revision.";
    }
    if (!profile.value("revision").isDouble() || profile.value("revision").toDouble() != 2.0)
        return "Unknown or missing profile revision.";
    QJsonObject known;
    for (const auto &entry : legacyProfileCatalog()) {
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

QJsonObject evaluateAudience(const QJsonObject &profile, const QJsonArray &points)
{
    QJsonArray results;
    bool unknown = points.isEmpty();
    bool over = false;
    bool warning = false;
    for (const auto &entry : points) {
        const auto point = entry.toObject();
        const auto problem = evidenceProblem(point);
        const auto corrections = point.value("audienceLocation").toObject();
        QJsonArray comparisons;
        bool pointUnknown = !problem.isEmpty();
        bool pointOver = false;
        bool pointWarning = false;
        for (const auto &ruleValue : profile.value("assessmentRules").toArray()) {
            auto rule = ruleValue.toObject();
            const auto metric = rule.value("metric").toString();
            if (corrections.value("enabled") == QJsonValue(true) && !rule.contains("correction"))
                rule["correction"] = correctionCurve(metric);
            const auto window = point.value("profileLevels").toObject().value(metric).toObject();
            const bool windowMetric = !window.isEmpty();
            const auto observed = windowMetric ? window.value("maximumDb") : point.value(metric);
            const auto current = windowMetric ? window.value("currentDb") : observed;
            const auto curve = rule.value("correction").toString();
            const auto correctionValue = locationCorrectionDb(corrections, curve);
            const auto locationProblem = validateAudienceLocation(corrections);
            QString reason = problem;
            double value = 0;
            if (reason.isEmpty())
                reason = locationProblem;
            if (reason.isEmpty() && (windowMetric && !window.value("valid").toBool()))
                reason = "The measurement window has incomplete or uncertain input.";
            if (reason.isEmpty() && !level(observed, value))
                reason = "Waiting for valid measured levels.";
            rule["observedDb"] = QJsonValue::Null;
            rule["currentDb"] = QJsonValue::Null;
            rule["correctionDb"] = correctionValue;
            rule["status"] = "not-assessable";
            rule["profileRevision"] = profile.value("revision");
            rule["profileSource"] = profile.value("source");
            if (reason.isEmpty()) {
                value += correctionValue.toDouble();
                rule["observedDb"] = jsonLevel(value);
                double currentDb;
                if (level(current, currentDb))
                    rule["currentDb"] = jsonLevel(currentDb + correctionValue.toDouble());
                const bool exceeded = value > rule.value("limitDb").toDouble();
                const bool nearLimit = rule.value("warningDb").isDouble() &&
                    value >= rule.value("warningDb").toDouble();
                rule["status"] = exceeded ? "over-limit" : nearLimit ? "warning" : "under-limit";
                pointOver |= exceeded;
                pointWarning |= nearLimit;
            } else {
                rule["reason"] = reason;
                pointUnknown = true;
                double completedDb;
                if (windowMetric && locationProblem.isEmpty() &&
                    level(window.value("maximumCompleteDb"), completedDb) &&
                    completedDb + correctionValue.toDouble() > rule.value("limitDb").toDouble()) {
                    rule["observedDb"] = jsonLevel(completedDb + correctionValue.toDouble());
                    rule["status"] = "over-limit";
                    rule["reason"] = "An earlier complete interval exceeded the limit. " + reason;
                    pointOver = true;
                }
            }
            if (windowMetric) {
                rule["window"] = window;
                rule["coverageNote"] = "Start/end partial windows use observed samples only; no unrecorded exposure is inferred.";
            }
            comparisons.append(rule);
        }
        results.append(QJsonObject{
            {"id", point.value("id")},
            {"status", pointOver ? "over-limit" : pointUnknown ? "not-assessable" :
                       pointWarning ? "warning" : "under-limit"},
            {"rules", comparisons}, {"metrics", measuredMetrics(point, problem.isEmpty())},
            {"audienceLocation", corrections},
            {"reason", problem}});
        unknown |= pointUnknown;
        over |= pointOver;
        warning |= pointWarning;
    }
    return {{"profile", profile}, {"points", results},
        {"status", over ? "over-limit" : unknown ? "not-assessable" : warning ? "warning" : "under-limit"},
        {"incompleteEvidence", unknown},
        {"scope", "Measured level limits at the documented audience locations. Equipment suitability and operator duties are documented separately."},
        {"durationBasis", "Observed sample exposure only; no assumed silence, gap filling or unrecorded event coverage."}};
}

} // namespace

namespace {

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
        for (const auto &entry : result) {
            const auto p = entry.toObject();
            const auto id = p.value("id").toString();
            const auto revision = p.value("revision").toDouble();
            const auto key = id + "/" + QString::number(revision);
            if (id.isEmpty() || ids.contains(key) || !p.value("revision").isDouble() ||
                revision < 3 || revision > 100000 || std::floor(revision) != revision ||
                p.value("kind") != "audience" || p.value("name").toString().isEmpty() ||
                p.value("source").toString().isEmpty() || p.value("assessmentRules").toArray().isEmpty())
                qFatal("The measurement profile catalog contains an invalid procedure.");
            ids.insert(key);
            QSet<QString> ruleIds;
            const QSet<QString> supported{"clock30mA", "clock30mC", "lcpeakInterpolatedEstimateDb"};
            for (const auto &value : p.value("assessmentRules").toArray()) {
                const auto rule = value.toObject();
                const auto ruleId = rule.value("id").toString();
                const auto curve = rule.value("correction").toString();
                if (ruleId.isEmpty() || ruleIds.contains(ruleId) ||
                    !supported.contains(rule.value("metric").toString()) ||
                    !rule.value("limitDb").isDouble() || !std::isfinite(rule.value("limitDb").toDouble()) ||
                    rule.value("comparison") != "less-or-equal" || (curve != "A" && curve != "C") ||
                    (rule.value("metric") == "clock30mA" ? curve != "A" : curve != "C") ||
                    (rule.contains("warningDb") && (!rule.value("warningDb").isDouble() ||
                        !std::isfinite(rule.value("warningDb").toDouble()) ||
                        rule.value("warningDb").toDouble() > rule.value("limitDb").toDouble())) ||
                    rule.value("label").toString().isEmpty() || rule.value("unit").toString().isEmpty())
                    qFatal("The measurement profile catalog contains an invalid rule.");
                ruleIds.insert(ruleId);
            }
        }
        for (const auto &entry : legacyProfileCatalog())
            if (entry.toObject().value("id") == "custom")
                result.append(entry);
        return result;
    }();
    return catalog;
}

} // namespace

QJsonArray profileCatalog()
{
    QJsonArray result;
    for (const auto &entry : embeddedProfiles()) {
        const auto candidate = entry.toObject();
        qsizetype existing = -1;
        for (qsizetype i = 0; i < result.size(); ++i)
            if (result.at(i).toObject().value("id") == candidate.value("id")) {
                existing = i;
                break;
            }
        if (existing < 0)
            result.append(candidate);
        else if (result.at(existing).toObject().value("revision").toDouble() <
                 candidate.value("revision").toDouble())
            result[existing] = candidate;
    }
    return result;
}

QString validateProfile(const QJsonObject &profile)
{
    bool custom = false;
    QJsonArray rules;
    return profileProblem(profile, custom, rules);
}

QString validateAudienceLocation(const QJsonObject &location)
{
    if (location.contains("enabled") && !location.value("enabled").isBool())
        return QStringLiteral("Location correction enabled must be a boolean.");
    for (const auto *key : {"measurementLocation", "referenceLocationA", "referenceLocationC", "method"})
        if (location.value(key).toString().trimmed().isEmpty())
            return "Document the microphone location, audience reference locations and correction method.";
    for (const auto *key : {"correctionADb", "correctionCDb"}) {
        const auto value = location.value(key);
        if (!value.isDouble() || !std::isfinite(value.toDouble()) || std::abs(value.toDouble()) > 60)
            return "Audience transfer corrections must be finite numbers between -60 and +60 dB.";
    }
    if (location.value("method") != "direct" && location.value("method") != "transfer")
        return "Select a direct measurement or a documented transfer correction.";
    if (location.value("method") == "direct") {
        if (location.value("correctionADb").toDouble() != 0 || location.value("correctionCDb").toDouble() != 0 ||
            location.value("referenceLocationA") != location.value("measurementLocation") ||
            location.value("referenceLocationC") != location.value("measurementLocation"))
            return "Direct measurements require coincident microphone and audience locations with zero correction.";
    } else if (location.value("evidence").toString().trimmed().isEmpty()) {
        return "Describe how the A/C transfer corrections were determined.";
    }
    return {};
}

QJsonArray previewRules(const QJsonObject &profile, const QJsonObject &point, bool current)
{
    QJsonArray result;
    for (const auto &entry : profile.value("assessmentRules").toArray()) {
        auto rule = entry.toObject();
        const auto metric = rule.value("metric").toString();
        const auto window = point.value("profileLevels").toObject().value(metric).toObject();
        const auto reading = window.isEmpty() ? point.value(metric) : window.value("currentDb");
        if (point.value("audienceLocation").toObject().value("enabled") == QJsonValue(true) &&
            !rule.contains("correction"))
            rule["correction"] = correctionCurve(rule.value("metric").toString());
        const auto curve = rule.value("correction").toString();
        const auto correction = locationCorrectionDb(point.value("audienceLocation").toObject(), curve);
        double value = 0;
        QString reason;
        if (!current)
            reason = "Waiting for current input.";
        else if (!point.value("observation").toBool() &&
                 (point.value("levelsValid") == QJsonValue(false) ||
                  point.value("clippedSamples").toString() != "0" ||
                  point.value("invalidSamples").toString() != "0" ||
                  point.value("droppedFrames").toString() != "0"))
            reason = "Input quality is incomplete or uncertain.";
        else if (!window.isEmpty() && !window.value("valid").toBool())
            reason = "The measurement window has incomplete or uncertain input.";
        else if (!level(reading, value))
            reason = "This metric is unavailable in the current live view.";
        else if (!curve.isEmpty() && (!correction.isDouble() || !std::isfinite(correction.toDouble())))
            reason = "The documented location correction is unavailable.";
        rule["currentDb"] = QJsonValue::Null;
        rule["observedDb"] = QJsonValue::Null;
        rule["referenceOnly"] = true;
        rule["correctionDb"] = curve.isEmpty() ? QJsonValue(0) :
            correction.isDouble() ? correction : QJsonValue(QJsonValue::Null);
        rule["status"] = "not-assessable";
        if (!rule.contains("label"))
            rule["label"] = metric == "leqADb" ? point.value("observation").toBool() ? "LAeq 1 min" : "LAeq" :
                metric == "sampledPeakCDb" ? "LC sampled peak" : metric;
        if (!rule.contains("unit"))
            rule["unit"] = metric == "leqCDb" || metric == "sampledPeakCDb" ? "dB(C)" :
                metric == "leqZDb" ? "dB(Z)" : "dB(A)";
        if (reason.isEmpty()) {
            value += curve.isEmpty() ? 0 : correction.toDouble();
            rule["currentDb"] = jsonLevel(value);
            rule["observedDb"] = jsonLevel(value);
            const bool under = rule.value("comparison") == "less-than" ?
                value < rule.value("limitDb").toDouble() : value <= rule.value("limitDb").toDouble();
            rule["status"] = under ? "under-limit" : "over-limit";
        } else {
            rule["reason"] = reason;
        }
        result.append(rule);
    }
    return result;
}

QJsonObject evaluate(const QJsonObject &profile, const QJsonArray &points)
{
    bool custom = false;
    QJsonArray rules;
    const auto problem = profileProblem(profile, custom, rules);
    if (problem.isEmpty() && profile.value("revision").toDouble() >= 3)
        return evaluateAudience(profile, points);
    QJsonArray results;
    bool anyUnknown = points.isEmpty() || !problem.isEmpty();
    bool anyOver = false;
    for (const auto &entry : points) {
        const auto point = entry.toObject();
        const auto evidence = evidenceProblem(point);
        auto values = measuredMetrics(point, entry.isObject() && evidence.isEmpty());
        const auto location = point.value("audienceLocation").toObject();
        QString correctionProblem;
        if (location.value("enabled") == QJsonValue(true)) {
            correctionProblem = validateAudienceLocation(location);
            for (auto it = values.begin(); it != values.end(); ++it) {
                const auto curve = correctionCurve(it.key());
                double value;
                if (!curve.isEmpty() && level(it.value(), value))
                    it.value() = correctionProblem.isEmpty() ?
                        jsonLevel(value + location.value("correction" + curve + "Db").toDouble()) : QJsonValue(QJsonValue::Null);
            }
        }
        QJsonArray comparisons;
        bool pointUnknown = !problem.isEmpty() || !evidence.isEmpty() || !entry.isObject();
        bool pointOver = false;
        for (const auto &ruleEntry : rules) {
            auto comparison = ruleEntry.toObject();
            if (location.value("enabled") == QJsonValue(true)) {
                comparison["correction"] = correctionCurve(comparison.value("metric").toString());
                comparison["correctionDb"] = location.value("correction" + comparison.value("correction").toString() + "Db");
            }
            comparison.insert("profileRevision", profile.value("revision"));
            comparison.insert("profileSource", profile.value("source"));
            const auto metric = comparison.value("metric").toString();
            const auto observed = values.value(metric);
            comparison.insert("observedDb", observed);
            comparison.insert("status", "not-assessable");
            QString reason = !problem.isEmpty() ? problem : !evidence.isEmpty() ? evidence : correctionProblem;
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
