#include <QtTest>

#include "measurement/assessment.h"

#include <limits>

using namespace soundlevel;

namespace {

QJsonObject profile(const QString &id)
{
    for (const auto &entry : Assessment::profileCatalog()) {
        if (entry.toObject().value("id") == id)
            return entry.toObject();
    }
    for (const auto &entry : Assessment::legacyProfileCatalog())
        if (entry.toObject().value("id") == id)
            return entry.toObject();
    return {};
}

QJsonObject custom(const QString &metric = "leqADb", double limit = 80.0)
{
    auto result = profile("custom");
    result.insert("source", "Operator test threshold, not a standard.");
    result.insert("assessmentRules", QJsonArray{QJsonObject{
        {"id", "operator-rule-1"}, {"metric", metric}, {"limitDb", limit},
        {"comparison", "less-or-equal"}
    }});
    return result;
}

QJsonObject point()
{
    return {{"id", "fixed-point-1"}, {"inputComplete", true}, {"durationSeconds", 3600.0},
            {"leqADb", 80.0}, {"leqCDb", 82.0}, {"leqZDb", 83.0},
            {"sampledPeakCDb", 130.0}, {"fastMaximumADb", 88.0},
            {"clippedSamples", "0"}, {"invalidSamples", "0"}, {"missingSamples", "0"}};
}

QJsonObject pointResult(const QJsonObject &result)
{
    return result.value("points").toArray().at(0).toObject();
}

QJsonObject ruleResult(const QJsonObject &result, int index = 0)
{
    return pointResult(result).value("rules").toArray().at(index).toObject();
}

} // namespace

class TestAssessment : public QObject
{
    Q_OBJECT

private slots:
    void sharedLocationCorrectionIsAppliedOnce()
    {
        auto observed = point();
        const QJsonObject location{{"enabled", true}, {"measurementLocation", "FOH"},
            {"referenceLocationA", "Front row"}, {"referenceLocationC", "Front row"},
            {"method", "transfer"}, {"correctionADb", 3.5}, {"correctionCDb", -2.0},
            {"evidence", "guided comparison"}};
        observed["audienceLocation"] = location;
        observed["droppedFrames"] = "0";
        const auto definition = custom();
        auto rule = ruleResult(Assessment::evaluate(definition, {observed}));
        QCOMPARE(rule.value("observedDb").toDouble(), 83.5);
        QCOMPARE(rule.value("status").toString(), "over-limit");
        auto preview = Assessment::previewRules(definition, observed, true).first().toObject();
        QCOMPARE(preview.value("currentDb").toDouble(), 83.5);
        QCOMPARE(preview.value("correction").toString(), "A");
        rule = ruleResult(Assessment::evaluate(custom("sampledPeakCDb", 130), {observed}));
        QCOMPARE(rule.value("observedDb").toDouble(), 128.0);
        QCOMPARE(observed.value("leqADb").toDouble(), 80.0);
        auto disabled = location;
        disabled["enabled"] = false;
        observed["audienceLocation"] = disabled;
        QCOMPARE(ruleResult(Assessment::evaluate(definition, {observed})).value("observedDb").toDouble(), 80.0);
        auto audiencePoint = observed;
        audiencePoint["clippedSamples"] = "0";
        const auto audience = profile("din15905-5-2022");
        const auto audiencePreview = Assessment::previewRules(audience, audiencePoint, true);
        for (const auto &value : audiencePreview) {
            const auto audienceRule = value.toObject();
            if (audienceRule.value("correction") == "A" || audienceRule.value("correction") == "C")
                QCOMPARE(audienceRule.value("correctionDb").toDouble(), 0.0);
        }
    }

