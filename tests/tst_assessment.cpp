#include <QtTest>
#include <QRegularExpression>

#include "math/calibration.h"
#include "math/locationcorrection.h"
#include "assessment/assessment.h"
#include "assessment/assessmenttext.h"

#include <QSet>
#include <cmath>
#include <functional>
#include <limits>


namespace
{

QJsonObject profile(const QString& id)
{
    for (const auto& entry : assessment::profileCatalog()) {
        if (entry.toObject().value("id") == id)
            return entry.toObject();
    }
    return {};
}

QJsonObject custom(const QString& metric = "leqADb", double limit = 80.0)
{
    auto result = profile("custom");
    result.insert("source", "Operator test threshold, not a standard.");
    QJsonObject rule{
        {"id", "operator-rule-1"}, {"metric", metric}, {"limitDb", limit}, {"comparison", "less-or-equal"}};
    if (metric == "rollingLeqADb" || metric == "rollingLeqCDb")
        rule.insert("windowMinutes", 1);
    result.insert("assessmentRules", QJsonArray{rule});
    return result;
}

// A rolling window of the archive's profile levels with a full, valid maximum.
QJsonObject rollingWindow(double maximumDb, double currentDb)
{
    return {{"valid", true},
            {"fullWindow", true},
            {"maximumFullDb", maximumDb},
            {"currentDb", currentDb},
            {"maximumFullWindowExact", true}};
}

QJsonObject point()
{
    return {{"id", "fixed-point-1"}, {"inputComplete", true}, {"durationSeconds", 3600.0}, {"leqADb", 80.0},
            {"leqCDb", 82.0},        {"leqZDb", 83.0},        {"sampledPeakCDb", 130.0},   {"fastMaximumADb", 88.0},
            {"clippedSamples", "0"}, {"invalidSamples", "0"}, {"missingSamples", "0"}};
}

QJsonObject pointResult(const QJsonObject& result)
{
    return result.value("points").toArray().at(0).toObject();
}

QJsonObject ruleResult(const QJsonObject& result, int index = 0)
{
    return pointResult(result).value("rules").toArray().at(index).toObject();
}

} // namespace

// A measured third-octave transfer with the given A and C corrections.
// The bands are flat, so every curve receives its own value.
static QJsonObject transferLocation(const QString& measurement, const QString& reference, double correctionA,
                                    double correctionC, const QString& evidence = {})
{
    QJsonArray bands;
    for (const auto frequency : math::LocationCorrection::BandFrequencies)
        bands.append(QJsonObject{{"frequencyHz", frequency}, {"transferDb", 0.0}, {"monitorDb", 0.0}});
    QJsonObject location{{"enabled", true},
                         {"method", "transfer"},
                         {"measurementLocation", measurement},
                         {"referenceLocation", reference},
                         {"bands", bands},
                         {"evidence", evidence.isEmpty() ? QStringLiteral("comparison") : evidence}};
    QJsonObject curves;
    curves.insert("A", correctionA);
    curves.insert("C", correctionC);
    location.insert("curveDb", curves);
    return location;
}

static QJsonObject directLocation(const QString& location)
{
    return {{"enabled", true},
            {"method", "direct"},
            {"measurementLocation", location},
            {"referenceLocation", location},
            {"bands", QJsonArray{}},
            {"evidence", ""}};
}

namespace
{

// The fields of an assessment result that hold English sentences.
// A label of symbols and units only (LAeq 30 min, LCpeak) is not translated; one with a word must be registered.
bool symbolLabel(QString label)
{
    static const QRegularExpression word("\\b[a-z]{3,}\\b");
    return !label.remove("min").contains(word);
}

// The rule labels of a built-in profile are texts of the profile catalog; a custom profile gets the label of its
// metric, which is registered when it has words.
bool sentenceField(const QString& key, const QJsonValue& value, bool customProfile)
{
    return key == "reason" || key == "scope" || key == "durationBasis" || key == "lex8hScope" ||
           key == "coverageNote" || (customProfile && key == "label" && !symbolLabel(value.toString()));
}

// Appends every sentence of `value`; the embedded profile has its own texts and is skipped.
void collectSentences(const QJsonValue& value, QSet<QString>& sentences, bool customProfile)
{
    if (value.isArray()) {
        for (const auto& entry : value.toArray())
            collectSentences(entry, sentences, customProfile);
    } else if (value.isObject()) {
        const auto object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (it.key() == "profile")
                continue;
            if (sentenceField(it.key(), it.value(), customProfile) && it.value().isString() &&
                !it.value().toString().isEmpty())
                sentences.insert(it.value().toString());
            else
                collectSentences(it.value(), sentences, customProfile);
        }
    }
}

const char* const LevelMetrics[] = {
    "leqADb", "leqCDb", "leqZDb", "fastMaximumADb", "slowMaximumADb", "sampledPeakCDb", "lcpeakInterpolatedEstimateDb"};

// A point whose levels are all `levelDb`, with the dose that follows from a level held for the whole recording.
QJsonObject coveragePoint(double levelDb)
{
    auto result = point();
    for (const auto* metric : LevelMetrics)
        result[metric] = levelDb;
    const double dose = std::pow(10.0, (levelDb - 85.0) / 10.0) * 100.0;
    result["noiseDosePercent"] = QJsonObject{{"niosh", dose}, {"oshaPel", dose}, {"oshaHca", dose}, {"nr15", dose}};
    return result;
}

enum class WindowState {
    Complete,
    CompleteOver,
    Running,
    AtRisk,
    ObservedEnergy,
    Uncertain,
    Waiting,
    Missing,
    RollingWithoutMaximum
};

QJsonObject clockWindow(WindowState state, double levelDb)
{
    switch (state) {
    case WindowState::Complete:
        return {{"valid", true},
                {"complete", true},
                {"currentDb", levelDb},
                {"maximumDb", levelDb},
                {"maximumCompleteDb", levelDb}};
    case WindowState::CompleteOver:
        return {{"valid", true}, {"complete", false}, {"currentDb", 40.0}, {"maximumCompleteDb", 150.0}};
    case WindowState::Running:
        return {{"valid", true}, {"complete", false}, {"currentDb", levelDb}, {"maximumDb", levelDb}};
    case WindowState::AtRisk:
        return {{"valid", true},
                {"complete", false},
                {"currentDb", levelDb},
                {"currentLowerBoundDb", levelDb - 3},
                {"currentRemainingSeconds", 600.0},
                {"recentDb", levelDb + 20}};
    case WindowState::ObservedEnergy:
        return {{"valid", true},
                {"complete", false},
                {"currentDb", levelDb},
                {"currentLowerBoundDb", levelDb},
                {"maximumLowerBoundDb", 150.0}};
    case WindowState::Uncertain:
        return {{"valid", false}, {"maximumCompleteDb", levelDb}};
    case WindowState::Waiting:
        return {{"valid", false}};
    case WindowState::Missing:
    case WindowState::RollingWithoutMaximum:
        break;
    }
    return {};
}

// The clock windows and every rolling window of the archive's profile levels in a state.
QJsonObject profileLevels(WindowState state, double levelDb)
{
    QJsonObject levels;
    if (state == WindowState::Missing)
        return levels;
    for (const auto* metric : {"clock30mA", "clock30mC"})
        levels[metric] = clockWindow(state, levelDb);
    for (const auto minutes : {1, 5, 10, 15, 30, 60, 120})
        for (const auto* curve : {"A", "C"})
            levels[QStringLiteral("rolling%1m%2").arg(minutes).arg(curve)] = state == WindowState::RollingWithoutMaximum
                                                                                 ? QJsonObject{{"valid", false}}
                                                                                 : rollingWindow(levelDb, levelDb);
    return levels;
}

QJsonObject transferLocationWith(const std::function<void(QJsonObject&)>& change)
{
    auto location = transferLocation("FOH", "Audience", 2.0, 3.0);
    change(location);
    return location;
}

// No documentation, valid locations and every kind of invalid documentation.
QList<QJsonObject> coverageLocations()
{
    return {{},
            directLocation("Audience"),
            transferLocation("FOH", "Audience", 2.0, 3.0),
            transferLocationWith([](QJsonObject& location) { location["enabled"] = "yes"; }),
            transferLocationWith([](QJsonObject& location) { location["method"] = ""; }),
            transferLocationWith([](QJsonObject& location) { location["method"] = "estimate"; }),
            transferLocationWith([](QJsonObject& location) { location["referenceLocation"] = ""; }),
            transferLocationWith([](QJsonObject& location) { location["evidence"] = " "; }),
            transferLocationWith([](QJsonObject& location) {
                location["bands"] =
                    QJsonArray{QJsonObject{{"frequencyHz", 1000.0}, {"transferDb", 90.0}, {"monitorDb", 0.0}}};
            }),
            transferLocationWith([](QJsonObject& location) { location["method"] = "direct"; })};
}

