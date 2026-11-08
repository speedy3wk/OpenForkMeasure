#ifndef SOUNDLEVEL_ASSESSMENT_H
#define SOUNDLEVEL_ASSESSMENT_H

#include <QJsonArray>
#include <QJsonObject>
#include <cmath>

namespace soundlevel::Assessment {

// Inline so profile discovery does not require the evaluation engine to be linked.
inline QJsonArray legacyProfileCatalog()
{
    const QString euSource = QStringLiteral("https://eur-lex.europa.eu/eli/dir/2003/10/oj");
    const auto profile = [](const QString &id, const QString &name, const QString &scope,
                            const QString &source, const QJsonArray &rules = QJsonArray{}) {
        return QJsonObject{{"id", id}, {"name", name}, {"scope", scope},
                           {"source", source}, {"revision", 2},
                           {"validation", "reference-only"}, {"assessmentRules", rules}};
    };
    QJsonArray euRules;
    const auto addEuRules = [&](const QString &tier, double aDb, double peakPa,
                               const QString &comparison) {
        const auto rule = [&](const QString &suffix, const QString &metric, double limitDb) {
            return QJsonObject{{"id", "eu-2003-10-" + tier + "-" + suffix},
                               {"metric", metric}, {"limitDb", limitDb},
                               {"comparison", comparison}, {"source", euSource},
                               {"article", "3(1)"}, {"revision", 1},
                               {"tier", tier}};
        };
        euRules.append(rule("lex8h", "lex8hDb", aDb));
        auto peak = rule("cpeak", "sampledPeakCDb", 20.0 * std::log10(peakPa / 0.00002));
        peak.insert("limitPa", peakPa);
        peak.insert("referencePressurePa", 0.00002);
        euRules.append(peak);
    };
    addEuRules("lower-action", 80.0, 112.0, "less-than");
    addEuRules("upper-action", 85.0, 140.0, "less-than");
    addEuRules("exposure-limit", 87.0, 200.0, "less-or-equal");
    return {
        profile("audience-de", "Audience protection",
                "Germany: DIN 15905-5 procedure is not implemented; not assessable.",
                "https://www.dinmedia.de/en/search?query=DIN%2015905-5"),
        profile("immission-de", "Environmental / neighbourhood noise",
                "Germany: site-specific immission procedure is not implemented; not assessable.",
                "https://www.verwaltungsvorschriften-im-internet.de/bsvwvbund_26081998_IG19980826.htm"),
        profile("occupational-eu", "Occupational exposure",
                "EU 2003/10 Articles 2 and 3 reference values only. Fixed-point recordings do not establish "
                "personal daily exposure, protector attenuation or regulatory compliance.", euSource, euRules),
        profile("custom", "Custom / long-term monitoring",
                "User-configured thresholds only; no regulatory compliance claim.", "")
    };
}

QJsonArray profileCatalog();

// Empty means the supported profile schema and saved rules are valid.
QString validateProfile(const QJsonObject &profile);
QString validateAudienceLocation(const QJsonObject &location);
QString correctionCurve(const QString &metric);
QJsonObject evaluate(const QJsonObject &profile, const QJsonArray &points);
QJsonArray previewRules(const QJsonObject &profile, const QJsonObject &point, bool current);

} // namespace soundlevel::Assessment

#endif // SOUNDLEVEL_ASSESSMENT_H