    void liveDisplayReferences()
    {
        const auto definition = custom();
        QJsonObject observation{{"observation", true}, {"leqADb", 80.0}};
        auto preview = Assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("status").toString(), "under-limit");
        QCOMPARE(preview.value("label").toString(), "LAeq 1 min");
        QVERIFY(preview.value("referenceOnly").toBool());
        observation["leqADb"] = 80.1;
        preview = Assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("status").toString(), "over-limit");
        observation["leqADb"] = "-inf";
        preview = Assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("currentDb").toString(), "-inf");
        observation["leqADb"] = QJsonValue::Null;
        preview = Assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("status").toString(), "not-assessable");
        QVERIFY(preview.value("currentDb").isNull());
        observation["leqADb"] = 80.0;
        preview = Assessment::previewRules(definition, observation, false).first().toObject();
        QVERIFY(preview.value("currentDb").isNull());
        const auto audience = profile("din15905-5-2022");
        QVERIFY(!audience.isEmpty());
        for (const auto &rule : Assessment::previewRules(audience, observation, true))
            QVERIFY(rule.toObject().value("currentDb").isNull());
        observation["observation"] = false;
        observation["clippedSamples"] = "0";
        observation["invalidSamples"] = "0";
        observation["droppedFrames"] = "0";
        preview = Assessment::previewRules(definition, observation, true).first().toObject();
        QCOMPARE(preview.value("status").toString(), "under-limit");
        observation["clippedSamples"] = "1";
        preview = Assessment::previewRules(definition, observation, true).first().toObject();
        QVERIFY(preview.value("currentDb").isNull());
    }
    void catalog();
    void customBoundaries();
    void silence();
    void actualDurationNoExtrapolation();
    void euReferencesAndScope();
    void euPressureBoundaries();
    void invalidEvidence_data();
    void invalidEvidence();
    void invalidProfiles();
    void missingAndUnknownMetrics();
    void independentPointsAndUnknownDominates();
    void immutableSnapshot();
    void audienceLimitsAndCorrections();
    void audienceMissingDataAndHistory();
};

void TestAssessment::catalog()
{
    QVERIFY(Assessment::profileCatalog().size() >= 2);
    for (const auto &entry : Assessment::profileCatalog()) {
        const auto p = entry.toObject();
        QVERIFY(p.value("id") != "audience-de");
        QVERIFY(p.value("id") != "immission-de");
        QVERIFY(p.value("id") != "occupational-eu");
        if (p.value("kind") == "audience")
            QVERIFY(Assessment::validateProfile(p).isEmpty());
    }
    for (const auto &id : {"audience-de", "immission-de", "occupational-eu", "custom"}) {
        const auto p = profile(id);
        QCOMPARE(p.value("revision").toInt(), 2);
        QVERIFY(p.value("assessmentRules").isArray());
    }
    for (const auto &id : {"audience-de", "immission-de", "custom"}) {
        const auto result = Assessment::evaluate(profile(id), {point()});
        QCOMPARE(result.value("status"), QJsonValue("not-assessable"));
        QVERIFY(!result.value("reason").toString().isEmpty());
    }
}

void TestAssessment::audienceLimitsAndCorrections()
{
    const auto procedure = profile("din15905-5-2022");
    QCOMPARE(procedure.value("revision"), QJsonValue(3));
    auto p = point();
    p["audienceLocation"] = QJsonObject{
        {"measurementLocation", "FOH"}, {"referenceLocationA", "Front row"},
        {"referenceLocationC", "At subwoofer"}, {"correctionADb", 3.0}, {"correctionCDb", -2.0},
        {"method", "transfer"}, {"evidence", "Comparison measurement 2026-11-03"}};
    p["profileLevels"] = QJsonObject{{"clock30mA", QJsonObject{
        {"currentDb", 96.0}, {"maximumDb", 96.0}, {"valid", true}, {"complete", false},
        {"currentObservedSeconds", 60.0}}}};
    p["lcpeakInterpolatedEstimateDb"] = 137.0;
    const auto result = Assessment::evaluate(procedure, {p});
    QCOMPARE(result.value("status"), QJsonValue("warning"));
    QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue(99.0));
    QCOMPARE(ruleResult(result, 1).value("observedDb"), QJsonValue(135.0));
    p["lcpeakInterpolatedEstimateDb"] = 137.001;
    QCOMPARE(Assessment::evaluate(procedure, {p}).value("status"), QJsonValue("over-limit"));
    p["lcpeakInterpolatedEstimateDb"] = "-inf";
    auto windows = p.value("profileLevels").toObject();
    auto block = windows.value("clock30mA").toObject();
    block["currentDb"] = "-inf";
    block["maximumDb"] = "-inf";
    windows["clock30mA"] = block;
    p["profileLevels"] = windows;
    QCOMPARE(Assessment::evaluate(procedure, {p}).value("status"), QJsonValue("under-limit"));
    auto tampered = procedure;
    tampered["source"] = "Invented";
    QVERIFY(!Assessment::validateProfile(tampered).isEmpty());
}