// Points over the states of the evidence (complete, clipped, invalid, missing, partial, no duration, unknown
// clipping), the windows, the levels and the location documentation, and points without doses or levels.
QJsonArray coveragePoints()
{
    const std::function<void(QJsonObject&)> evidence[] = {
        [](QJsonObject&) {},
        [](QJsonObject& p) { p["clippedSamples"] = "7"; },
        [](QJsonObject& p) { p["invalidSamples"] = "1"; },
        [](QJsonObject& p) { p["missingSamples"] = "1"; },
        [](QJsonObject& p) { p["inputComplete"] = false; },
        [](QJsonObject& p) { p["durationSeconds"] = 0; },
        [](QJsonObject& p) { p["clippedSamples"] = QJsonValue::Null; }};
    QJsonArray points;
    for (const double level : {40.0, 100.0, 150.0})
        for (int state = 0; state <= int(WindowState::RollingWithoutMaximum); ++state)
            for (const auto& change : evidence) {
                auto p = coveragePoint(level);
                p["profileLevels"] = profileLevels(WindowState(state), level);
                change(p);
                points.append(p);
            }
    for (const double level : {40.0, 150.0})
        for (const auto& location : coverageLocations())
            for (const auto* clipped : {"0", "3"}) {
                auto p = coveragePoint(level);
                p["profileLevels"] = profileLevels(WindowState::Complete, level);
                p["clippedSamples"] = clipped;
                if (!location.isEmpty())
                    p["audienceLocation"] = location;
                points.append(p);
            }
    auto withoutDose = coveragePoint(100.0);
    withoutDose.remove("noiseDosePercent");
    auto withoutLevels = coveragePoint(100.0);
    for (const auto* metric : LevelMetrics)
        withoutLevels.remove(metric);
    points.append(withoutDose);
    points.append(withoutLevels);
    points.append(QJsonValue(QJsonValue::Null));
    return points;
}

// The built-in profiles, profiles that are rejected, and custom profiles over every metric a custom rule accepts.
QList<QJsonObject> coverageProfiles()
{
    QList<QJsonObject> profiles;
    for (const auto& entry : assessment::profileCatalog())
        profiles.append(entry.toObject());
    auto saved = profile("din15905-5-2022");
    saved["source"] = "Changed standard";
    profiles.append(saved);
    for (const auto& revision : {QJsonValue(), QJsonValue(1), QJsonValue(2.5)}) {
        saved = custom();
        saved["revision"] = revision;
        profiles.append(saved);
    }
    saved = custom();
    saved["id"] = "future-standard";
    profiles.append(saved);
    saved = custom();
    saved.remove("assessmentRules");
    profiles.append(saved);
    saved = custom();
    saved["source"] = "";
    profiles.append(saved);
    saved = custom();
    saved["assessmentRules"] = QJsonArray{5};
    profiles.append(saved);
    saved = custom("not-a-metric");
    profiles.append(saved);
    saved = custom("rollingLeqADb");
    auto rule = saved.value("assessmentRules").toArray().at(0).toObject();
    rule["windowMinutes"] = 7;
    saved["assessmentRules"] = QJsonArray{rule};
    profiles.append(saved);
    for (const auto& entry : assessment::metricCatalog()) {
        const auto id = entry.toObject().value("id").toString();
        if (!entry.toObject().value("customRule").toBool())
            continue;
        for (const double limit : {60.0, 120.0}) {
            saved = custom(id, limit);
            if (id.startsWith("rolling")) {
                rule = saved.value("assessmentRules").toArray().at(0).toObject();
                rule["windowMinutes"] = 15;
                saved["assessmentRules"] = QJsonArray{rule};
            }
            profiles.append(saved);
        }
    }
    return profiles;
}

} // namespace

class TestAssessment : public QObject
{
    Q_OBJECT

private slots:
    void occupationalDoseUsesItsOwnThresholdAndNoLocationCorrection()
    {
        auto observed = point();
        observed["noiseDosePercent"] = QJsonObject{{"niosh", 200.0}, {"oshaPel", 0.0}, {"oshaHca", 50.0}};
        observed["audienceLocation"] = transferLocation("FOH", "Audience", 30.0, 30.0);
        observed["droppedFrames"] = "0";
        const auto niosh = profile("niosh-98-126");
        QVERIFY(assessment::validateProfile(niosh).isEmpty());
        auto rule = ruleResult(assessment::evaluate(niosh, {observed}));
        QCOMPARE(rule.value("status"), QJsonValue("over-limit"));
        QCOMPARE(rule.value("dosePercent").toDouble(), 200.0);
        QVERIFY(std::abs(rule.value("observedDb").toDouble() - 88.0103) < 0.0001);
        QCOMPARE(rule.value("correctionDb").toDouble(), 0.0);
        auto preview = assessment::previewRules(niosh, observed, true).first().toObject();
        QCOMPARE(preview.value("observedDb"), rule.value("observedDb"));
        QCOMPARE(preview.value("dosePercent"), rule.value("dosePercent"));
        const auto osha = assessment::evaluate(profile("osha-1910-95"), {observed});
        QCOMPARE(ruleResult(osha).value("observedDb"), QJsonValue("-inf"));
        QCOMPARE(ruleResult(osha).value("status"), QJsonValue("under-limit"));
        QCOMPARE(ruleResult(osha, 2).value("status"), QJsonValue("warning"));
        // Levels above the end of Table G-16 exceed the PEL even when the dose stays low.
        observed["slowMaximumADb"] = 115.0;
        QCOMPARE(ruleResult(assessment::evaluate(profile("osha-1910-95"), {observed}), 1).value("status"),
                 QJsonValue("under-limit"));
        observed["slowMaximumADb"] = 115.1;
        const auto ceiling = assessment::evaluate(profile("osha-1910-95"), {observed});
        QCOMPARE(ruleResult(ceiling, 1).value("status"), QJsonValue("over-limit"));
        QCOMPARE(ceiling.value("status"), QJsonValue("over-limit"));
        observed["clippedSamples"] = "1";
        QCOMPARE(ruleResult(assessment::evaluate(niosh, {observed})).value("status"), QJsonValue("over-limit"));
        QCOMPARE(ruleResult(assessment::evaluate(profile("osha-1910-95"), {observed})).value("status"),
                 QJsonValue("not-assessable"));
        observed.remove("noiseDosePercent");
        QCOMPARE(ruleResult(assessment::evaluate(niosh, {observed})).value("status"), QJsonValue("not-assessable"));
    }