void TestAssessment::audienceMissingDataAndHistory()
{
    auto p = point();
    p["audienceLocation"] = QJsonObject{
        {"measurementLocation", "Audience"}, {"referenceLocationA", "Audience"},
        {"referenceLocationC", "Audience"}, {"correctionADb", 0}, {"correctionCDb", 0},
        {"method", "direct"}};
    p["lcpeakInterpolatedEstimateDb"] = 136;
    const auto result = Assessment::evaluate(profile("din15905-5-2022"), {p});
    QCOMPARE(result.value("status"), QJsonValue("over-limit"));
    QVERIFY(result.value("incompleteEvidence").toBool());
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("not-assessable"));
    QCOMPARE(ruleResult(result, 1).value("status"), QJsonValue("over-limit"));
    auto invalidLocation = p.value("audienceLocation").toObject();
    invalidLocation["correctionADb"] = 2;
    QVERIFY(!Assessment::validateAudienceLocation(invalidLocation).isEmpty());
    p["clippedSamples"] = "1";
    QCOMPARE(Assessment::evaluate(profile("din15905-5-2022"), {p}).value("status"),
             QJsonValue("not-assessable"));
    p["profileLevels"] = QJsonObject{{"clock30mA", QJsonObject{
        {"valid", false}, {"maximumCompleteDb", 100.0}, {"maximumDb", 100.0}}}};
    const auto history = Assessment::evaluate(profile("din15905-5-2022"), {p});
    QCOMPARE(history.value("status"), QJsonValue("over-limit"));
    QVERIFY(history.value("incompleteEvidence").toBool());
    QCOMPARE(ruleResult(history).value("observedDb"), QJsonValue(100.0));
    QVERIFY(ruleResult(history).value("currentDb").isNull());

    p["clippedSamples"] = "0";
    p["profileLevels"] = QJsonObject{
        {"clock30mA", QJsonObject{{"valid", true}, {"currentDb", 92.0}, {"maximumDb", 92.0}}},
        {"clock30mC", QJsonObject{{"valid", true}, {"currentDb", 110.0}, {"maximumDb", 118.0}}}};
    const auto vienna = Assessment::evaluate(profile("audience-at-vienna-2020"), {p});
    QCOMPARE(vienna.value("status"), QJsonValue("warning"));
    QCOMPARE(ruleResult(vienna, 1).value("observedDb"), QJsonValue(118.0));
    p["profileLevels"] = QJsonObject{
        {"clock30mA", QJsonObject{{"valid", true}, {"currentDb", 100.1}, {"maximumDb", 100.1}}}};
    const auto viennaIncomplete = Assessment::evaluate(profile("audience-at-vienna-2020"), {p});
    QCOMPARE(viennaIncomplete.value("status"), QJsonValue("over-limit"));
    QVERIFY(viennaIncomplete.value("incompleteEvidence").toBool());
}