    void occupationalNationalDosesShareTheNioshIntegrator()
    {
        for (const auto* id : {"chile-ds594-1999", "argentina-res295-2003"}) {
            const auto definition = profile(id);
            QVERIFY(assessment::validateProfile(definition).isEmpty());
            auto observed = point();
            observed["noiseDosePercent"] = QJsonObject{{"niosh", 100.0}, {"oshaPel", 0.0}, {"oshaHca", 0.0}};
            observed["lcpeakInterpolatedEstimateDb"] = 140.0;
            // 100 % of the 85 dB(A) / 8 h dose is exactly at the limit.
            auto result = assessment::evaluate(definition, {observed});
            QCOMPARE(ruleResult(result).value("status"), QJsonValue("under-limit"));
            QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("under-limit"));
            observed["noiseDosePercent"] = QJsonObject{{"niosh", 100.1}, {"oshaPel", 0.0}, {"oshaHca", 0.0}};
            observed["lcpeakInterpolatedEstimateDb"] = 140.01;
            result = assessment::evaluate(definition, {observed});
            QCOMPARE(ruleResult(result).value("status"), QJsonValue("over-limit"));
            QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("over-limit"));
        }
    }

    void nationalAudienceProfilesEvaluateTheirRules()
    {
        auto observed = point();
        observed["audienceLocation"] = directLocation("Audience");
        observed["leqADb"] = 94.0;
        observed["fastMaximumADb"] = 120.0;
        observed["slowMaximumADb"] = 101.0;
        observed["lcpeakInterpolatedEstimateDb"] = 130.0;
        observed["profileLevels"] = QJsonObject{{"rolling15mA", rollingWindow(101.0, 99.0)},
                                                {"rolling15mC", rollingWindow(117.0, 110.0)},
                                                {"rolling60mA", rollingWindow(99.0, 97.0)}};
        for (const auto* id :
             {"who-safe-listening-2022", "who-safe-listening-2022-children", "ch-vnissg-2019", "ch-vnissg-2019-youth",
              "fr-csp-r1336-1", "fr-csp-r1336-1-children", "be-flanders-vlarem-5-32-2-2bis", "be-flanders-vlarem-6-7-3",
              "nl-convenant-2023", "uk-hse-event-safety", "it-dpcm-215-1999", "se-fohmfs-2014-15",
              "se-fohmfs-2014-15-children"}) {
            const auto definition = profile(id);
            QVERIFY2(assessment::validateProfile(definition).isEmpty(), id);
            QCOMPARE(definition.value("kind"), QJsonValue("audience"));
            for (const auto* key : {"name", "scope", "basis", "legalStatus"})
                QVERIFY2(!definition.value(key).toString().isEmpty(), id);
            QVERIFY2(!definition.value("instructions").toArray().isEmpty(), id);
            const auto result = assessment::evaluate(definition, {observed});
            for (const auto& entry : pointResult(result).value("rules").toArray())
                QVERIFY2(entry.toObject().value("status").toString() != "not-assessable" ||
                             entry.toObject().value("metric").toString().isEmpty(),
                         id);
        }
        // France: 102 dB(A) and 118 dB(C) over 15 minutes, 94 / 104 for children up to six.
        auto result = assessment::evaluate(profile("fr-csp-r1336-1"), {observed});
        QCOMPARE(ruleResult(result, 0).value("status"), QJsonValue("under-limit"));
        QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("under-limit"));
        QCOMPARE(ruleResult(result, 1).value("observedDb"), QJsonValue(117.0));
        result = assessment::evaluate(profile("fr-csp-r1336-1-children"), {observed});
        QCOMPARE(ruleResult(result, 0).value("status"), QJsonValue("over-limit"));
        QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("over-limit"));
        // Switzerland: LAeq,1h (warning from 96 dB(A), where the recording duties start) with the LAFmax of 125 dB(A);
        // under 16 the mean level is limited to 93 dB(A).
        result = assessment::evaluate(profile("ch-vnissg-2019"), {observed});
        QCOMPARE(ruleResult(result, 0).value("status"), QJsonValue("warning"));
        QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("under-limit"));
        QCOMPARE(assessment::evaluate(profile("ch-vnissg-2019-youth"), {observed}).value("status"),
                 QJsonValue("over-limit"));
        // United Kingdom: the whole-recording LAeq has a 107 dB limit and a 96 dB advance warning.
        result = assessment::evaluate(profile("uk-hse-event-safety"), {observed});
        QCOMPARE(ruleResult(result, 0).value("status"), QJsonValue("under-limit"));
        QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("under-limit"));
        observed["leqADb"] = 96.0;
        QCOMPARE(ruleResult(assessment::evaluate(profile("uk-hse-event-safety"), {observed}), 0).value("status"),
                 QJsonValue("warning"));
        observed["leqADb"] = 107.0;
        QCOMPARE(ruleResult(assessment::evaluate(profile("uk-hse-event-safety"), {observed}), 0).value("status"),
                 QJsonValue("warning"));
        observed["leqADb"] = 107.1;
        QCOMPARE(ruleResult(assessment::evaluate(profile("uk-hse-event-safety"), {observed}), 0).value("status"),
                 QJsonValue("over-limit"));
        // Italy: LAeq 95 dB(A) and LASmax 102 dB(A).
        observed["leqADb"] = 95.0;
        result = assessment::evaluate(profile("it-dpcm-215-1999"), {observed});
        QCOMPARE(ruleResult(result, 0).value("status"), QJsonValue("under-limit"));
        QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("under-limit"));
        observed["slowMaximumADb"] = 102.1;
        QCOMPARE(ruleResult(assessment::evaluate(profile("it-dpcm-215-1999"), {observed}), 1).value("status"),
                 QJsonValue("over-limit"));
        // Sweden: the table for events with children is stricter.
        QCOMPARE(ruleResult(assessment::evaluate(profile("se-fohmfs-2014-15"), {observed}), 0).value("status"),
                 QJsonValue("over-limit"));
        QCOMPARE(
            ruleResult(assessment::evaluate(profile("se-fohmfs-2014-15-children"), {observed}), 1).value("limitDb"),
            QJsonValue(110));
    }

    void brazilNr15UsesItsOwnDoseAndCeiling()
    {
        const auto definition = profile("brazil-nr15");
        QVERIFY(assessment::validateProfile(definition).isEmpty());
        auto observed = point();
        observed["noiseDosePercent"] = QJsonObject{{"niosh", 0.0}, {"oshaPel", 0.0}, {"oshaHca", 0.0}, {"nr15", 100.0}};
        observed["slowMaximumADb"] = 115.0;
        auto result = assessment::evaluate(definition, {observed});
        QCOMPARE(ruleResult(result, 0).value("status"), QJsonValue("under-limit"));
        QCOMPARE(ruleResult(result, 0).value("doseId"), QJsonValue("nr15"));
        QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("under-limit"));
        observed["noiseDosePercent"] =
            QJsonObject{{"niosh", 500.0}, {"oshaPel", 500.0}, {"oshaHca", 500.0}, {"nr15", 100.1}};
        observed["slowMaximumADb"] = 115.1;
        result = assessment::evaluate(definition, {observed});
        QCOMPARE(ruleResult(result, 0).value("status"), QJsonValue("over-limit"));
        QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("over-limit"));
    }

    void occupationalEuActionAndLimitEquality()
    {
        auto observed = point();
        observed["durationSeconds"] = 28800;
        observed["lcpeakInterpolatedEstimateDb"] = 120.0;
        const auto eu = profile("eu-2003-10-ec");
        const auto initial = assessment::evaluate(eu, {observed});
        QCOMPARE(initial.value("status"), QJsonValue("not-assessable"));
        QCOMPARE(ruleResult(initial, 0).value("status"), QJsonValue("warning"));
        observed["leqADb"] = 87.0;
        QCOMPARE(ruleResult(assessment::evaluate(eu, {observed}), 2).value("status"), QJsonValue("not-assessable"));
        observed["leqADb"] = 87.01;
        const auto evaluated = assessment::evaluate(eu, {observed});
        QCOMPARE(ruleResult(evaluated, 2).value("status"), QJsonValue("not-assessable"));
        QVERIFY(ruleResult(evaluated, 2).value("reason").toString().contains("attenuation"));
        QCOMPARE(evaluated.value("status"), QJsonValue("not-assessable"));
        for (int index : {3, 4, 5})
            QVERIFY(
                ruleResult(assessment::evaluate(eu, {observed}), index).value("label").toString().startsWith("LCpeak"));
        QVERIFY(ruleResult(assessment::evaluate(eu, {observed}), 5).value("reason").toString().contains("attenuation"));
    }

    void occupationalPressureBoundariesUseExactThresholds()
    {
        const auto definition = profile("eu-2003-10-ec");
        auto observed = point();
        observed["droppedFrames"] = "0";
        const double pressures[] = {112, 140, 200};
        for (int i = 0; i < 3; ++i) {
            const auto threshold = 20.0 * std::log10(pressures[i] / 20e-6);
            for (int direction : {-1, 0, 1}) {
                observed["lcpeakInterpolatedEstimateDb"] =
                    direction == 0 ? threshold
                                   : std::nextafter(threshold, direction < 0 ? -std::numeric_limits<double>::infinity()
                                                                             : std::numeric_limits<double>::infinity());
                const auto expected = i < 2 ? direction >= 0 ? "warning" : "under-limit" : "not-assessable";
                const auto evaluated = ruleResult(assessment::evaluate(definition, {observed}), i + 3);
                const auto preview = assessment::previewRules(definition, observed, true).at(i + 3).toObject();
                QCOMPARE(evaluated.value("status").toString(), QString(expected));
                QCOMPARE(preview.value("status"), evaluated.value("status"));
                QCOMPARE(evaluated.value("limitDb").toDouble(), threshold);
            }
        }
    }

    void sharedLocationCorrectionIsAppliedOnce()
    {
        auto observed = point();
        const auto location = transferLocation("FOH", "Front row", 3.5, -2.0, "guided comparison");
        observed["audienceLocation"] = location;
        observed["droppedFrames"] = "0";
        const auto definition = custom();
        auto rule = ruleResult(assessment::evaluate(definition, {observed}));
        QCOMPARE(rule.value("observedDb").toDouble(), 83.5);
        QCOMPARE(rule.value("status").toString(), "over-limit");
        auto preview = assessment::previewRules(definition, observed, true).first().toObject();
        QCOMPARE(preview.value("currentDb").toDouble(), 83.5);
        QCOMPARE(preview.value("correction").toString(), "A");
        rule = ruleResult(assessment::evaluate(custom("sampledPeakCDb", 130), {observed}));
        QCOMPARE(rule.value("observedDb").toDouble(), 128.0);
        QCOMPARE(rule.value("label").toString(), "LC sampled peak");
        QCOMPARE(rule.value("unit").toString(), "dB(C)");
        QCOMPARE(observed.value("leqADb").toDouble(), 80.0);
        auto disabled = location;
        disabled["enabled"] = false;
        observed["audienceLocation"] = disabled;
        QCOMPARE(ruleResult(assessment::evaluate(definition, {observed})).value("observedDb").toDouble(), 80.0);
        auto audiencePoint = observed;
        audiencePoint["clippedSamples"] = "0";
        const auto audience = profile("din15905-5-2022");
        const auto audiencePreview = assessment::previewRules(audience, audiencePoint, true);
        for (const auto& value : audiencePreview) {
            const auto audienceRule = value.toObject();
            if (audienceRule.value("correction") == "A" || audienceRule.value("correction") == "C")
                QCOMPARE(audienceRule.value("correctionDb").toDouble(), 0.0);
        }
    }

    void liveDisplayReferences()
    {
        const auto definition = custom();
        QJsonObject observation{{"observation", true}, {"leqADb", 80.0}};
        auto preview = assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("status").toString(), "under-limit");
        QCOMPARE(preview.value("label").toString(), "LAeq 1 min");
        QCOMPARE(preview.value("basis").toString(), "sliding-1-minute");
        QVERIFY(preview.value("referenceOnly").toBool());
        observation["leqADb"] = 80.1;
        preview = assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("status").toString(), "over-limit");
        observation["leqADb"] = "-inf";
        preview = assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("currentDb").toString(), "-inf");
        observation["leqADb"] = QJsonValue::Null;
        preview = assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("status").toString(), "not-assessable");
        QVERIFY(preview.value("currentDb").isNull());
        observation["leqADb"] = 80.0;
        preview = assessment::previewRules(definition, observation, false).first().toObject();
        QVERIFY(preview.value("currentDb").isNull());
        const auto audience = profile("din15905-5-2022");
        QVERIFY(!audience.isEmpty());
        for (const auto& rule : assessment::previewRules(audience, observation, true))
            QVERIFY(rule.toObject().value("currentDb").isNull());
        observation["sampledPeakCDb"] = 130.0;
        preview = assessment::previewRules(custom("sampledPeakCDb"), observation, true).first().toObject();
        QCOMPARE(preview.value("status").toString(), "not-assessable");
        QVERIFY(preview.value("currentDb").isNull());
        observation["observation"] = false;
        observation["clippedSamples"] = "0";
        observation["invalidSamples"] = "0";
        observation["droppedFrames"] = "0";
        preview = assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("status").toString(), "under-limit");
        observation["clippedSamples"] = "1";
        preview = assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("currentDb").toDouble(), 80.0);
        QVERIFY(preview.value("lowerBound").toBool());
        QCOMPARE(preview.value("status").toString(), "not-assessable");
        QVERIFY(!preview.value("reason").toString().isEmpty());
    }
    void clippedLevelsAreLowerBounds()
    {
        auto p = point();
        p["clippedSamples"] = "2350";
        const auto below = assessment::evaluate(custom("leqADb", 85.0), {p});
        QCOMPARE(below.value("status"), QJsonValue("not-assessable"));
        QCOMPARE(ruleResult(below).value("observedDb").toDouble(), 80.0);
        QVERIFY(ruleResult(below).value("lowerBound").toBool());
        QVERIFY(pointResult(below).value("lowerBound").toBool());
        QVERIFY(ruleResult(below).value("reason").toString().contains("lower bound"));
        const auto above = assessment::evaluate(custom("leqADb", 75.0), {p});
        QCOMPARE(above.value("status"), QJsonValue("over-limit"));
        QVERIFY(ruleResult(above).value("lowerBound").toBool());
        p["clippedSamples"] = "0";
        QVERIFY(!ruleResult(assessment::evaluate(custom("leqADb", 85.0), {p})).value("lowerBound").toBool());
    }
    void measurementRange()
    {
        const auto din = profile("din15905-5-2022");
        const auto location = directLocation("Audience");
        const auto narrow =
            assessment::measurementRange(din, location, math::Calibration::pressureScaleFromGainDb(-26.5));
        QCOMPARE(qRound(narrow.value("clipLevelDb").toDouble() * 10), 1135);
        QVERIFY(!narrow.value("sufficient").toBool());
        bool peak = false;
        for (const auto& entry : narrow.value("shortfalls").toArray())
            peak |= entry.toObject().value("requiredDb").toDouble() == 135.0;
        QVERIFY(peak);
        const auto wide = assessment::measurementRange(din, location, math::Calibration::pressureScaleFromGainDb(0.0));
        QVERIFY(wide.value("sufficient").toBool());
        QVERIFY(assessment::measurementRange(din, location, 0.0).isEmpty());
    }
    void catalog();
    void customBoundaries();
    void silence();
    void actualDurationNoExtrapolation();
    void invalidEvidence_data();
    void invalidEvidence();
    void invalidProfiles();
    void missingAndUnknownMetrics();
    void independentPointsAndUnknownDominates();
    void immutableSnapshot();
    void audienceLimitsAndCorrections();
    void audienceMissingDataAndHistory();
    void audiencePartialWindowsDoNotBecomeLimitResults();
    void customSlidingAndInterpolatedPeakRules();
    void customClockRulesRequireCompleteWindows();
    void metricCatalogMatchesProfileValidationAndAvailability();
    void thresholdComparisonsHonorBoundaries();
    void eventTriggerRulesFollowProfileAndLocation();
    void everyAssessmentSentenceIsRegistered();
    void registeredSentencesRoundTrip();
};

void TestAssessment::eventTriggerRulesFollowProfileAndLocation()
{
    auto definition = custom("sampledPeakCDb", 95);
    auto saved = definition.value("assessmentRules").toArray();
    saved.append(QJsonObject{{"id", "interpolated"},
                             {"metric", "lcpeakInterpolatedEstimateDb"},
                             {"limitDb", 135},
                             {"comparison", "less-than"}});
    saved.append(QJsonObject{{"id", "sliding"},
                             {"metric", "rollingLeqADb"},
                             {"windowMinutes", 15},
                             {"limitDb", 95},
                             {"comparison", "less-or-equal"}});
    saved.append(
        QJsonObject{{"id", "clock-a"}, {"metric", "clock30mA"}, {"limitDb", 99}, {"comparison", "less-or-equal"}});
    saved.append(
        QJsonObject{{"id", "clock-c"}, {"metric", "clock30mC"}, {"limitDb", 118}, {"comparison", "less-or-equal"}});
    saved.append(
        QJsonObject{{"id", "whole-recording"}, {"metric", "leqADb"}, {"limitDb", 90}, {"comparison", "less-or-equal"}});
    definition["assessmentRules"] = saved;
    auto location = transferLocation("FOH", "Audience", 3.5, -2.0, "guided comparison");
    QVector<assessment::EventTriggerRule> rules;
    QStringList unavailable;
    QString error;
    QVERIFY2(assessment::eventTriggerRules(definition, location, rules, unavailable, error), qPrintable(error));
    QCOMPARE(unavailable, QStringList{"whole-recording"});
    QCOMPARE(rules.size(), 5);
    QCOMPARE(rules.at(0).trigger, assessment::EventTriggerMetric::SampledPeakC);
    QCOMPARE(rules.at(0).correctionDb, -2.0);
    QCOMPARE(rules.at(1).trigger, assessment::EventTriggerMetric::InterpolatedPeakC);
    QCOMPARE(rules.at(1).comparison, "less-than");
    QCOMPARE(rules.at(2).trigger, assessment::EventTriggerMetric::SlidingLeqA);
    QCOMPARE(rules.at(2).correctionDb, 3.5);
    QCOMPARE(rules.at(2).windowMinutes, 15);
    QCOMPARE(rules.at(0).windowMinutes, 0);
    QCOMPARE(rules.at(3).trigger, assessment::EventTriggerMetric::ClockLeqA);
    QCOMPARE(rules.at(4).trigger, assessment::EventTriggerMetric::ClockLeqC);

    location["enabled"] = false;
    QVERIFY(assessment::eventTriggerRules(definition, location, rules, unavailable, error));
    for (const auto& rule : rules)
        QCOMPARE(rule.correctionDb, 0.0);
    location["enabled"] = true;
    location.remove("evidence");
    QVERIFY(!assessment::eventTriggerRules(definition, location, rules, unavailable, error));
    QVERIFY(rules.isEmpty());
    QVERIFY(unavailable.isEmpty());
    QVERIFY(!error.isEmpty());

    const auto audience = profile("din15905-5-2022");
    QVERIFY(!assessment::eventTriggerRules(audience, {}, rules, unavailable, error));
    location["evidence"] = "guided comparison";
    QVERIFY(assessment::eventTriggerRules(audience, location, rules, unavailable, error));
    QCOMPARE(rules.size(), 2);
    QVERIFY(unavailable.isEmpty());
    QCOMPARE(rules.at(0).correctionDb, 3.5);
    QCOMPARE(rules.at(1).correctionDb, -2.0);
}