void TestAssessment::customBoundaries()
{
    auto p = point();
    for (const double value : {79.999999, 80.0, 80.000001}) {
        p.insert("leqADb", value);
        const auto result = Assessment::evaluate(custom(), {p});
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
    for (const auto &metric : {"leqADb", "laeDb", "lex8hDb", "sampledPeakCDb"}) {
        const auto result = Assessment::evaluate(custom(metric, -300), {p});
        QCOMPARE(result.value("status"), QJsonValue("under-limit"));
        QCOMPARE(ruleResult(result).value("observedDb"), QJsonValue("-inf"));
    }
    QCOMPARE(Assessment::evaluate(profile("occupational-eu"), {p}).value("status"),
             QJsonValue("not-assessable"));
}

void TestAssessment::actualDurationNoExtrapolation()
{
    const auto result = Assessment::evaluate(custom("lex8hDb", 80), {point()});
    const auto values = pointResult(result).value("metrics").toObject();
    QVERIFY(std::abs(values.value("laeDb").toDouble() - (80 + 10 * std::log10(3600.0))) < 1e-10);
    QVERIFY(std::abs(values.value("lex8hDb").toDouble() - (80 - 10 * std::log10(8.0))) < 1e-10);
    auto p = point();
    p.insert("durationSeconds", 28800);
    QCOMPARE(pointResult(Assessment::evaluate(custom(), {p})).value("metrics").toObject()
             .value("lex8hDb"), QJsonValue(80));
    p.insert("durationSeconds", 57600);
    QVERIFY(pointResult(Assessment::evaluate(custom(), {p})).value("metrics").toObject()
            .value("lex8hDb").toDouble() > 80);
    p.insert("missingSamples", "1");
    const auto incomplete = Assessment::evaluate(custom("lex8hDb"), {p});
    QCOMPARE(incomplete.value("status"), QJsonValue("not-assessable"));
    QVERIFY(ruleResult(incomplete).value("observedDb").isNull());
}

void TestAssessment::euReferencesAndScope()
{
    const auto eu = profile("occupational-eu");
    auto p = point();
    p.insert("durationSeconds", 28800);
    const auto result = Assessment::evaluate(eu, {p});
    QCOMPARE(result.value("status"), QJsonValue("not-assessable"));
    QCOMPARE(result.value("profile"), QJsonValue(eu));
    const auto rules = pointResult(result).value("rules").toArray();
    QCOMPARE(rules.size(), 6);
    const QList<double> limits{80, 85, 87};
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(rules.at(i * 2).toObject().value("limitDb").toDouble(), limits.at(i));
        QCOMPARE(rules.at(i * 2).toObject().value("revision"), QJsonValue(1));
        QVERIFY(!rules.at(i * 2).toObject().value("source").toString().isEmpty());
        QCOMPARE(rules.at(i * 2).toObject().value("status"), QJsonValue("not-assessable"));
    }
    QCOMPARE(rules.at(0).toObject().value("referenceStatus"), QJsonValue("at-or-above-reference"));
    QCOMPARE(rules.at(2).toObject().value("referenceStatus"), QJsonValue("below-reference"));
    for (int i = 0; i < 3; ++i) {
        p.insert("leqADb", limits.at(i));
        const auto boundary = ruleResult(Assessment::evaluate(eu, {p}), i * 2);
        QCOMPARE(boundary.value("referenceStatus"),
                 QJsonValue(i == 2 ? "within-reference" : "at-or-above-reference"));
    }
}