void TestAssessment::metricCatalogMatchesProfileValidationAndAvailability()
{
    auto evidence = point();
    evidence["slowMaximumADb"] = 87.0;
    evidence["lcpeakInterpolatedEstimateDb"] = 131.0;
    evidence["profileLevels"] =
        QJsonObject{{"clock30mA", QJsonObject{{"valid", true}, {"complete", true}, {"maximumCompleteDb", 82.0}}},
                    {"clock30mC", QJsonObject{{"valid", true}, {"complete", true}, {"maximumCompleteDb", 84.0}}},
                    {"rolling1mA", rollingWindow(85.0, 84.0)},
                    {"rolling1mC", rollingWindow(87.0, 86.0)}};
    QSet<QString> seen;
    bool foundUnsupportedImpulse = false;
    for (const auto& value : assessment::metricCatalog()) {
        const auto descriptor = value.toObject();
        const auto id = descriptor.value("id").toString();
        QVERIFY(!id.isEmpty());
        QVERIFY(!seen.contains(id));
        seen.insert(id);
        QCOMPARE(assessment::correctionCurve(id), descriptor.value("correction").toString());
        const auto definition = custom(id, 500.0);
        const auto validation = assessment::validateProfile(definition);
        QCOMPARE(validation.isEmpty(), descriptor.value("customRule").toBool());
        if (descriptor.value("customRule").toBool()) {
            const auto evaluation = assessment::evaluate(definition, {evidence});
            QCOMPARE(evaluation.value("status").toString(), descriptor.value("recordingAvailable").toBool()
                                                                ? QStringLiteral("under-limit")
                                                                : QStringLiteral("not-assessable"));
        }
        if (id == "impulseMaximumADb") {
            foundUnsupportedImpulse = true;
            QVERIFY(!descriptor.value("recordingAvailable").toBool());
        }
        if (id == "leqADb") {
            QVERIFY(descriptor.value("observationAvailable").toBool());
            QCOMPARE(descriptor.value("observationBasis").toString(), "sliding-1-minute");
        }
        if (id == "rollingLeqADb" || id == "rollingLeqCDb") {
            QVERIFY(descriptor.value("audienceRule").toBool());
            QCOMPARE(descriptor.value("windowConfiguration").toString(), "windowMinutes");
            QCOMPARE(descriptor.value("windowOptionsMinutes").toArray(), QJsonArray({1, 5, 10, 15, 30, 60, 120}));
        }
    }
    QVERIFY(foundUnsupportedImpulse);
    for (const auto& profileValue : assessment::profileCatalog()) {
        const auto definition = profileValue.toObject();
        if (definition.value("kind") != "audience")
            continue;
        for (const auto& ruleValue : definition.value("assessmentRules").toArray())
            QVERIFY(seen.contains(ruleValue.toObject().value("metric").toString()));
    }
    QVERIFY(assessment::correctionCurve("unknownADb").isEmpty());
}

void TestAssessment::thresholdComparisonsHonorBoundaries()
{
    const auto below = assessment::exceedsLimit(94.9, 95.0, "less-than");
    const auto strictEqual = assessment::exceedsLimit(95.0, 95.0, "less-than");
    const auto inclusiveEqual = assessment::exceedsLimit(95.0, 95.0, "less-or-equal");
    const auto above = assessment::exceedsLimit(95.1, 95.0, "less-or-equal");
    const auto silence = assessment::exceedsLimit(-std::numeric_limits<double>::infinity(), 95.0, "less-than");
    QVERIFY(below && !*below);
    QVERIFY(strictEqual && *strictEqual);
    QVERIFY(inclusiveEqual && !*inclusiveEqual);
    QVERIFY(above && *above);
    QVERIFY(silence && !*silence);
    QVERIFY(!assessment::exceedsLimit(std::numeric_limits<double>::quiet_NaN(), 95.0, "less-than"));
    QVERIFY(!assessment::exceedsLimit(95.0, std::numeric_limits<double>::infinity(), "less-than"));
    QVERIFY(!assessment::exceedsLimit(95.0, 95.0, "unknown"));

    auto definition = custom();
    auto rule = definition.value("assessmentRules").toArray().first().toObject();
    rule["comparison"] = "unknown";
    definition["assessmentRules"] = QJsonArray{rule};
    const auto preview =
        assessment::previewRules(definition, {{"observation", true}, {"leqADb", 80.0}}, true).first().toObject();
    QCOMPARE(preview.value("status").toString(), "not-assessable");
    QVERIFY(preview.value("currentDb").isNull());
    QVERIFY(!preview.value("reason").toString().isEmpty());
}

void TestAssessment::catalog()
{
    QVERIFY(assessment::profileCatalog().size() >= 2);
    for (const auto& entry : assessment::profileCatalog()) {
        const auto p = entry.toObject();
        QVERIFY(p.value("id") != "audience-de");
        QVERIFY(p.value("id") != "immission-de");
        QVERIFY(p.value("id") != "occupational-eu");
        if (p.value("kind") == "audience")
            QVERIFY(assessment::validateProfile(p).isEmpty());
    }
    for (const auto& id : {"audience-de", "immission-de", "occupational-eu"}) {
        const QJsonObject obsolete{{"id", id}, {"revision", 2}, {"assessmentRules", QJsonArray{}}};
        const auto result = assessment::evaluate(obsolete, {point()});
        QCOMPARE(result.value("status"), QJsonValue("not-assessable"));
        QVERIFY(!result.value("reason").toString().isEmpty());
    }
    QCOMPARE(profile("custom").value("revision").toInt(), 2);
    QVERIFY(!assessment::validateProfile(profile("custom")).isEmpty());
}

void TestAssessment::audienceLimitsAndCorrections()
{
    const auto dinProfile = profile("din15905-5-2022");
    QCOMPARE(dinProfile.value("revision"), QJsonValue(5));
    auto p = point();
    p["audienceLocation"] = transferLocation("FOH", "Front row", 3.0, -2.0, "Comparison measurement 2026-11-03");
    p["profileLevels"] = QJsonObject{{"clock30mA", QJsonObject{{"currentDb", 96.0},
                                                               {"maximumDb", 96.0},
                                                               {"maximumCompleteDb", 96.0},
                                                               {"valid", true},
                                                               {"complete", true},
                                                               {"currentObservedSeconds", 1800.0}}}};
    p["lcpeakInterpolatedEstimateDb"] = 137.0;
    const auto result = assessment::evaluate(dinProfile, {p});
    QCOMPARE(result.value("status"), QJsonValue("warning"));
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(99.0));
    QCOMPARE(ruleResult(result, 1).value("observedDb"), QJsonValue(135.0));
    p["lcpeakInterpolatedEstimateDb"] = 137.001;
    QCOMPARE(assessment::evaluate(dinProfile, {p}).value("status"), QJsonValue("over-limit"));
    p["lcpeakInterpolatedEstimateDb"] = "-inf";
    auto windows = p.value("profileLevels").toObject();
    auto block = windows.value("clock30mA").toObject();
    block["currentDb"] = "-inf";
    block["maximumDb"] = "-inf";
    block["maximumCompleteDb"] = "-inf";
    windows["clock30mA"] = block;
    p["profileLevels"] = windows;
    QCOMPARE(assessment::evaluate(dinProfile, {p}).value("status"), QJsonValue("under-limit"));
    auto tampered = dinProfile;
    tampered["source"] = "Invented";
    QVERIFY(!assessment::validateProfile(tampered).isEmpty());
}

void TestAssessment::audienceMissingDataAndHistory()
{
    auto p = point();
    p["audienceLocation"] = directLocation("Audience");
    p["lcpeakInterpolatedEstimateDb"] = 136;
    const auto result = assessment::evaluate(profile("din15905-5-2022"), {p});
    QCOMPARE(result.value("status"), QJsonValue("over-limit"));
    QVERIFY(result.value("incompleteEvidence").toBool());
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("not-assessable"));
    QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("over-limit"));
    auto invalidLocation = p.value("audienceLocation").toObject();
    invalidLocation["bands"] =
        QJsonArray{QJsonObject{{"frequencyHz", 1000.0}, {"transferDb", 2.0}, {"monitorDb", 0.0}}};
    QVERIFY(!assessment::validateAudienceLocation(invalidLocation).isEmpty());
    p["clippedSamples"] = "1";
    QCOMPARE(assessment::evaluate(profile("din15905-5-2022"), {p}).value("status"), QJsonValue("over-limit"));
    p["lcpeakInterpolatedEstimateDb"] = 120;
    QCOMPARE(assessment::evaluate(profile("din15905-5-2022"), {p}).value("status"), QJsonValue("not-assessable"));
    p["lcpeakInterpolatedEstimateDb"] = 136;
    p["profileLevels"] =
        QJsonObject{{"clock30mA", QJsonObject{{"valid", false}, {"maximumCompleteDb", 100.0}, {"maximumDb", 100.0}}}};
    const auto history = assessment::evaluate(profile("din15905-5-2022"), {p});
    QCOMPARE(history.value("status"), QJsonValue("over-limit"));
    QVERIFY(history.value("incompleteEvidence").toBool());
    QCOMPARE(ruleResult(history).value("observedDb"), QJsonValue(100.0));
    QVERIFY(ruleResult(history).value("currentDb").isNull());

    p["clippedSamples"] = "0";
    p["profileLevels"] = QJsonObject{{"clock30mA", QJsonObject{{"valid", true},
                                                               {"complete", true},
                                                               {"currentDb", 92.0},
                                                               {"maximumDb", 92.0},
                                                               {"maximumCompleteDb", 92.0}}},
                                     {"clock30mC", QJsonObject{{"valid", true},
                                                               {"complete", true},
                                                               {"currentDb", 110.0},
                                                               {"maximumDb", 118.0},
                                                               {"maximumCompleteDb", 118.0}}}};
    const auto vienna = assessment::evaluate(profile("audience-at-vienna-2020"), {p});
    QCOMPARE(vienna.value("status"), QJsonValue("warning"));
    QCOMPARE(ruleResult(vienna, 1).value("observedDb"), QJsonValue(118.0));
    p["profileLevels"] = QJsonObject{
        {"clock30mA", QJsonObject{{"valid", true}, {"complete", false}, {"currentDb", 100.1}, {"maximumDb", 100.1}}}};
    const auto viennaIncomplete = assessment::evaluate(profile("audience-at-vienna-2020"), {p});
    QCOMPARE(viennaIncomplete.value("status"), QJsonValue("not-assessable"));
    QVERIFY(viennaIncomplete.value("incompleteEvidence").toBool());
    QCOMPARE(ruleResult(viennaIncomplete).value("currentDb"), QJsonValue(100.1));
    QCOMPARE(ruleResult(viennaIncomplete).value("status"), QJsonValue("warning"));
    QVERIFY(ruleResult(viennaIncomplete).value("provisional").toBool());
}

void TestAssessment::audiencePartialWindowsDoNotBecomeLimitResults()
{
    auto p = point();
    p["audienceLocation"] = directLocation("Audience");
    p["lcpeakInterpolatedEstimateDb"] = 130.0;
    auto window = QJsonObject{
        {"valid", true}, {"complete", false}, {"currentDb", 120.0}, {"maximumDb", 120.0}, {"maximumCompleteDb", 99.0}};
    p["profileLevels"] = QJsonObject{{"clock30mA", window}};
    // A running window above the limit is a provisional warning, not yet an exceedance.
    auto result = assessment::evaluate(profile("din15905-5-2022"), {p});
    QCOMPARE(result.value("status"), QJsonValue("warning"));
    QVERIFY(result.value("provisional").toBool());
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("warning"));
    QCOMPARE(ruleResult(result).value("currentDb"), QJsonValue(120.0));
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(99.0));

    // Observed energy alone above the limit for the whole window is certain.
    window["currentLowerBoundDb"] = 99.5;
    window["maximumLowerBoundDb"] = 100.5;
    p["profileLevels"] = QJsonObject{{"clock30mA", window}};
    result = assessment::evaluate(profile("din15905-5-2022"), {p});
    QCOMPARE(result.value("status"), QJsonValue("over-limit"));
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(100.5));
    QCOMPARE(ruleResult(result).value("assessedWindow"), QJsonValue("observed-energy"));

    // 1200 s at 90 dB leave a budget for the remaining 600 s; a recent level above it is at risk.
    window.remove("maximumLowerBoundDb");
    window["maximumCompleteDb"] = QJsonValue::Null;
    window["currentDb"] = 90.0;
    window["currentLowerBoundDb"] = 90.0 + 10.0 * std::log10(1200.0 / 1800.0);
    window["currentRemainingSeconds"] = 600.0;
    window["recentDb"] = 90.0;
    p["profileLevels"] = QJsonObject{{"clock30mA", window}};
    result = assessment::evaluate(profile("din15905-5-2022"), {p});
    // Without a complete window, a running window below its budget establishes nothing yet.
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("not-assessable"));
    QVERIFY(ruleResult(result).value("provisional").toBool());
    const double budget = ruleResult(result).value("remainingBudgetDb").toDouble();
    QVERIFY(std::abs(budget - 10.0 * std::log10((std::pow(10.0, 9.9) - std::pow(10.0, 9.0) * 1200.0 / 1800.0) * 3.0)) <
            1e-9);
    window["recentDb"] = budget + 0.1;
    p["profileLevels"] = QJsonObject{{"clock30mA", window}};
    result = assessment::evaluate(profile("din15905-5-2022"), {p});
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("warning"));

    window = QJsonObject{{"valid", true}, {"complete", false}, {"maximumCompleteDb", 99.0}};
    window["currentDb"] = 85.0;
    window["maximumCompleteDb"] = 100.0;
    p["profileLevels"] = QJsonObject{{"clock30mA", window}};
    result = assessment::evaluate(profile("din15905-5-2022"), {p});
    // An earlier complete window exceeding the limit is certain, not provisional.
    QCOMPARE(result.value("status"), QJsonValue("over-limit"));
    QVERIFY(!result.value("incompleteEvidence").toBool());
    QVERIFY(!result.value("provisional").toBool());
    QCOMPARE(ruleResult(result).value("assessedWindow"), QJsonValue("complete"));
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(100.0));
    QCOMPARE(ruleResult(result).value("currentDb"), QJsonValue(85.0));
}