void TestAssessment::euPressureBoundaries()
{
    const auto eu = profile("occupational-eu");
    const QList<double> pascals{112, 140, 200};
    for (int i = 0; i < 3; ++i) {
        const double threshold = 20 * std::log10(pascals.at(i) / 0.00002);
        auto p = point();
        p.insert("sampledPeakCDb", threshold);
        auto comparison = ruleResult(Assessment::evaluate(eu, {p}), i * 2 + 1);
        QCOMPARE(comparison.value("limitPa").toDouble(), pascals.at(i));
        QCOMPARE(comparison.value("limitDb").toDouble(), threshold);
        QCOMPARE(comparison.value("referenceStatus"),
                 QJsonValue(i == 2 ? "within-reference" : "at-or-above-reference"));
        p.insert("sampledPeakCDb", threshold - 0.000001);
        comparison = ruleResult(Assessment::evaluate(eu, {p}), i * 2 + 1);
        QCOMPARE(comparison.value("referenceStatus"),
                 QJsonValue(i == 2 ? "within-reference" : "below-reference"));
        p.insert("sampledPeakCDb", threshold + 0.000001);
        comparison = ruleResult(Assessment::evaluate(eu, {p}), i * 2 + 1);
        QCOMPARE(comparison.value("referenceStatus"),
                 QJsonValue(i == 2 ? "above-reference" : "at-or-above-reference"));
    }
    auto p = point();
    p.insert("sampledPeakCDb", 135);
    QCOMPARE(ruleResult(Assessment::evaluate(eu, {p}), 1).value("referenceStatus"),
             QJsonValue("at-or-above-reference"));
    p.insert("sampledPeakCDb", 137);
    QCOMPARE(ruleResult(Assessment::evaluate(eu, {p}), 3).value("referenceStatus"),
             QJsonValue("at-or-above-reference"));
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
    for (const auto *key : {"clippedSamples", "invalidSamples", "missingSamples"}) {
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
    const auto result = Assessment::evaluate(custom(), {p});
    QCOMPARE(result.value("status"), QJsonValue("not-assessable"));
    QCOMPARE(ruleResult(result).value("status"), QJsonValue("not-assessable"));
    QVERIFY(ruleResult(result).value("observedDb").isNull());
    QVERIFY(!ruleResult(result).value("reason").toString().isEmpty());
}

void TestAssessment::invalidProfiles()
{
    QVERIFY(Assessment::validateProfile(custom()).isEmpty());
    QVERIFY(Assessment::validateProfile(profile("occupational-eu")).isEmpty());
    QVERIFY(!Assessment::validateProfile(profile("custom")).isEmpty());
    for (const auto &revision : {QJsonValue(), QJsonValue(1), QJsonValue(3), QJsonValue("2"), QJsonValue(2.5)}) {
        auto saved = custom();
        saved.insert("revision", revision);
        QVERIFY(!Assessment::validateProfile(saved).isEmpty());
        QCOMPARE(Assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    }
    auto saved = custom();
    saved.insert("id", "future-standard");
    QCOMPARE(Assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    saved = custom();
    saved.insert("source", "");
    QCOMPARE(Assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    saved = profile("occupational-eu");
    auto rules = saved.value("assessmentRules").toArray();
    auto rule = rules.at(0).toObject();
    rule.insert("limitDb", 100);
    rules.replace(0, rule);
    saved.insert("assessmentRules", rules);
    QCOMPARE(Assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    saved = custom();
    rules = saved.value("assessmentRules").toArray();
    rules.append(rules.at(0));
    saved.insert("assessmentRules", rules);
    QCOMPARE(Assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
}

void TestAssessment::missingAndUnknownMetrics()
{
    for (const auto &value : {QJsonValue(), QJsonValue("80"), QJsonValue("inf"), QJsonValue("NaN"),
                              QJsonValue(false), QJsonValue(QJsonValue::Null),
                              QJsonValue(std::numeric_limits<double>::infinity()),
                              QJsonValue(std::numeric_limits<double>::quiet_NaN())}) {
        auto p = point();
        p.insert("leqADb", value);
        QCOMPARE(Assessment::evaluate(custom(), {p}).value("status"), QJsonValue("not-assessable"));
    }
    for (const auto &metric : {"not-a-metric", "slowMaximumADb"}) {
        QCOMPARE(Assessment::evaluate(custom(metric), {point()}).value("status"),
                 QJsonValue("not-assessable"));
    }
    for (const auto &limit : {QJsonValue(), QJsonValue("80"), QJsonValue(QJsonValue::Null),
                              QJsonValue(std::numeric_limits<double>::infinity())}) {
        auto saved = custom();
        auto rule = saved.value("assessmentRules").toArray().at(0).toObject();
        rule.insert("limitDb", limit);
        saved.insert("assessmentRules", QJsonArray{rule});
        QCOMPARE(Assessment::evaluate(saved, {point()}).value("status"), QJsonValue("not-assessable"));
    }
    QCOMPARE(Assessment::evaluate(custom(), {}).value("status"), QJsonValue("not-assessable"));
    QCOMPARE(Assessment::evaluate(custom(), {QJsonValue(QJsonValue::Null)}).value("status"),
             QJsonValue("not-assessable"));
}

void TestAssessment::independentPointsAndUnknownDominates()
{
    const auto saved = custom("lex8hDb", 72);
    const auto result = Assessment::evaluate(saved, {point(), point()});
    QCOMPARE(result.value("status"), QJsonValue("under-limit"));
    const auto points = result.value("points").toArray();
    QCOMPARE(points.at(0).toObject().value("metrics"), points.at(1).toObject().value("metrics"));
    auto bad = point();
    bad.remove("invalidSamples");
    QCOMPARE(Assessment::evaluate(saved, {point(), bad}).value("status"), QJsonValue("not-assessable"));
    auto loud = point();
    loud.insert("leqADb", 120);
    QCOMPARE(Assessment::evaluate(saved, {loud, bad}).value("status"), QJsonValue("not-assessable"));
    QCOMPARE(Assessment::evaluate(saved, {point(), loud}).value("status"), QJsonValue("over-limit"));
}

void TestAssessment::immutableSnapshot()
{
    const auto saved = custom();
    const QJsonArray points{point()};
    const auto originalProfile = saved;
    const auto originalPoints = points;
    const auto result = Assessment::evaluate(saved, points);
    QCOMPARE(saved, originalProfile);
    QCOMPARE(points, originalPoints);
    QCOMPARE(result.value("profile"), QJsonValue(saved));
    auto changed = custom("leqADb", 70);
    QCOMPARE(Assessment::evaluate(changed, points).value("status"), QJsonValue("over-limit"));
    QCOMPARE(Assessment::evaluate(saved, points).value("status"), QJsonValue("under-limit"));
}

QTEST_APPLESS_MAIN(TestAssessment)
#include "tst_assessment.moc"