void TestAssessment::customSlidingAndInterpolatedPeakRules()
{
    auto p = point();
    p["profileLevels"] = QJsonObject{{"rolling1mA", rollingWindow(82.0, 78.0)}};
    auto result = assessment::evaluate(custom("rollingLeqADb", 80.0), {p});
    QCOMPARE(result.value("status"), QJsonValue("over-limit"));
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(82.0));
    QCOMPARE(ruleResult(result).value("currentDb"), QJsonValue(78.0));
    QCOMPARE(ruleResult(result).value("windowMinutes"), QJsonValue(1));
    QCOMPARE(ruleResult(result).value("label"), QJsonValue("Max LAeq,1 min (sliding)"));
    QCOMPARE(ruleResult(result).value("assessmentBasis"), QJsonValue("maximum-full-window"));
    // Without a full valid window of the rule's length the rule is not assessable.
    auto windows = p.value("profileLevels").toObject();
    auto minute = windows.value("rolling1mA").toObject();
    minute["maximumFullDb"] = QJsonValue::Null;
    windows["rolling1mA"] = minute;
    p["profileLevels"] = windows;
    QCOMPARE(assessment::evaluate(custom("rollingLeqADb", 80.0), {p}).value("status"), QJsonValue("not-assessable"));
    minute["maximumFullDb"] = "-inf";
    windows["rolling1mA"] = minute;
    p["profileLevels"] = windows;
    QCOMPARE(assessment::evaluate(custom("rollingLeqADb", 80.0), {p}).value("status"), QJsonValue("under-limit"));
    // A window the archive does not hold is not assessable.
    windows.remove("rolling1mA");
    p["profileLevels"] = windows;
    QCOMPARE(assessment::evaluate(custom("rollingLeqADb", 80.0), {p}).value("status"), QJsonValue("not-assessable"));
    // The rule defines its own window; several windows and both weightings can be combined.
    auto windowed = custom("rollingLeqADb", 80.0);
    auto fiveMinutes = windowed.value("assessmentRules").toArray().first().toObject();
    fiveMinutes["windowMinutes"] = 5;
    auto tenMinutesC = fiveMinutes;
    tenMinutesC["id"] = "operator-rule-2";
    tenMinutesC["metric"] = "rollingLeqCDb";
    tenMinutesC["windowMinutes"] = 10;
    tenMinutesC["limitDb"] = 100.0;
    windowed["assessmentRules"] = QJsonArray{fiveMinutes, tenMinutesC};
    QVERIFY(assessment::validateProfile(windowed).isEmpty());
    p["profileLevels"] =
        QJsonObject{{"rolling5mA", rollingWindow(79.0, 70.0)}, {"rolling10mC", rollingWindow(101.0, 90.0)}};
    result = assessment::evaluate(windowed, {p});
    QCOMPARE(ruleResult(result, 0).value("status"), QJsonValue("under-limit"));
    QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("over-limit"));
    QCOMPARE(ruleResult(result, 1).value("label"), QJsonValue("Max LCeq,10 min (sliding)"));
    // An enclosing window is labelled as such.
    auto enclosing = rollingWindow(79.0, 70.0);
    enclosing["maximumFullWindowExact"] = false;
    p["profileLevels"] = QJsonObject{{"rolling5mA", enclosing}, {"rolling10mC", rollingWindow(90.0, 90.0)}};
    QCOMPARE(ruleResult(assessment::evaluate(windowed, {p}), 0).value("assessmentBasis"),
             QJsonValue("maximum-enclosing-full-window"));
    auto invalid = fiveMinutes;
    invalid["windowMinutes"] = 7;
    windowed["assessmentRules"] = QJsonArray{invalid};
    QVERIFY(!assessment::validateProfile(windowed).isEmpty());
    invalid.remove("windowMinutes");
    windowed["assessmentRules"] = QJsonArray{invalid};
    QVERIFY(!assessment::validateProfile(windowed).isEmpty());
    // The location correction applies to the compared and the current value.
    auto corrected = custom("rollingLeqCDb", 100.0);
    p["profileLevels"] = QJsonObject{{"rolling1mC", rollingWindow(99.0, 98.0)}};
    p["audienceLocation"] = transferLocation("FOH", "Audience", 0.0, 2.0, "comparison");
    result = assessment::evaluate(corrected, {p});
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("over-limit"));
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(101.0));
    QCOMPARE(ruleResult(result).value("currentDb"), QJsonValue(100.0));
    p.remove("audienceLocation");
    p.remove("profileLevels");

    p["lcpeakInterpolatedEstimateDb"] = 135.0;
    auto definition = custom("lcpeakInterpolatedEstimateDb", 135.0);
    auto rule = definition.value("assessmentRules").toArray().first().toObject();
    rule["comparison"] = "less-than";
    definition["assessmentRules"] = QJsonArray{rule};
    QVERIFY(assessment::validateProfile(definition).isEmpty());
    QCOMPARE(assessment::evaluate(definition, {p}).value("status"), QJsonValue("over-limit"));
    rule["comparison"] = "less-or-equal";
    definition["assessmentRules"] = QJsonArray{rule};
    QCOMPARE(assessment::evaluate(definition, {p}).value("status"), QJsonValue("under-limit"));
}

void TestAssessment::customClockRulesRequireCompleteWindows()
{
    auto p = point();
    auto window = QJsonObject{{"valid", true}, {"complete", false}, {"currentDb", 120.0}, {"maximumCompleteDb", 79.0}};
    p["profileLevels"] = QJsonObject{{"clock30mA", window}};
    auto result = assessment::evaluate(custom("clock30mA", 80.0), {p});
    QCOMPARE(result.value("status"), QJsonValue("warning"));
    QVERIFY(result.value("provisional").toBool());
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(79.0));
    QCOMPARE(ruleResult(result).value("currentDb"), QJsonValue(120.0));

    window["maximumCompleteDb"] = 81.0;
    p["profileLevels"] = QJsonObject{{"clock30mA", window}};
    result = assessment::evaluate(custom("clock30mA", 80.0), {p});
    QCOMPARE(result.value("status"), QJsonValue("over-limit"));
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("over-limit"));
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(81.0));

    window["complete"] = true;
    window["currentDb"] = 80.0;
    window["maximumCompleteDb"] = 80.0;
    p["profileLevels"] = QJsonObject{{"clock30mA", window}};
    auto definition = custom("clock30mA", 80.0);
    QCOMPARE(assessment::evaluate(definition, {p}).value("status"), QJsonValue("under-limit"));
    auto rule = definition.value("assessmentRules").toArray().first().toObject();
    rule["comparison"] = "less-than";
    definition["assessmentRules"] = QJsonArray{rule};
    QCOMPARE(assessment::evaluate(definition, {p}).value("status"), QJsonValue("over-limit"));

    p["audienceLocation"] = transferLocation("FOH", "Audience", 3.0, -2.0, "Comparison measurement");
    result = assessment::evaluate(custom("clock30mA", 82.0), {p});
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(83.0));
    QCOMPARE(ruleResult(result).value("currentDb"), QJsonValue(83.0));
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("over-limit"));
}

void TestAssessment::customBoundaries()
{
    auto p = point();
    for (const double value : {79.999999, 80.0, 80.000001}) {
        p.insert("leqADb", value);
        const auto result = assessment::evaluate(custom(), {p});
        QCOMPARE(result.value("status"), QJsonValue(value <= 80.0 ? "under-limit" : "over-limit"));
        const auto rule = ruleResult(result);
        QCOMPARE(rule.value("limitDb"), QJsonValue(80.0));
        QCOMPARE(rule.value("id"), QJsonValue("operator-rule-1"));
        QCOMPARE(rule.value("profileRevision"), QJsonValue(2));
        QCOMPARE(rule.value("profileSource"), custom().value("source"));
    }
}

void TestAssessment::silence()
{
    auto p = point();
    p.insert("leqADb", "-inf");
    p.insert("sampledPeakCDb", "-inf");
    for (const auto& metric : {"leqADb", "laeDb", "lex8hDb", "sampledPeakCDb"}) {
        const auto result = assessment::evaluate(custom(metric, -300), {p});
        QCOMPARE(result.value("status"), QJsonValue("under-limit"));
        QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue("-inf"));
    }
}

void TestAssessment::actualDurationNoExtrapolation()
{
    const auto result = assessment::evaluate(custom("lex8hDb", 80), {point()});
    const auto values = pointResult(result).value("metrics").toObject();
    QVERIFY(std::abs(values.value("laeDb").toDouble() - (80 + 10 * std::log10(3600.0))) < 1e-10);
    QVERIFY(std::abs(values.value("lex8hDb").toDouble() - (80 - 10 * std::log10(8.0))) < 1e-10);
    auto p = point();
    p.insert("durationSeconds", 28800);
    QCOMPARE(pointResult(assessment::evaluate(custom(), {p})).value("metrics").toObject().value("lex8hDb"),
             QJsonValue(80));
    p.insert("durationSeconds", 57600);
    QVERIFY(pointResult(assessment::evaluate(custom(), {p})).value("metrics").toObject().value("lex8hDb").toDouble() >
            80);
    p.insert("missingSamples", "1");
    const auto incomplete = assessment::evaluate(custom("lex8hDb"), {p});
    QCOMPARE(incomplete.value("status"), QJsonValue("not-assessable"));
    QVERIFY(ruleResult(incomplete).value("observedDb").isNull());
}

void TestAssessment::invalidEvidence_data()
{
    QTest::addColumn<QString>("key");
    QTest::addColumn<QJsonValue>("value");
    QTest::newRow("coverage false") << QString("inputComplete") << QJsonValue(false);
    QTest::newRow("coverage unknown") << QString("inputComplete") << QJsonValue(QJsonValue::Null);
    QTest::newRow("coverage wrong type") << QString("inputComplete") << QJsonValue("true");
    QTest::newRow("zero duration") << QString("durationSeconds") << QJsonValue(0);
    QTest::newRow("negative duration") << QString("durationSeconds") << QJsonValue(-1);
    QTest::newRow("null duration") << QString("durationSeconds") << QJsonValue(QJsonValue::Null);
    QTest::newRow("string duration") << QString("durationSeconds") << QJsonValue("3600");
    QTest::newRow("infinite duration") << QString("durationSeconds")
                                       << QJsonValue(std::numeric_limits<double>::infinity());
    for (const auto* key : {"clippedSamples", "invalidSamples", "missingSamples"}) {
        if (QString(key) != "clippedSamples")
            QTest::newRow(qPrintable(QString(key) + " nonzero")) << QString(key) << QJsonValue("1");
        QTest::newRow(qPrintable(QString(key) + " unknown")) << QString(key) << QJsonValue(QJsonValue::Null);
        QTest::newRow(qPrintable(QString(key) + " numeric")) << QString(key) << QJsonValue(0);
        QTest::newRow(qPrintable(QString(key) + " malformed")) << QString(key) << QJsonValue("garbage");
        QTest::newRow(qPrintable(QString(key) + " negative")) << QString(key) << QJsonValue("-1");
    }
}

void TestAssessment::invalidEvidence()
{
    QFETCH(QString, key);
    QFETCH(QJsonValue, value);
    auto p = point();
    p.insert(key, value);
    const auto result = assessment::evaluate(custom(), {p});
    QCOMPARE(result.value("status"), QJsonValue("not-assessable"));
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("not-assessable"));
    QVERIFY(ruleResult(result).value("observedDb").isNull());
    QVERIFY(!ruleResult(result).value("reason").toString().isEmpty());
}

void TestAssessment::invalidProfiles()
{
    QVERIFY(assessment::validateProfile(custom()).isEmpty());
    QVERIFY(!assessment::validateProfile(profile("custom")).isEmpty());
    for (const auto& revision : {QJsonValue(), QJsonValue(1), QJsonValue(3), QJsonValue("2"), QJsonValue(2.5)}) {
        auto saved = custom();
        saved.insert("revision", revision);
        QVERIFY(!assessment::validateProfile(saved).isEmpty());
        QCOMPARE(assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    }
    auto saved = custom();
    saved.insert("id", "future-standard");
    QCOMPARE(assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    saved = custom();
    saved.insert("source", "");
    QCOMPARE(assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    saved = profile("din15905-5-2022");
    saved["source"] = "Changed standard";
    QCOMPARE(assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    saved = custom();
    auto rules = saved.value("assessmentRules").toArray();
    rules.append(rules.at(0));
    saved.insert("assessmentRules", rules);
    QCOMPARE(assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
}

void TestAssessment::missingAndUnknownMetrics()
{
    for (const auto& value : {QJsonValue(), QJsonValue("80"), QJsonValue("inf"), QJsonValue("NaN"), QJsonValue(false),
                              QJsonValue(QJsonValue::Null), QJsonValue(std::numeric_limits<double>::infinity()),
                              QJsonValue(std::numeric_limits<double>::quiet_NaN())}) {
        auto p = point();
        p.insert("leqADb", value);
        QCOMPARE(assessment::evaluate(custom(), {p}).value("status"), QJsonValue("not-assessable"));
    }
    for (const auto& metric : {"not-a-metric", "slowMaximumADb"}) {
        QCOMPARE(assessment::evaluate(custom(metric), {point()}).value("status"), QJsonValue("not-assessable"));
    }
    for (const auto& limit : {QJsonValue(), QJsonValue("80"), QJsonValue(QJsonValue::Null),
                              QJsonValue(std::numeric_limits<double>::infinity())}) {
        auto saved = custom();
        auto rule = saved.value("assessmentRules").toArray().at(0).toObject();
        rule.insert("limitDb", limit);
        saved.insert("assessmentRules", QJsonArray{rule});
        QCOMPARE(assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    }
    QCOMPARE(assessment::evaluate(custom(), {}).value("status"), QJsonValue("not-assessable"));
    QCOMPARE(assessment::evaluate(custom(), {QJsonValue(QJsonValue::Null)}).value("status"),
             QJsonValue("not-assessable"));
}

void TestAssessment::independentPointsAndUnknownDominates()
{
    const auto saved = custom("lex8hDb", 72);
    const auto result = assessment::evaluate(saved, {point(), point()});
    QCOMPARE(result.value("status"), QJsonValue("under-limit"));
    const auto points = result.value("points").toArray();
    QCOMPARE(points.at(0).toObject().value("metrics"), points.at(1).toObject().value("metrics"));
    auto bad = point();
    bad.remove("invalidSamples");
    QCOMPARE(assessment::evaluate(saved, {point(), bad}).value("status"), QJsonValue("not-assessable"));
    auto loud = point();
    loud.insert("leqADb", 120);
    QCOMPARE(assessment::evaluate(saved, {loud, bad}).value("status"), QJsonValue("not-assessable"));
    QCOMPARE(assessment::evaluate(saved, {point(), loud}).value("status"), QJsonValue("over-limit"));
}

void TestAssessment::immutableSnapshot()
{
    const auto saved = custom();
    const QJsonArray points{point()};
    const auto originalProfile = saved;
    const auto originalPoints = points;
    const auto result = assessment::evaluate(saved, points);
    QCOMPARE(saved, originalProfile);
    QCOMPARE(points, originalPoints);
    QCOMPARE(result.value("profile"), QJsonValue(saved));
    auto changed = custom("leqADb", 70);
    QCOMPARE(assessment::evaluate(changed, points).value("status"), QJsonValue("over-limit"));
    QCOMPARE(assessment::evaluate(saved, points).value("status"), QJsonValue("under-limit"));
}

// A sentence that is not registered is not translated by the report; every sentence the assessment stores is.
void TestAssessment::everyAssessmentSentenceIsRegistered()
{
    QSet<QString> sentences;
    const auto points = coveragePoints();
    for (const auto& definition : coverageProfiles()) {
        const bool customProfile = definition.value("id") == "custom";
        collectSentences(assessment::evaluate(definition, points), sentences, customProfile);
        collectSentences(assessment::evaluate(definition, {}), sentences, customProfile);
    }
    QStringList unregistered;
    QSet<QString> reached;
    for (const auto& sentence : std::as_const(sentences)) {
        const auto stored = assessment::parseText(sentence);
        if (stored)
            reached.insert(QString::fromUtf8(stored->sourceText));
        else
            unregistered << sentence;
    }
    QVERIFY2(unregistered.isEmpty(), qPrintable("Not registered in assessmenttext.cpp: " + unregistered.join(" | ")));
    // Profile validation excludes an invalid comparison or limit, so only the live preview reaches this sentence.
    reached.insert(assessment::sentence(assessment::Text::LimitComparisonInvalid));
    // The metric catalog lists these labels; every rule result carries a label of its own, so no evaluation stores them.
    for (const auto text : {assessment::Text::MetricTwaDosimeter, assessment::Text::MetricRollingLeqA,
                            assessment::Text::MetricRollingLeqC})
        reached.insert(assessment::sentence(text));
    QStringList unreached;
    for (const auto& source : assessment::sourceTexts())
        if (!reached.contains(source))
            unreached << source;
    QVERIFY2(unreached.isEmpty(), qPrintable("Never emitted by the coverage points: " + unreached.join(" | ")));
}

void TestAssessment::registeredSentencesRoundTrip()
{
    const auto sources = assessment::sourceTexts();
    QCOMPARE(sources.size(), int(assessment::Text::Count));
    QCOMPARE(QSet<QString>(sources.begin(), sources.end()).size(), sources.size());
    for (int i = 0; i < int(assessment::Text::Count); ++i) {
        const auto text = assessment::Text(i);
        QVERIFY(!sources.at(i).isEmpty());
        QStringList arguments;
        for (int placeholder = 1; sources.at(i).contains(QStringLiteral("%%1").arg(placeholder)); ++placeholder)
            arguments << QString::number(placeholder * 11);
        const auto sentence = assessment::sentence(text, arguments);
        QVERIFY2(!sentence.contains('%'), qPrintable(sentence));
        const auto stored = assessment::parseText(sentence);
        QVERIFY2(stored.has_value(), qPrintable(sentence));
        QCOMPARE(QString::fromUtf8(stored->sourceText), sources.at(i));
        QCOMPARE(stored->arguments, arguments);
    }
    QCOMPARE(assessment::sentence(assessment::Text::NoCompleteRollingWindow, {"15"}),
             QString("The recording has no complete valid 15-minute window."));
    QVERIFY(!assessment::parseText("Free text").has_value());
    QVERIFY(!assessment::parseText({}).has_value());
}

QTEST_APPLESS_MAIN(TestAssessment)
#include "tst_assessment.moc"
