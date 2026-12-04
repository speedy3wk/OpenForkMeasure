#include <QtTest>
#include <atomic>
#include <memory>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLibraryInfo>
#include <QProcess>
#include <QSqlError>
#include <QRawFont>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QTextDocument>
#include <QXmlStreamReader>
#include <QUuid>

#include "workspace/workspace.h"
#include "workspacejson.h"
#include "assessment/assessment.h"
#include "assessment/assessmenttext.h"
#include "report/measurementreport.h"
#include "report/reportfiles.h"
#include "report/reportlayout.h"
#include "report/reporttranslator.h"
#include "report/templateengine.h"
#include "storage/timeseriesarchive.h"
#include "math/locationcorrection.h"
#include "capturedcheck.h"
#include "exportedreport.h"

static void setTemplatesEnabled(bool enabled)
{
    if (enabled) {
        Q_INIT_RESOURCE(templates);
    } else {
        Q_CLEANUP_RESOURCE(templates);
    }
}

namespace
{

QJsonObject chain()
{
    return {{"microphone", "Mic <test> & \"serial\""},
            {"interface", "Interface / 456"},
            {"calibrator", "Calibrator / 789"},
            {"sourceSnapshot", QJsonObject{{"gain", 0}, {"dataChanel", 1}}}};
}

using exportedreport::defaultLayout;

QByteArray readFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

QVariantMap observation()
{
    QTest::qWait(5);
    return {{"operatorName", "Operator {{title}} <b>literal</b>"},
            {"calibrator", chain().value("calibrator").toString()},
            {"evidenceReference", "Protocol / first"},
            {"observedUtc", QDateTime::currentDateTimeUtc().addMSecs(-2).toString(Qt::ISODateWithMs)},
            {"referenceDb", 94.0},
            {"measuredDb", 94.2},
            {"frequencyHz", 1000.0},
            {"durationSeconds", 0.001},
            {"stabilityDb", 0.05}};
}

void withDatabase(const QString& path, const std::function<void(QSqlDatabase&)>& action)
{
    const auto connection = QUuid::createUuid().toString();
    {
        auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
        database.setDatabaseName(path);
        QVERIFY2(database.open(), qPrintable(database.lastError().text()));
        action(database);
        database.close();
    }
    QSqlDatabase::removeDatabase(connection);
}

QString prepare(workspace::Workspace& workspace)
{
    if (!workspace.initialize() || !workspace.createJob("Job {{points}} <script>literal</script>", "custom"))
        return {};
    const auto job = testsupport::jobJson(workspace).last().toMap().value("id").toString();
    if (!workspace.addPoint(job, "FOH", QUuid::createUuid().toString(), chain()) ||
        !workspace.prepareMeasurement(job, "Individual measurement", "Operator"))
        return {};
    return testsupport::measurementJson(workspace).last().toMap().value("id").toString();
}

// Golden fixtures in tests/data/report: <name>.snapshot.json is the frozen snapshot, <name>.html the expected report.
struct GoldenFixture {
    const char* name;
    int pdfPages;
};

constexpr GoldenFixture GoldenFixtures[]{{"audience-recorded-en", 7},      {"audience-recorded-de", 4},
                                         {"occupational-recorded-en", 3},  {"occupational-recorded-de", 3},
                                         {"audience-clipping-en", 4},      {"audience-prepared-en", 2},
                                         {"occupational-cancelled-de", 2}, {"minimal-en", 2}};

QString goldenPath(const QString& name, const QString& suffix)
{
    return QDir(QStringLiteral(TEST_DATA_DIR)).filePath("report/" + name + suffix);
}

// The chart is rasterized with the platform's fonts; it is replaced by a placeholder after checking it decodes.
bool normalizeCharts(QString& html, int& charts, QString& error)
{
    static const QRegularExpression chart("data:image/png;base64,([A-Za-z0-9+/=]+)");
    QString normalized;
    qsizetype position = 0;
    charts = 0;
    for (auto matches = chart.globalMatch(html); matches.hasNext();) {
        const auto match = matches.next();
        const auto image = QImage::fromData(QByteArray::fromBase64(match.captured(1).toLatin1()), "PNG");
        if (image.size() != QSize(1280, 420)) {
            error = "The embedded level chart is not a 1280x420 PNG image.";
            return false;
        }
        normalized += html.mid(position, match.capturedStart() - position) + "data:image/png;base64,<chart>";
        position = match.capturedEnd();
        ++charts;
    }
    html = normalized + html.mid(position);
    return true;
}

QString firstDifference(const QString& expected, const QString& actual)
{
    const auto expectedLines = expected.split('\n');
    const auto actualLines = actual.split('\n');
    const auto shared = std::min(expectedLines.size(), actualLines.size());
    for (qsizetype i = 0; i < shared; ++i)
        if (expectedLines[i] != actualLines[i])
            return QString("line %1:\n  expected: %2\n  actual:   %3")
                .arg(i + 1)
                .arg(expectedLines[i].left(400), actualLines[i].left(400));
    return QString("line %1: expected %2 lines, got %3")
        .arg(shared + 1)
        .arg(expectedLines.size())
        .arg(actualLines.size());
}

bool loadGoldenSnapshot(const QString& name, QJsonObject& snapshot, QByteArray& digest, QString& error)
{
    const auto bytes = readFile(goldenPath(name, ".snapshot.json"));
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(bytes, &parseError);
    if (bytes.isEmpty() || parseError.error != QJsonParseError::NoError || !document.isObject()) {
        error = "Cannot read the snapshot fixture " + name + ": " + parseError.errorString();
        return false;
    }
    snapshot = document.object();
    digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    return true;
}

// The messages of a Qt Linguist catalog: "context/source" -> translation, plus those without a final translation.
struct Catalog {
    QMap<QString, QString> messages;
    QStringList unfinished;
};

bool readCatalog(const QString& path, Catalog& catalog, QString& error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = "Cannot read " + path + ": " + file.errorString();
        return false;
    }
    QXmlStreamReader xml(&file);
    QString context, source, translation, type;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == u"name")
            context = xml.readElementText();
        else if (xml.isStartElement() && xml.name() == u"source")
            source = xml.readElementText();
        else if (xml.isStartElement() && xml.name() == u"translation") {
            type = xml.attributes().value("type").toString();
            translation = xml.readElementText();
        } else if (xml.isEndElement() && xml.name() == u"message") {
            const auto key = context + "/" + source;
            catalog.messages.insert(key, translation);
            if (!type.isEmpty() || translation.isEmpty())
                catalog.unfinished.append(key);
            type.clear();
        }
    }
    if (xml.hasError())
        error = path + ": " + xml.errorString();
    return !xml.hasError();
}

QString lupdatePath()
{
    const auto installed = QDir(QLibraryInfo::path(QLibraryInfo::BinariesPath)).filePath("lupdate");
    return QFileInfo::exists(installed) ? installed : QStandardPaths::findExecutable("lupdate");
}

bool runProcess(const QString& program, const QStringList& arguments, QString& error)
{
    QProcess process;
    process.start(program, arguments);
    if (!process.waitForFinished(60000) || process.exitCode() != 0) {
        error = QString::fromLocal8Bit(process.readAllStandardError());
        return false;
    }
    return true;
}

// Reads the messages lupdate extracts from `sources` (C++ files, among them the generated ones) for German.
bool extractGermanMessages(const QStringList& sources, const QString& directory, Catalog& catalog, QString& error)
{
    const auto extracted = QDir(directory).filePath("extracted_de.ts");
    QStringList arguments{"-no-obsolete", "-locations",       "none", "-source-language",
                          "en",           "-target-language", "de",   "-silent"};
    arguments << sources << "-ts" << extracted;
    return runProcess(lupdatePath(), arguments, error) && readCatalog(extracted, catalog, error);
}

// The keys of `expected` and `committed` that the other one lacks, plus the unfinished messages of `committed`.
void compareCatalogs(const Catalog& expected, const Catalog& committed, const QString& name, QStringList& problems)
{
    const auto sourceKeys = expected.messages.keys(), catalogKeys = committed.messages.keys();
    QStringList missing, obsolete;
    std::set_difference(sourceKeys.begin(), sourceKeys.end(), catalogKeys.begin(), catalogKeys.end(),
                        std::back_inserter(missing));
    std::set_difference(catalogKeys.begin(), catalogKeys.end(), sourceKeys.begin(), sourceKeys.end(),
                        std::back_inserter(obsolete));
    if (!missing.isEmpty())
        problems << "Not in " + name + " (run update_translations): " + missing.join(" | ");
    if (!obsolete.isEmpty())
        problems << "Not in the sources (run update_translations): " + obsolete.join(" | ");
    if (!committed.unfinished.isEmpty())
        problems << "Untranslated in " + name + ": " + committed.unfinished.join(" | ");
}

QString leadingWhitespace(const QString& text)
{
    qsizetype n = 0;
    while (n < text.size() && text.at(n).isSpace())
        ++n;
    return text.left(n);
}

QString trailingWhitespace(const QString& text)
{
    qsizetype n = 0;
    while (n < text.size() && text.at(text.size() - 1 - n).isSpace())
        ++n;
    return text.right(n);
}

QStringList placeholders(const QString& text)
{
    static const QRegularExpression placeholder("%(?:[1-9]|n)");
    QStringList found;
    for (auto match = placeholder.globalMatch(text); match.hasNext();)
        found.append(match.next().captured());
    found.removeDuplicates();
    found.sort();
    return found;
}

// The finished translations of `catalog` that have other %1..%9/%n placeholders or other leading or
// trailing whitespace than their source text (the same checks as scripts/check-translation-catalog.py).
void translationProblems(const Catalog& catalog, const QString& name, QStringList& problems)
{
    for (auto it = catalog.messages.cbegin(); it != catalog.messages.cend(); ++it) {
        if (it.value().isEmpty() || catalog.unfinished.contains(it.key()))
            continue;
        const auto source = it.key().mid(it.key().indexOf('/') + 1);
        const auto label = name + ": " + it.key().left(80);
        if (placeholders(source) != placeholders(it.value()))
            problems << label + ": placeholders differ";
        if (leadingWhitespace(source) != leadingWhitespace(it.value()) ||
            trailingWhitespace(source) != trailingWhitespace(it.value()))
            problems << label + ": leading or trailing whitespace differs";
    }
}

// The characters of `text` that one of the four styles of the report font has no glyph for, as "U+2192 (style)".
QStringList charactersWithoutGlyph(const QString& text)
{
    static const struct {
        const char* name;
        QFont::Weight weight;
        bool italic;
    } styles[]{{"Regular", QFont::Normal, false},
               {"Bold", QFont::Bold, false},
               {"Italic", QFont::Normal, true},
               {"Bold Italic", QFont::Bold, true}};
    QStringList missing;
    for (const auto& style : styles) {
        QFont font(report::reportFontFamily());
        font.setWeight(style.weight);
        font.setItalic(style.italic);
        const QRawFont raw = QRawFont::fromFont(font);
        QSet<char32_t> seen;
        for (const char32_t character : text.toUcs4()) {
            // U+FFFC stands for an embedded image in the plain text of a document.
            if (QChar::isSpace(character) || character == 0xFFFC || seen.contains(character))
                continue;
            seen.insert(character);
            if (!raw.supportsCharacter(character))
                missing << QString("U+%1 '%2' (%3)")
                               .arg(uint(character), 4, 16, QChar('0'))
                               .arg(QString::fromUcs4(&character, 1))
                               .arg(QLatin1StringView(style.name));
        }
    }
    return missing;
}

// The source and translation texts of every message of a Qt Linguist catalog.
bool readCatalogTexts(const QString& path, QStringList& texts, QString& error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = "Cannot read " + path + ": " + file.errorString();
        return false;
    }
    QXmlStreamReader xml(&file);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && (xml.name() == u"source" || xml.name() == u"translation"))
            texts << xml.readElementText();
    }
    if (xml.hasError())
        error = path + ": " + xml.errorString();
    return !xml.hasError();
}

// The distinct rule labels of the built-in profiles.
QStringList builtInRuleLabels()
{
    QSet<QString> labels;
    for (const auto& entry : assessment::profileCatalog()) {
        const auto profile = entry.toObject();
        if (profile.value("id") == "custom")
            continue;
        for (const auto& rule : profile.value("assessmentRules").toArray())
            labels.insert(rule.toObject().value("label").toString());
    }
    auto sorted = labels.values();
    sorted.sort();
    return sorted;
}

// A label of symbols and units only (LAeq 30 min, LCpeak) reads the same in every language.
bool isSymbolLabel(QString label)
{
    static const QRegularExpression word("\\b[a-z]{3,}\\b");
    return !label.remove("min").contains(word);
}

// A recorded audience measurement with one point, the given rules of its assessment and the given evidence of
// the point; the report reads everything else from these.
QJsonObject recordedSnapshot(const QString& language, const QJsonObject& evidencePoint, const QJsonArray& rules,
                             const QJsonObject& evidence = {})
{
    const QJsonObject profile{
        {"name", "Audience test"},        {"kind", "audience"},      {"revision", 3}, {"source", "Fixture source"},
        {"scope", "Audience test scope"}, {"assessmentRules", rules}};
    const QJsonObject assessment{{"status", "under-limit"},
                                 {"points", QJsonArray{QJsonObject{{"id", "point"}, {"rules", rules}}}}};
    auto recording = evidence;
    recording.insert("points", QJsonArray{evidencePoint});
    return {
        {"language", language},
        {"measurementDataAvailable", true},
        {"reportId", "report-test"},
        {"measurement",
         QJsonObject{{"profile", profile},
                     {"profileAssessment", assessment},
                     {"points", QJsonArray{QJsonObject{{"id", "point"}, {"snapshot", QJsonObject{{"name", "FOH"}}}}}},
                     {"recordingEvidence", recording}}}};
}

void addGoldenRows()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<int>("pdfPages");
    for (const auto& fixture : GoldenFixtures)
        QTest::newRow(fixture.name) << QString::fromLatin1(fixture.name) << fixture.pdfPages;
}

} // namespace

class MeasurementReportTest : public QObject
{
    Q_OBJECT

private slots:
    void occupationalReportExplainsScopeAndLimits_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("profileId");
        for (const auto& language : {QString("en"), QString("de")})
            for (const auto& id : {QString("niosh-98-126"), QString("osha-1910-95"), QString("eu-2003-10-ec")})
                QTest::newRow(qPrintable(language + "-" + id)) << language << id;
    }

    void occupationalReportExplainsScopeAndLimits()
    {
        QFETCH(QString, language);
        QFETCH(QString, profileId);
        QJsonObject profile;
        for (const auto& entry : assessment::profileCatalog())
            if (entry.toObject().value("id") == profileId)
                profile = entry.toObject();
        QVERIFY(!profile.isEmpty());
        const QJsonObject point{
            {"id", "point"},
            {"inputComplete", true},
            {"durationSeconds", 28800},
            {"leqADb", 85.0},
            {"lcpeakInterpolatedEstimateDb", 120.0},
            {"clippedSamples", "0"},
            {"invalidSamples", "0"},
            {"missingSamples", "0"},
            {"noiseDosePercent", QJsonObject{{"niosh", 100.0}, {"oshaPel", 0.0}, {"oshaHca", 50.0}}}};
        const auto assessment = assessment::evaluate(profile, {point});
        const QJsonObject preparedPoint{{"id", "point"}, {"snapshot", QJsonObject{{"name", "Microphone"}}}};
        const QJsonObject measurement{{"profile", profile},
                                      {"profileAssessment", assessment},
                                      {"points", QJsonArray{preparedPoint}},
                                      {"recordingEvidence", QJsonObject{{"points", QJsonArray{point}}}}};
        const QJsonObject snapshot{
            {"language", language}, {"measurementDataAvailable", true}, {"measurement", measurement}};
        QString html, error;
        QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains(language == "de" ? "Rechtsstatus" : "Legal status"));
        QVERIFY(html.contains(language == "de" ? "keine personenbezogene Expositionsmessung"
                                               : "not a personal exposure measurement"));
        QVERIFY(
            html.contains(language == "de" ? "nicht aufgezeichnete Schichtrest" : "unrecorded remainder of the shift"));
        if (profileId == "eu-2003-10-ec")
            QVERIFY(html.contains(language == "de" ? "Dämmwirkung" : "hearing-protector attenuation"));
        else {
            QVERIFY(html.contains(language == "de" ? "automatisch bewertet" : "evaluated automatically"));
            QVERIFY(html.contains(language == "de" ? "Integrierte Dosis" : "Integrated dose"));
        }
    }

    void recordedReportOverviewAndTimeline_data()
    {
        QTest::addColumn<QString>("language");
        QTest::newRow("english") << QString("en");
        QTest::newRow("german") << QString("de");
    }

    void recordedReportOverviewAndTimeline()
    {
        QFETCH(QString, language);
        QJsonArray rows;
        for (int i = 0; i < 12; ++i)
            rows.append(QJsonObject{{"startSeconds", i * 10},
                                    {"endSeconds", (i + 1) * 10},
                                    {"inputClean", i != 5},
                                    {"leqADb", i == 5 ? QJsonValue() : QJsonValue(90 + i % 4)},
                                    {"leqCDb", 100.0},
                                    {"lcpeakInterpolatedEstimateDb", 120.0}});
        const QJsonObject data{
            {"id", "point-1"},
            {"leqADb", 91.2},
            {"leqCDb", 100.0},
            {"leqZDb", 101.0},
            {"durationSeconds", 120.0},
            {"missingSamples", "0"},
            {"clippedSamples", "0"},
            {"invalidSamples", "0"},
            {"uncertainIntervals", "0"},
            {"lcpeakInterpolatedEstimateDb", 120.0},
            {"sampleRate", 48000},
            {"pascalsPerFullScale", 1.0},
            {"lcpeakPeakUtc", "2026-11-03T10:01:30.000Z"},
            {"measurementTimeZone", "Europe/Berlin"},
            {"profileLevels",
             QJsonObject{{"clock30mA", QJsonObject{{"maximumCompleteStartUtc", "2026-11-03T09:30:00.000Z"},
                                                   {"maximumCompleteEndUtc", "2026-11-03T10:00:00.000Z"}}},
                         {"rolling10mA", QJsonObject{{"maximumStartUtc", "2026-11-03T10:00:00.000Z"},
                                                     {"maximumEndUtc", "2026-11-03T10:02:00.000Z"}}}}},
            {"inputGain", QJsonObject{{"start", QJsonObject{{"device", 2.0}}},
                                      {"end", QJsonObject{{"device", 8.0}}},
                                      {"changes", QJsonArray{QJsonObject{{"utc", "2026-11-03T10:01:00.000Z"},
                                                                         {"from", QJsonObject{{"device", 2.0}}},
                                                                         {"to", QJsonObject{{"device", 8.0}}}}}},
                                      {"omittedChanges", 3}}},
            {"halfHourLeqA", QJsonArray{QJsonObject{{"startLocal", "13:00"},
                                                    {"endLocal", "13:30"},
                                                    {"recordedSamples", "5760000"},
                                                    {"expectedSamples", "86400000"},
                                                    {"complete", false},
                                                    {"leqADb", QJsonValue()}},
                                        QJsonObject{{"startLocal", "13:30"},
                                                    {"endLocal", "14:00"},
                                                    {"recordedSamples", "86400000"},
                                                    {"expectedSamples", "86400000"},
                                                    {"complete", true},
                                                    {"leqADb", "-inf"},
                                                    {"completeC", true},
                                                    {"leqCDb", 101.5},
                                                    {"lcpeakDb", 128.4},
                                                    {"lcpeakUtc", "2026-11-03T10:01:00.000Z"},
                                                    {"clippedSamples", "48000"}}}}};
        const QJsonObject profile{{"name", "Audience test"},
                                  {"kind", "audience"},
                                  {"revision", 3},
                                  {"source", "Fixture source"},
                                  {"scope", "Audience test scope"},
                                  {"assessmentRules", QJsonArray{QJsonObject{{"metric", "clock30mC"}}}}};
        QJsonArray bands;
        for (const auto frequency : math::LocationCorrection::BandFrequencies)
            bands.append(QJsonObject{{"frequencyHz", frequency}, {"transferDb", 0.0}, {"monitorDb", -60.0}});
        const QJsonObject location{{"measurementLocation", "FOH"},
                                   {"referenceLocation", "Front row"},
                                   {"bands", bands},
                                   {"curveDb", QJsonObject{{"A", 3.5}, {"C", -2.0}}},
                                   {"method", "transfer"},
                                   {"evidence", "Comparison measurement"}};
        const QJsonObject point{
            {"id", "point-1"},
            {"snapshot",
             QJsonObject{{"name", "FOH <literal>"},
                         {"chain", QJsonObject{{"microphone", "Test mic"},
                                               {"interface", "Test interface"},
                                               {"calibrator", "Test calibrator"},
                                               {"audienceLocation", location},
                                               {"sourceSnapshot", QJsonObject{{"secretTestKey", "Not for PDF"}}}}}}}};
        auto secondPoint = point;
        secondPoint["id"] = "point-2";
        const QJsonObject assessment{
            {"status", "over-limit"},
            {"points", QJsonArray{QJsonObject{
                           {"id", "point-1"},
                           {"rules", QJsonArray{QJsonObject{{"metric", "clock30mA"},
                                                            {"observedDb", 100.2},
                                                            {"limitDb", 99},
                                                            {"unit", "dB(A)"},
                                                            {"status", "over-limit"},
                                                            {"assessedWindow", "complete"}},
                                                QJsonObject{{"metric", "clock30mC"},
                                                            {"observedDb", 118.4},
                                                            {"limitDb", 118},
                                                            {"unit", "dB(C)"},
                                                            {"status", "over-limit"},
                                                            {"assessedWindow", "observed-energy"},
                                                            {"provisional", true},
                                                            {"window", QJsonObject{{"currentObservedSeconds", 720.0}}}},
                                                QJsonObject{{"metric", "rollingLeqADb"},
                                                            {"windowMinutes", 10},
                                                            {"observedDb", 97.0},
                                                            {"limitDb", 100},
                                                            {"unit", "dB(A)"},
                                                            {"status", "under-limit"}}}}}}}};
        const QJsonObject snapshot{
            {"language", language},
            {"reportId", "report-test"},
            {"createdUtc", "2026-11-03T12:00:00.000Z"},
            {"measurementDataAvailable", true},
            {"job", QJsonObject{{"name", "Event summary"}, {"venue", "Town hall"}, {"client", "Culture office"}}},
            {"measurement", QJsonObject{{"id", "measurement-test"},
                                        {"name", "Evening show"},
                                        {"operatorName", "Operator"},
                                        {"profile", profile},
                                        {"points", QJsonArray{point, secondPoint}},
                                        {"profileAssessment", assessment},
                                        {"recordingEvidence", QJsonObject{{"startedUtc", "2026-11-03T10:00:00.000Z"},
                                                                          {"endedUtc", "2026-11-03T10:02:00.000Z"},
                                                                          {"points", QJsonArray{data}}}}}},
            {"reportTimelines",
             QJsonArray{QJsonObject{
                 {"id", "point-1"},
                 {"available", true},
                 {"bucketSeconds", 10},
                 {"rows", rows},
                 {"clipping",
                  QJsonArray{QJsonObject{{"startSeconds", 65.0}, {"endSeconds", 66.5}, {"clippedSamples", "37"}}}}}}},
            {"journal", QJsonArray{QJsonObject{{"payload", QJsonObject{{"rawPayload", "Not for PDF"}}}},
                                   QJsonObject{{"kind", "captured-pre-check-documented"},
                                               {"utc", "2026-11-03T09:55:00.000Z"},
                                               {"payload", QJsonObject{{"measurementPointId", "point-1"}}}},
                                   QJsonObject{{"kind", "acoustic-gain-adjusted"},
                                               {"utc", "2026-11-03T09:56:00.000Z"},
                                               {"payload", QJsonObject{{"measurementPointId", "point-1"},
                                                                       {"oldGainDb", 2.0},
                                                                       {"newGainDb", 8.0}}}}}}};
        QString html, error;
        QVERIFY2(report::measurementReportHtml(snapshot, "fixture-sha256", defaultLayout(), html, error),
                 qPrintable(error));
        QVERIFY(html.contains(language == "de" ? "GRENZWERT ÜBERSCHRITTEN" : "LIMIT EXCEEDED"));
        // Venue and client, the events in time order and the annex behind the profile section.
        QVERIFY(html.contains("Town hall") && html.contains("Culture office"));
        const auto eventsAt = html.indexOf(language == "de" ? "Ereignisse" : ">Events<");
        QVERIFY(eventsAt > 0);
        QVERIFY(html.indexOf(language == "de" ? "Vorprüfung dokumentiert" : "Pre-check documented", eventsAt) <
                html.indexOf(language == "de" ? "Aufzeichnung gestartet" : "Recording started", eventsAt));
        QVERIFY(html.indexOf(language == "de" ? "Eingangsübersteuerung, 37" : "Input overload, 37", eventsAt) <
                html.indexOf(language == "de" ? "Aufzeichnung beendet" : "Recording ended", eventsAt));
        QVERIFY(html.contains(language == "de" ? "von 2,0 dB auf 8,0 dB" : "from 2.0 dB to 8.0 dB"));
        const auto annexAt = html.indexOf(language == "de" ? "Pegeltabelle /" : "Level table /");
        QVERIFY(annexAt > eventsAt);
        QVERIFY(html.indexOf(language == "de" ? "Pegelverlauf /" : "Level history /") < annexAt);
        QVERIFY(html.contains(language == "de" ? "Bewerteter Messwert" : "Assessed value"));
        QVERIFY(html.contains(language == "de" ? "Max LAeq,10 min (gleitend)" : "Max LAeq,10 min (sliding)"));
        QVERIFY(html.contains(language == "de" ? "≥ 118,4" : "≥ 118.4"));
        QVERIFY(html.contains(language == "de" ? "(12,0 von 30 min gemessen)" : "(12.0 of 30 min observed)"));
        QVERIFY(html.indexOf("Event summary") < html.indexOf("FOH &lt;literal&gt;</a></h2>"));
        QVERIFY(html.indexOf(language == "de" ? "Punkte" : ">Points<") <
                html.indexOf(language == "de" ? "Messkette" : "Measurement chain"));
        QVERIFY(html.contains("data:image/png;base64,"));
        QVERIFY(html.contains(language == "de" ? "118,0" : "118.0"));
        QVERIFY(html.contains(language == "de" ? "6,7 %" : "6.7 %"));
        QVERIFY(html.contains(language == "de" ? "Teilweise" : "Partial"));
        QVERIFY(html.contains("100 %"));
        // The maximum of a sliding or clock-aligned rule and the peak name their time in the time zone of the recording.
        QVERIFY(html.contains("11:00:00 – 11:02:00"));
        QVERIFY(html.contains("10:30:00 – 11:00:00"));
        QVERIFY(html.contains("11:01:30"));
        // The 30-minute windows carry the C level, the C peak with its time and the overload time.
        QVERIFY(html.contains("<th>LCeq dB(C)</th><th>LCpeak dB(C)</th>"));
        QVERIFY(html.contains(language == "de" ? "128,4, 11:01:00" : "128.4, 11:01:00"));
        QVERIFY(html.contains(language == "de" ? "1,00 s" : "1.00 s"));
        QVERIFY(html.contains(language == "de" ? "Übersteuerungen" : "Overloads"));
        QVERIFY(html.contains("1:05"));
        QVERIFY(!html.contains("secretTestKey"));
        QVERIFY(!html.contains("rawPayload"));
        QVERIFY(html.contains("fixture-sha256"));
        QVERIFY(!html.contains(language == "de" ? "Prüfungen dokumentieren erfasste" : "Checks document measured"));
        QVERIFY(!html.contains(language == "de" ? "Konformitätszertifikat" : "compliance certificate"));
        QVERIFY(html.contains(language == "de" ? "Die Eingangslautstärke wurde während der Aufzeichnung geändert."
                                               : "The input volume changed during the recording."));
        QVERIFY(html.contains(language == "de" ? "<td>2,0 dB</td><td>8,0 dB</td>" : "<td>2.0 dB</td><td>8.0 dB</td>"));
        QVERIFY(
            html.contains(language == "de" ? "Weitere Änderungen (nicht aufgeführt)" : "Further changes (not listed)"));
        QByteArray pdf;
        QBuffer buffer(&pdf);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        int pages = 0;
        QVERIFY2(report::writeMeasurementReportPdf(buffer, snapshot, "fixture-sha256", defaultLayout(), pages, error),
                 qPrintable(error));
        QVERIFY2(pages >= 3 && pages <= 9, qPrintable(QString::number(pages)));
        QVERIFY(pdf.startsWith("%PDF-"));
        const auto output = qEnvironmentVariable("OPENFORKMEASURE_TEST_REPORTS");
        if (!output.isEmpty()) {
            QFile file(QDir(output).filePath("recorded-report-" + language + ".pdf"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(pdf), pdf.size());
        }
        auto silent = snapshot;
        auto timeline = silent.value("reportTimelines").toArray().first().toObject();
        timeline.insert("rows", QJsonArray{QJsonObject{{"startSeconds", 0},
                                                       {"endSeconds", 10},
                                                       {"inputClean", true},
                                                       {"leqADb", "-inf"},
                                                       {"leqCDb", "-inf"},
                                                       {"lcpeakInterpolatedEstimateDb", "-inf"}}});
        silent.insert("reportTimelines", QJsonArray{timeline});
        QVERIFY2(report::measurementReportHtml(silent, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(!html.contains("data:image/png;base64,"));
        QVERIFY(html.contains(language == "de" ? "Keine endlichen Pegel" : "No finite levels to plot"));
        QVERIFY(html.contains("align=\"right\">-inf</td>"));
        auto steady = snapshot;
        auto measurement = steady.value("measurement").toObject();
        auto recording = measurement.value("recordingEvidence").toObject();
        auto steadyData = data;
        steadyData.insert("inputGain", QJsonObject{{"start", QJsonObject{{"device", 2.0}}},
                                                   {"end", QJsonObject{{"device", 2.0}}},
                                                   {"changes", QJsonArray{}},
                                                   {"omittedChanges", 0}});
        recording.insert("points", QJsonArray{steadyData});
        measurement.insert("recordingEvidence", recording);
        steady.insert("measurement", measurement);
        QVERIFY2(report::measurementReportHtml(steady, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains(language == "de" ? "während der Aufzeichnung unverändert"
                                               : "unchanged during the recording"));
        QVERIFY(!html.contains(language == "de" ? "Die Eingangslautstärke wurde" : "The input volume changed"));
    }

    void goldenHtml_data() { addGoldenRows(); }

    void goldenHtml()
    {
        QFETCH(QString, name);
        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot(name, snapshot, digest, error), qPrintable(error));
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error), qPrintable(error));
        int charts = 0;
        QVERIFY2(normalizeCharts(html, charts, error), qPrintable(error));
        const auto path = goldenPath(name, ".html");
        if (qEnvironmentVariable("OFM_UPDATE_GOLDEN") == "1") {
            QFile file(path);
            QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(file.errorString()));
            QCOMPARE(file.write(html.toUtf8()), html.toUtf8().size());
            qInfo().noquote() << "Updated golden file" << path;
        }
        const auto expected = readFile(path).replace("\r\n", "\n");
        QVERIFY2(!expected.isEmpty(), qPrintable("Missing golden file " + path + "; run with OFM_UPDATE_GOLDEN=1"));
        const auto actual = html.toUtf8().replace("\r\n", "\n");
        QVERIFY2(actual == expected,
                 qPrintable(name + ".html differs at " +
                            firstDifference(QString::fromUtf8(expected), QString::fromUtf8(actual))));
    }

    void goldenPdfPageCount_data() { addGoldenRows(); }

    void goldenPdfPageCount()
    {
        QFETCH(QString, name);
        QFETCH(int, pdfPages);
        QJsonObject snapshot;
        QByteArray digest, pdf;
        QString error;
        QVERIFY2(loadGoldenSnapshot(name, snapshot, digest, error), qPrintable(error));
        QBuffer buffer(&pdf);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        int pages = 0;
        QVERIFY2(report::writeMeasurementReportPdf(buffer, snapshot, digest, defaultLayout(), pages, error),
                 qPrintable(error));
        QVERIFY(pdf.startsWith("%PDF-"));
        QVERIFY(pdf.contains("%%EOF"));
        const auto output = qEnvironmentVariable("OPENFORKMEASURE_TEST_REPORTS");
        if (!output.isEmpty()) {
            QFile file(QDir(output).filePath(name + ".pdf"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(pdf), pdf.size());
        }
        QCOMPARE(pages, pdfPages);
    }

    void reportUsesCapturedTimeZoneOrExplicitUtc()
    {
        QJsonObject withZoneSnapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot("audience-recorded-en", withZoneSnapshot, digest, error), qPrintable(error));
        QVERIFY2(report::measurementReportHtml(withZoneSnapshot, digest, defaultLayout(), html, error),
                 qPrintable(error));
        QVERIFY(html.contains("<tr><td>10:55:00</td><td>FOH &lt;literal&gt;</td><td>Pre-check documented</td></tr>"));
        QVERIFY(html.contains("2026-11-03 13:00:00 Europe/Berlin (12:00:00 UTC)"));

        QJsonObject withoutZoneSnapshot;
        QVERIFY2(loadGoldenSnapshot("audience-recorded-de", withoutZoneSnapshot, digest, error), qPrintable(error));
        auto measurement = withoutZoneSnapshot.value("measurement").toObject();
        auto evidence = measurement.value("recordingEvidence").toObject();
        evidence.insert("measurementTimeZone", QString());
        auto points = evidence.value("points").toArray();
        auto firstPoint = points.first().toObject();
        firstPoint.insert("measurementTimeZone", QString());
        points[0] = firstPoint;
        evidence.insert("points", points);
        measurement.insert("recordingEvidence", evidence);
        withoutZoneSnapshot.insert("measurement", measurement);

        QVERIFY2(report::measurementReportHtml(withoutZoneSnapshot, digest, defaultLayout(), html, error),
                 qPrintable(error));
        QVERIFY(html.contains("2026-11-04 08:00:00 UTC"));
        QVERIFY(html.contains("08:00:04 UTC"));
        QVERIFY(html.contains("07:55:00 UTC"));
        QVERIFY(html.contains("2026-11-04 08:30:15 UTC"));
        QVERIFY(!html.contains("Europe/Berlin"));
    }

    // The report does not depend on system fonts: text, headers, footers and the chart use the bundled Roboto.
    void reportUsesTheBundledFont()
    {
        const auto family = report::reportFontFamily();
        QCOMPARE(family, QStringLiteral("Roboto"));
        QVERIFY(QFontDatabase::families().contains(family));
        const auto styles = QFontDatabase::styles(family);
        for (const auto& style : {"Regular", "Bold", "Italic", "Bold Italic"})
            QVERIFY2(styles.contains(style), style);
        QCOMPARE(QFontInfo(QFont(family, 10)).family(), family);

        QString threadFamily;
        std::unique_ptr<QThread> thread(
            QThread::create([&threadFamily]() { threadFamily = report::reportFontFamily(); }));
        thread->start();
        QVERIFY(thread->wait(10000));
        QCOMPARE(threadFamily, family);

        QJsonObject snapshot;
        QByteArray digest, pdf;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot("audience-recorded-en", snapshot, digest, error), qPrintable(error));
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains("font-family: Roboto, sans-serif;"));
        QVERIFY(!html.contains("Helvetica"));
        QBuffer buffer(&pdf);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        int pages = 0;
        QVERIFY2(report::writeMeasurementReportPdf(buffer, snapshot, digest, defaultLayout(), pages, error),
                 qPrintable(error));
        QVERIFY(pdf.contains("+Roboto-Regular"));
        QVERIFY(pdf.contains("+Roboto-Bold"));
        QVERIFY(!pdf.contains("Helvetica"));
    }

    void germanReportsHaveNoMissingTranslations_data()
    {
        QTest::addColumn<QString>("name");
        for (const auto& fixture : GoldenFixtures)
            if (QString(fixture.name).endsWith("-de"))
                QTest::newRow(fixture.name) << QString::fromLatin1(fixture.name);
    }

    void germanReportsHaveNoMissingTranslations()
    {
        QFETCH(QString, name);
        QJsonObject snapshot;
        QByteArray digest, pdf;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot(name, snapshot, digest, error), qPrintable(error));
        QStringList missing;
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error, &missing),
                 qPrintable(error));
        QBuffer buffer(&pdf);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        int pages = 0;
        QVERIFY2(report::writeMeasurementReportPdf(buffer, snapshot, digest, defaultLayout(), pages, error, &missing),
                 qPrintable(error));
        // A free-text fixture value that is no assessment sentence; the report shows it unchanged.
        missing.removeAll("No usable duration text");
        QVERIFY2(missing.isEmpty(), qPrintable("Missing translations: " + missing.join(" | ")));
    }

    void everyShippedLanguageRendersWithoutMissingTranslations_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("name");
        for (const auto& language : report::availableLanguages()) {
            if (language == "en")
                continue;
            for (const auto& fixture : GoldenFixtures)
                if (QString(fixture.name).endsWith("-de"))
                    QTest::newRow(qPrintable(language + "/" + fixture.name))
                        << language << QString::fromLatin1(fixture.name);
        }
    }

    void everyShippedLanguageRendersWithoutMissingTranslations()
    {
        QFETCH(QString, language);
        QFETCH(QString, name);
        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot(name, snapshot, digest, error), qPrintable(error));
        snapshot["language"] = language;
        QStringList missing;
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error, &missing),
                 qPrintable(error));
        missing.removeAll("No usable duration text");
        QVERIFY2(missing.isEmpty(), qPrintable("Missing translations: " + missing.join(" | ")));
    }

    // The report font has a glyph for every character of the rendered text in every language.
    void everyRenderedCharacterHasAGlyphInTheReportFont_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("name");
        for (const auto& fixture : GoldenFixtures) {
            const QString name = QString::fromLatin1(fixture.name);
            if (name.endsWith("-de")) {
                for (const auto& language : report::availableLanguages())
                    QTest::newRow(qPrintable(language + "/" + name)) << language << name;
            } else {
                QTest::newRow(fixture.name) << QStringLiteral("en") << name;
            }
        }
    }

    void everyRenderedCharacterHasAGlyphInTheReportFont()
    {
        QFETCH(QString, language);
        QFETCH(QString, name);
        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot(name, snapshot, digest, error), qPrintable(error));
        snapshot["language"] = language;
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error), qPrintable(error));
        QTextDocument document;
        document.setHtml(html);
        const auto missing = charactersWithoutGlyph(document.toPlainText());
        QVERIFY2(missing.isEmpty(),
                 qPrintable(QString("Language %1, report %2: no glyph in %3 for %4")
                                .arg(language, name, report::reportFontFamily(), missing.join(", "))));
    }

    // Every source and translation text of every report and profile catalog is drawable with the report font.
    void everyCatalogCharacterHasAGlyphInTheReportFont()
    {
        const auto files = QDir(QStringLiteral(REPORT_CATALOG_DIR))
                               .entryList({"report_*.ts", "profile_*.ts"}, QDir::Files, QDir::Name);
        QVERIFY(files.size() >= 4);
        QStringList problems;
        for (const auto& file : files) {
            QStringList texts;
            QString error;
            QVERIFY2(readCatalogTexts(QDir(QStringLiteral(REPORT_CATALOG_DIR)).filePath(file), texts, error),
                     qPrintable(error));
            for (const auto& text : std::as_const(texts)) {
                const auto missing = charactersWithoutGlyph(text);
                if (!missing.isEmpty())
                    problems << QString("%1: no glyph for %2 in \"%3\"").arg(file, missing.join(", "), text.left(80));
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("\n")));
    }

    void assessmentReasonsAreTranslatedInEveryShippedLanguage()
    {
        const auto reasons = assessment::sourceTexts();
        for (const auto& language : report::availableLanguages()) {
            if (language == "en")
                continue;
            const report::Translator translator(language);
            for (const auto& reason : reasons)
                QVERIFY2(translator.translate("report", reason.toUtf8().constData()) != reason,
                         qPrintable(language + ": " + reason));
            QVERIFY2(translator.missing().isEmpty(), qPrintable(language));
        }
    }

    void assessmentReasonsAreTranslated()
    {
        const auto reasons = assessment::sourceTexts();
        QVERIFY(reasons.size() > 40);
        const report::Translator german("de");
        for (const auto& reason : reasons)
            QVERIFY2(german.translate("report", reason.toUtf8().constData()) != reason, qPrintable(reason));
        QVERIFY(german.missing().isEmpty());
        const report::Translator english("en");
        QCOMPARE(english.translate("report", "Complete"), QString("Complete"));
        QVERIFY(english.missing().isEmpty());
    }

    // A sentence with a placeholder is stored with its value and translated as the registered source text.
    void assessmentSentencesWithValuesAreRenderedTranslated()
    {
        const QJsonObject definition{{"id", "custom"},
                                     {"name", "Operator limits"},
                                     {"revision", 2},
                                     {"source", "Operator threshold"},
                                     {"assessmentRules", QJsonArray{QJsonObject{{"id", "rule"},
                                                                                {"metric", "rollingLeqADb"},
                                                                                {"windowMinutes", 15},
                                                                                {"limitDb", 90},
                                                                                {"comparison", "less-or-equal"}}}}};
        QJsonObject withoutWindow{{"id", "point-1"},      {"inputComplete", true}, {"durationSeconds", 600.0},
                                  {"leqADb", 80.0},       {"clippedSamples", "0"}, {"invalidSamples", "0"},
                                  {"missingSamples", "0"}};
        auto withoutMaximum = withoutWindow;
        withoutMaximum["id"] = "point-2";
        withoutMaximum["profileLevels"] = QJsonObject{{"rolling15mA", QJsonObject{{"valid", false}}}};
        const QJsonArray recorded{withoutWindow, withoutMaximum};
        const auto result = assessment::evaluate(definition, recorded);
        const QJsonObject measurement{
            {"profile", definition},
            {"profileAssessment", result},
            {"points", QJsonArray{QJsonObject{{"id", "point-1"}, {"snapshot", QJsonObject{{"name", "A"}}}},
                                  QJsonObject{{"id", "point-2"}, {"snapshot", QJsonObject{{"name", "B"}}}}}},
            {"recordingEvidence", QJsonObject{{"points", recorded}}}};
        const auto unavailable = assessment::Text::RollingWindowUnavailable;
        const auto noWindow = assessment::Text::NoCompleteRollingWindow;
        for (const auto& language : report::availableLanguages()) {
            QJsonObject snapshot{
                {"language", language}, {"measurementDataAvailable", true}, {"measurement", measurement}};
            QString html, error;
            QStringList missing;
            QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error, &missing),
                     qPrintable(error));
            const report::Translator translator(language);
            const auto escaped = [](const QString& text) { return text.toHtmlEscaped(); };
            QVERIFY2(html.contains(escaped(translator.translate("report", assessment::sourceText(unavailable)))),
                     qPrintable(language));
            QVERIFY2(html.contains(escaped(translator.translate("report", assessment::sourceText(noWindow)).arg("15"))),
                     qPrintable(language));
            QVERIFY2(!html.contains("%1"), qPrintable(language));
            QVERIFY2(missing.isEmpty(), qPrintable(language + ": " + missing.join(" | ")));
        }
    }

    void builtinProfileTextsAreTranslated()
    {
        const report::Translator german("de");
        int texts = 0;
        for (const auto& entry : assessment::profileCatalog()) {
            const auto profile = entry.toObject();
            if (profile.value("id") == "custom")
                continue;
            QStringList profileTexts;
            for (const auto* key : {"name", "scope", "basis", "legalStatus"})
                if (profile.contains(key))
                    profileTexts << profile.value(key).toString();
            for (const auto& instruction : profile.value("instructions").toArray())
                profileTexts << instruction.toString();
            for (const auto& text : std::as_const(profileTexts)) {
                const auto translated = german.translate("profile", text.toUtf8().constData());
                QVERIFY2(!translated.isEmpty(), qPrintable(text));
                ++texts;
            }
        }
        QVERIFY(texts > 100);
        QVERIFY2(german.missing().isEmpty(), qPrintable(german.missing().join(" | ")));
        QCOMPARE(german.translate("profile", "Austria - Vienna / Wiener Veranstaltungsgesetz"),
                 QString("Österreich – Wien / Wiener Veranstaltungsgesetz"));
        const report::Translator english("en");
        QCOMPARE(english.translate("profile", "Brazil - occupational / NR-15 Anexo 1"),
                 QString("Brazil - occupational / NR-15 Anexo 1"));
    }

    void builtInRuleLabelsAreTranslatedInEveryShippedLanguage()
    {
        const auto labels = builtInRuleLabels();
        QVERIFY(labels.size() >= 26);
        QCOMPARE(report::availableLanguages().size(), 8);
        for (const auto& language : report::availableLanguages()) {
            const report::Translator translator(language);
            for (const auto& label : labels) {
                const auto translated = translator.translate("profile", label.toUtf8().constData());
                QVERIFY2(!translated.isEmpty(), qPrintable(language + ": " + label));
                if (language != "en" && !isSymbolLabel(label))
                    QVERIFY2(translated != label, qPrintable(language + ": " + label));
            }
            QVERIFY2(translator.missing().isEmpty(), qPrintable(language + ": " + translator.missing().join(" | ")));
        }
    }

    // The results tables of a built-in profile show every rule label in the language of the report.
    void builtInRuleLabelsRenderTranslated_data()
    {
        QTest::addColumn<QString>("language");
        for (const auto& language : report::availableLanguages())
            QTest::newRow(qPrintable(language)) << language;
    }

    void builtInRuleLabelsRenderTranslated()
    {
        QFETCH(QString, language);
        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot("audience-recorded-de", snapshot, digest, error), qPrintable(error));
        QJsonArray rules;
        for (const auto& label : builtInRuleLabels())
            rules.append(QJsonObject{{"metric", "leqADb"},
                                     {"label", label},
                                     {"observedDb", 90.0},
                                     {"limitDb", 100},
                                     {"unit", "dB(A)"},
                                     {"status", "under-limit"}});
        auto measurement = snapshot.value("measurement").toObject();
        auto assessment = measurement.value("profileAssessment").toObject();
        auto points = assessment.value("points").toArray();
        auto point = points.at(0).toObject();
        point["rules"] = rules;
        points[0] = point;
        assessment["points"] = points;
        measurement["profileAssessment"] = assessment;
        snapshot["measurement"] = measurement;
        snapshot["language"] = language;
        QStringList missing;
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error, &missing),
                 qPrintable(error));
        missing.removeAll("No usable duration text");
        QVERIFY2(missing.isEmpty(), qPrintable("Missing translations: " + missing.join(" | ")));
        const report::Translator translator(language);
        for (const auto& label : builtInRuleLabels())
            QVERIFY2(html.contains("<b>" + translator.translate("profile", label.toUtf8().constData()).toHtmlEscaped()),
                     qPrintable(language + ": " + label));
    }

    // A custom profile keeps its own labels; the label of a metric is a registered text and is translated.
    void customProfileRuleLabelsKeepUserTextAndTranslateMetricLabels()
    {
        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot("audience-recorded-de", snapshot, digest, error), qPrintable(error));
        QJsonArray rules;
        for (const auto* label : {"Eigene Regel", "LC sampled peak", "Max LAeq,15 min (sliding)", "LAeq 30 min"})
            rules.append(QJsonObject{{"metric", "leqADb"},
                                     {"label", label},
                                     {"observedDb", 90.0},
                                     {"limitDb", 100},
                                     {"unit", "dB(A)"},
                                     {"status", "under-limit"}});
        auto measurement = snapshot.value("measurement").toObject();
        auto profile = measurement.value("profile").toObject();
        profile["id"] = "custom";
        measurement["profile"] = profile;
        auto assessment = measurement.value("profileAssessment").toObject();
        auto points = assessment.value("points").toArray();
        auto point = points.at(0).toObject();
        point["rules"] = rules;
        points[0] = point;
        assessment["points"] = points;
        measurement["profileAssessment"] = assessment;
        snapshot["measurement"] = measurement;
        QStringList missing;
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error, &missing),
                 qPrintable(error));
        missing.removeAll("No usable duration text");
        QVERIFY2(missing.isEmpty(), qPrintable("Missing translations: " + missing.join(" | ")));
        for (const auto* text :
             {"<b>Eigene Regel", "<b>LC-Spitzenwert (abgetastet)", "<b>Max LAeq,15 min (gleitend)", "<b>LAeq 30 min"})
            QVERIFY2(html.contains(text), text);
    }

    void customProfileTextIsShownAsStoredAndNotReportedMissing()
    {
        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot("audience-recorded-de", snapshot, digest, error), qPrintable(error));
        auto measurement = snapshot.value("measurement").toObject();
        auto profile = measurement.value("profile").toObject();
        const auto original = profile;
        profile["id"] = "custom";
        profile["name"] = "Eigenes Profil <A&B>";
        profile["scope"] = "Own scope";
        profile["basis"] = "Own basis";
        profile["legalStatus"] = "Own legal status";
        profile["instructions"] = QJsonArray{"Own instruction"};
        measurement["profile"] = profile;
        snapshot["measurement"] = measurement;
        QStringList missing;
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error, &missing),
                 qPrintable(error));
        for (const auto* text :
             {"Eigenes Profil &lt;A&amp;B&gt;", "Own scope", "Own basis", "Own legal status", "Own instruction"})
            QVERIFY2(html.contains(text), text);
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join(" | ")));

        // The text of a built-in profile that is not in the catalog is reported.
        profile = original;
        profile["scope"] = "Not in the profile catalog";
        measurement["profile"] = profile;
        snapshot["measurement"] = measurement;
        missing.clear();
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error, &missing),
                 qPrintable(error));
        QCOMPARE(missing, QStringList{"Not in the profile catalog"});
    }

    void catalogDigestCoversTheLoadedCatalogs()
    {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        for (const auto* name : {":/i18n/report_de.qm", ":/i18n/profile_de.qm"}) {
            const auto bytes = readFile(name);
            QVERIFY2(!bytes.isEmpty(), name);
            hash.addData(bytes);
        }
        QCOMPARE(report::catalogDigest("de"), hash.result().toHex());
        QVERIFY(report::catalogDigest("en").isEmpty());
        QVERIFY(report::catalogDigest("xx").isEmpty());
    }

    void missingTranslationsAreReported()
    {
        const report::Translator german("de");
        QCOMPARE(german.translate("report", "Not in the catalog"), QString("Not in the catalog"));
        QCOMPARE(german.translate("report", "Not in the catalog"), QString("Not in the catalog"));
        QCOMPARE(german.missing(), QStringList{"Not in the catalog"});
    }

    void reportLanguagesComeFromTheCatalogs()
    {
        const auto languages = report::availableLanguages();
        QVERIFY(languages.contains("en"));
        QVERIFY(languages.contains("de"));
        QVERIFY(!languages.contains("xx"));
        for (const auto& language : languages)
            if (language != "en")
                QVERIFY2(QFile::exists(":/i18n/profile_" + language + ".qm"), qPrintable(language));
        QVERIFY(report::isAvailableLanguage("de"));
        QVERIFY(!report::isAvailableLanguage("xx"));
        QVERIFY(!report::isAvailableLanguage({}));
        const auto choices = report::languageChoices();
        QCOMPARE(choices.size(), languages.size());
        QCOMPARE(choices.first().toMap().value("code").toString(), languages.first());
        QCOMPARE(choices.first().toMap().value("name").toString(), QString("Deutsch"));
        const auto english = std::find_if(choices.cbegin(), choices.cend(), [](const QVariant& choice) {
            return choice.toMap().value("code").toString() == "en";
        });
        QVERIFY(english != choices.cend());
        QCOMPARE(english->toMap().value("name").toString(), QString("English"));

        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot("minimal-en", snapshot, digest, error), qPrintable(error));
        snapshot.insert("language", "xx");
        QVERIFY(!report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error));
        QVERIFY(error.contains("Unsupported report language"));
    }

    void shippedLanguagesAreTheCompleteCatalogs()
    {
        // A language is shipped exactly when both of its catalogs have a translation for every message.
        const QDir directory(QStringLiteral(REPORT_CATALOG_DIR));
        const auto available = report::availableLanguages();
        int catalogs = 0;
        for (const auto& name : directory.entryList({"report_*.ts"})) {
            const auto language = name.mid(7, name.size() - 10);
            Catalog report, profile;
            QString error;
            QVERIFY2(readCatalog(directory.filePath(name), report, error), qPrintable(error));
            QVERIFY2(readCatalog(directory.filePath("profile_" + language + ".ts"), profile, error), qPrintable(error));
            const bool complete = !report.messages.isEmpty() && report.unfinished.isEmpty() &&
                                  !profile.messages.isEmpty() && profile.unfinished.isEmpty();
            QCOMPARE(available.contains(language), complete);
            ++catalogs;
        }
        QVERIFY(catalogs >= 1);
    }

    void shippedTranslationsAreFinishedAndKeepPlaceholdersAndWhitespace()
    {
        const QDir directory(QStringLiteral(REPORT_CATALOG_DIR));
        QStringList problems;
        for (const auto& language : report::availableLanguages()) {
            if (language == "en")
                continue;
            for (const auto& kind : {QString("report"), QString("profile")}) {
                const auto name = kind + "_" + language + ".ts";
                Catalog catalog;
                QString error;
                QVERIFY2(readCatalog(directory.filePath(name), catalog, error), qPrintable(error));
                QVERIFY2(!catalog.messages.isEmpty(), qPrintable(name));
                if (!catalog.unfinished.isEmpty())
                    problems << "Untranslated in " + name + ": " + catalog.unfinished.join(" | ");
                translationProblems(catalog, name, problems);
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("\n")));
    }

    void everyCatalogHasTheMessagesOfTheGermanCatalog()
    {
        // The skeletons of the languages that are not translated yet list every source text, too.
        const QDir directory(QStringLiteral(REPORT_CATALOG_DIR));
        for (const auto& kind : {QString("report"), QString("profile")}) {
            Catalog german;
            QString error;
            QVERIFY2(readCatalog(directory.filePath(kind + "_de.ts"), german, error), qPrintable(error));
            for (const auto& name : directory.entryList({kind + "_??.ts"})) {
                Catalog other;
                QVERIFY2(readCatalog(directory.filePath(name), other, error), qPrintable(error));
                QStringList problems;
                compareCatalogs(german, other, name, problems);
                problems.erase(
                    std::remove_if(problems.begin(), problems.end(),
                                   [](const QString& problem) { return problem.startsWith("Untranslated"); }),
                    problems.end());
                QVERIFY2(problems.isEmpty(), qPrintable(problems.join("\n")));
            }
        }
    }

    void germanCatalogCoversEveryReportText()
    {
        if (lupdatePath().isEmpty())
            QSKIP("lupdate was not found; the committed catalog cannot be compared with the report sources.");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        // The texts of the templates reach lupdate through the script that the update_translations target runs.
        const auto templateTexts = QDir(directory.path()).filePath("report_template_strings.cpp");
        QString error;
        QVERIFY2(runProcess(
                     QStringLiteral(REPORT_CMAKE_COMMAND),
                     {"-DTEMPLATE_DIR=" REPORT_TEMPLATE_DIR, "-DOUTPUT=" + templateTexts, "-P", REPORT_EXTRACT_SCRIPT},
                     error),
                 qPrintable(error));
        QVERIFY(QFileInfo::exists(templateTexts));

        QStringList sources;
        const QDir sourceDirectory(QStringLiteral(REPORT_SOURCE_DIR));
        for (const auto& file : sourceDirectory.entryList({"*.cpp", "*.h"}, QDir::Files))
            sources << sourceDirectory.filePath(file);
        sources << templateTexts << QStringLiteral(ASSESSMENT_TEXT_SOURCE);
        Catalog expected, committed;
        QVERIFY2(extractGermanMessages(sources, directory.path(), expected, error), qPrintable(error));
        QVERIFY2(readCatalog(QDir(QStringLiteral(REPORT_CATALOG_DIR)).filePath("report_de.ts"), committed, error),
                 qPrintable(error));
        QVERIFY(!expected.messages.isEmpty());
        QVERIFY(expected.messages.contains("report/Margin to limit")); // A text that only a template uses.
        QStringList problems;
        compareCatalogs(expected, committed, "report_de.ts", problems);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("\n")));
    }

    void germanProfileCatalogCoversEveryProfileText()
    {
        if (lupdatePath().isEmpty())
            QSKIP("lupdate was not found; the committed catalog cannot be compared with the profile catalog.");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        // The texts of catalog.json reach lupdate through the script that the update_translations target runs.
        const auto profileTexts = QDir(directory.path()).filePath("profile_catalog_strings.cpp");
        QString error;
        QVERIFY2(
            runProcess(QStringLiteral(REPORT_CMAKE_COMMAND),
                       {"-DCATALOG=" PROFILE_CATALOG_JSON, "-DOUTPUT=" + profileTexts, "-P", PROFILE_EXTRACT_SCRIPT},
                       error),
            qPrintable(error));
        Catalog expected, committed;
        QVERIFY2(extractGermanMessages({profileTexts}, directory.path(), expected, error), qPrintable(error));
        QVERIFY2(readCatalog(QDir(QStringLiteral(REPORT_CATALOG_DIR)).filePath("profile_de.ts"), committed, error),
                 qPrintable(error));
        QVERIFY(!expected.messages.isEmpty());
        QStringList problems;
        compareCatalogs(expected, committed, "profile_de.ts", problems);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("\n")));
        // Every text of every built-in profile is among the messages.
        const auto catalog = assessment::profileCatalog();
        for (const auto& entry : catalog) {
            const auto profile = entry.toObject();
            if (profile.value("id") == "custom")
                continue;
            QStringList texts;
            for (const auto* key : {"name", "scope", "basis", "legalStatus"})
                if (profile.contains(key))
                    texts << profile.value(key).toString();
            for (const auto& instruction : profile.value("instructions").toArray())
                texts << instruction.toString();
            for (const auto& rule : profile.value("assessmentRules").toArray())
                texts << rule.toObject().value("label").toString();
            for (const auto& text : texts)
                QVERIFY2(committed.messages.contains("profile/" + text),
                         qPrintable(profile.value("id").toString() + ": " + text));
        }
    }

    void missingTemplatesFailExplicitly()
    {
        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot("minimal-en", snapshot, digest, error), qPrintable(error));
        setTemplatesEnabled(false);
        const auto rendered = report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error);
        const auto emptyDigest = report::templateSetDigest();
        setTemplatesEnabled(true);
        QVERIFY(!rendered);
        QVERIFY(html.isEmpty());
        QVERIFY2(error.contains("Cannot load report template"), qPrintable(error));
        QVERIFY(emptyDigest.isEmpty());
    }

    void everyTemplateIsReachableAndEveryPartialExists()
    {
        const report::Translator translator("en");
        report::TemplateEngine engine(report::loadReportTemplate, translator);
        const auto names = report::templateNames();
        QVERIFY(names.contains("report"));
        QStringList reached, pending = report::sectionTemplates();
        while (!pending.isEmpty()) {
            const auto name = pending.takeFirst();
            if (reached.contains(name))
                continue;
            reached.append(name);
            QStringList partials;
            QString error;
            QVERIFY2(engine.partialReferences(name, partials, error), qPrintable(error));
            for (const auto& partial : partials) {
                QVERIFY2(names.contains(partial), qPrintable(name + " includes the missing partial " + partial));
                pending.append(partial);
            }
        }
        auto sorted = names;
        sorted.sort();
        reached.sort();
        QCOMPARE(reached, sorted);
    }

    void templateSetDigestCoversTheTemplateFiles()
    {
        QDir directory(QStringLiteral(REPORT_TEMPLATE_DIR));
        auto files = directory.entryList({"*.html"}, QDir::Files);
        files.sort(Qt::CaseSensitive);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        for (const auto& file : files)
            hash.addData(readFile(directory.filePath(file)));
        QCOMPARE(report::templateSetDigest(), hash.result().toHex());
        QCOMPARE(report::templateNames().size(), files.size());
        QCOMPARE(report::templateSetId(), QString("default"));
    }

    void exportingFrozenEvidence_data()
    {
        QTest::addColumn<QString>("language");
        QTest::newRow("english") << QString("en");
        QTest::newRow("german") << QString("de");
    }

    void exportingFrozenEvidence()
    {
        QFETCH(QString, language);
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto point =
            testsupport::measurementJson(workspace).last().toMap().value("points").toList().first().toMap();
        const auto measurementPointId = point.value("id").toString();
        QVERIFY2(testsupport::recordCapturedPreCheck(workspace, measurementPointId, directory.path(), observation()),
                 qPrintable(workspace.lastError()));
        const auto originalId = testsupport::measurementJson(workspace)
                                    .last()
                                    .toMap()
                                    .value("points")
                                    .toList()
                                    .first()
                                    .toMap()
                                    .value("checks")
                                    .toList()
                                    .first()
                                    .toMap()
                                    .value("id")
                                    .toString();
        // A separate measurement's journal and operator declarations must not leak into this export.
        const auto jobId = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        QVERIFY(workspace.prepareMeasurement(jobId, "Other measurement / private", "Other operator"));
        QVERIFY(workspace.updateJobDetails(jobId, "Town hall", "Culture office"));
        const auto report =
            workspace.exportMeasurementReport(measurementId, QUrl::fromLocalFile(directory.path()), language);
        QVERIFY2(!report.isEmpty(), qPrintable(workspace.lastError()));
        QVERIFY(report.pages > 1);
        const auto exportedPath = report.directory.toLocalFile();
        const auto snapshotBytes = readFile(exportedreport::snapshotPath(exportedPath));
        const auto snapshot = QJsonDocument::fromJson(snapshotBytes).object();
        const auto digest = QCryptographicHash::hash(snapshotBytes, QCryptographicHash::Sha256).toHex();
        QCOMPARE(report.snapshotSha256, digest);
        QCOMPARE(snapshot.value("schema").toInt(), 1);
        QCOMPARE(snapshot.value("kind").toString(), "unvalidated-measurement-report");
        QCOMPARE(snapshot.value("language").toString(), language);
        QCOMPARE(snapshot.value("release").toString(), "draft");
        QCOMPARE(snapshot.value("job").toObject().value("venue").toString(), "Town hall");
        QCOMPARE(snapshot.value("job").toObject().value("client").toString(), "Culture office");
        QCOMPARE(snapshot.value("measurementDataAvailable").toBool(), false);
        QCOMPARE(snapshot.value("originalArchivesIncluded").toBool(), false);
        QCOMPARE(snapshot.value("measurement").toObject().value("id").toString(), measurementId);
        const auto checks = snapshot.value("measurement")
                                .toObject()
                                .value("points")
                                .toArray()
                                .first()
                                .toObject()
                                .value("checks")
                                .toArray();
        QCOMPARE(checks.size(), 1);
        QCOMPARE(checks.first().toObject().value("id").toString(), originalId);
        for (const auto& event : snapshot.value("journal").toArray())
            QCOMPARE(event.toObject().value("payload").toObject().value("measurementId").toString(), measurementId);
        QVERIFY(!snapshotBytes.contains("Other measurement / private"));
        const auto manifest = QJsonDocument::fromJson(readFile(QDir(exportedPath).filePath("manifest.json"))).object();
        QCOMPARE(manifest.value("reportId"), snapshot.value("reportId"));
        QCOMPARE(manifest.value("snapshotSha256").toString().toLatin1(), digest);
        QCOMPARE(manifest.value("pdfPages").toInt(), report.pages);
        QCOMPARE(manifest.value("signed").toBool(), false);
        const auto rendering = manifest.value("rendering").toObject();
        QCOMPARE(rendering.keys(), QStringList({"catalogSha256", "language", "layout", "layoutId", "layoutSha256",
                                                "templateSet", "templateSha256"}));
        QCOMPARE(rendering.value("layoutId").toString(), QString("default"));
        QCOMPARE(rendering.value("layoutSha256").toString().toLatin1(), defaultLayout().sha256());
        QCOMPARE(rendering.value("layout").toObject(), defaultLayout().toJson());
        QCOMPARE(rendering.value("catalogSha256").toString().toLatin1(), report::catalogDigest(language));
        QCOMPARE(rendering.value("catalogSha256").toString().isEmpty(), language == "en");
        QCOMPARE(rendering.value("language").toString(), language);
        QCOMPARE(rendering.value("templateSet").toString(), report::templateSetId());
        QCOMPARE(rendering.value("templateSha256").toString().toLatin1(), report::templateSetDigest());
        QCOMPARE(manifest.value("files").toArray().size(), 2);
        for (const auto& value : manifest.value("files").toArray()) {
            const auto entry = value.toObject();
            const auto bytes = readFile(QDir(exportedPath).filePath(entry.value("path").toString()));
            QVERIFY(!bytes.isEmpty());
            QCOMPARE(entry.value("bytes").toString().toLongLong(), bytes.size());
            QCOMPARE(entry.value("sha256").toString().toLatin1(),
                     QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        }
        const auto pdf = readFile(report.pdf.toLocalFile());
        QVERIFY(pdf.startsWith("%PDF-"));
        QVERIFY(pdf.contains("%%EOF"));
        QString html, error;
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains("&lt;script&gt;literal&lt;/script&gt;"));
        QVERIFY(!html.contains("<script>literal</script>"));
        QVERIFY(html.contains("{{points}}")); // A user token is literal, never a second template expansion.
        QVERIFY(html.contains("&lt;b&gt;literal&lt;/b&gt;"));
        QVERIFY(html.contains("Mic &lt;test&gt; &amp; &quot;serial&quot;"));
        QVERIFY(html.contains(language == "de" ? "Nachprüfung" : "Post-check"));
        QVERIFY(html.contains(language == "de" ? "? fehlt" : "? missing"));
        QVERIFY(!html.contains("{{metadata}}"));
        QVERIFY(!html.contains("{{fields}}"));
        QTextDocument document;
        document.setHtml(html);
        QVERIFY(document.toPlainText().contains("Operator {{title}} <b>literal</b>"));
        QVERIFY(document.toPlainText().contains(QString::fromLatin1(digest)));
        // Later changes create another report, never rewrite the published snapshot.
        QVERIFY2(
            testsupport::recordCapturedPreCheck(workspace, measurementPointId, directory.path(), observation(), 0.003f),
            qPrintable(workspace.lastError()));
        const auto second =
            workspace.exportMeasurementReport(measurementId, QUrl::fromLocalFile(directory.path()), language);
        QVERIFY(!second.isEmpty());
        QVERIFY(second.reportId != report.reportId);
        QCOMPARE(readFile(exportedreport::snapshotPath(exportedPath)), snapshotBytes);
        QString renderedAgain;
        QVERIFY(report::measurementReportHtml(snapshot, digest, defaultLayout(), renderedAgain, error));
        QCOMPARE(renderedAgain, html);
        auto adjustedSnapshot = snapshot;
        auto adjustedMeasurement = adjustedSnapshot.value("measurement").toObject();
        auto adjustedPoints = adjustedMeasurement.value("points").toArray();
        auto adjustedPoint = adjustedPoints.first().toObject();
        auto adjustedPointSnapshot = adjustedPoint.value("snapshot").toObject();
        auto adjustedChain = adjustedPointSnapshot.value("chain").toObject();
        adjustedChain["acousticCalibration"] = QJsonObject{
            {"pascalsPerFullScale", 2.0}, {"checkId", "<original-check>"}, {"capturedDigest", QString(64, 'a')}};
        adjustedPointSnapshot["chain"] = adjustedChain;
        adjustedPoint["snapshot"] = adjustedPointSnapshot;
        adjustedPoints[0] = adjustedPoint;
        adjustedMeasurement["points"] = adjustedPoints;
        adjustedSnapshot["measurement"] = adjustedMeasurement;
        QString adjustedHtml;
        QVERIFY(report::measurementReportHtml(adjustedSnapshot, {}, defaultLayout(), adjustedHtml, error));
        QVERIFY(adjustedHtml.contains(language == "de" ? "Expliziter akustischer Verstärkungsabgleich"
                                                       : "Explicit acoustic gain adjustment"));
        QVERIFY(
            adjustedHtml.contains(language == "de" ? "Schalldruck bei Vollaussteuerung" : "Pressure at full scale"));
        QVERIFY(!adjustedHtml.contains("&lt;original-check&gt;"));
        QVERIFY(adjustedHtml.contains(QString(64, 'a')));
        // Optional local artefacts for independent PDF text/visual validation.
        const auto evidenceDirectory = qEnvironmentVariable("OPENFORKMEASURE_TEST_REPORTS");
        if (!evidenceDirectory.isEmpty()) {
            const auto prefix = QDir(evidenceDirectory).filePath("measurement-report-" + language);
            QVERIFY(QFile::copy(report.pdf.toLocalFile(), prefix + ".pdf"));
            QVERIFY(QFile::copy(exportedreport::snapshotPath(exportedPath), prefix + ".json"));
        }
    }

    void builtInLayoutIsTheDefaultReport()
    {
        report::ReportLayout layout;
        QString error;
        QVERIFY2(report::ReportLayout::builtIn(layout, error), qPrintable(error));
        QCOMPARE(layout.id(), report::ReportLayout::defaultId());
        QCOMPARE(layout.id(), QString("default"));
        QCOMPARE(layout.name(), QString("Default"));
        QStringList ids;
        for (const auto& section : layout.sections()) {
            QVERIFY(section.enabled);
            ids.append(section.id);
        }
        QCOMPARE(ids, QStringList({"metadata", "summary", "points", "events", "annex", "profile", "integrity"}));
        QCOMPARE(ids, report::ReportLayout::sectionIds());
        QCOMPARE(report::ReportLayout::requiredSectionIds(), QStringList({"metadata", "summary", "integrity"}));
        QCOMPARE(report::ReportLayout::pointParts(),
                 QStringList({"chain", "checks", "results", "inputGain", "quality", "history", "clipping", "clock"}));
        for (const auto& part : report::ReportLayout::pointParts())
            QVERIFY(layout.pointPartEnabled(part));
        const QByteArray canonical =
            R"({"id":"default","name":"Default","options":{"historySeconds":10,"points":{"chain":true,"checks":true,)"
            R"("clipping":true,"clock":true,"history":true,"inputGain":true,"quality":true,"results":true},)"
            R"("signature":true},"schema":1,)"
            R"("sections":[{"enabled":true,"id":"metadata"},{"enabled":true,"id":"summary"},)"
            R"({"enabled":true,"id":"points"},{"enabled":true,"id":"events"},{"enabled":true,"id":"annex"},)"
            R"({"enabled":true,"id":"profile"},{"enabled":true,"id":"integrity"}]})";
        QCOMPARE(layout.canonicalJson(), canonical);
        QCOMPARE(layout.sha256(), QCryptographicHash::hash(canonical, QCryptographicHash::Sha256).toHex());
        QCOMPARE(layout.sha256(), QByteArray("20edc09b4844eff00397376e9285e4cbf7e296fe4662fb46c20f34a5b82d42c5"));
    }

    // The banner states the assessment and the value that decides it: the worst violation, the tightest margin or the
    // highest observed value; the evidence bar below it is computed on its own.
    void bannerShowsTheStateAndTheDecidingValue_data()
    {
        QTest::addColumn<QString>("status");
        QTest::addColumn<QString>("style");
        QTest::addColumn<QString>("headline");
        QTest::addColumn<QString>("label");
        QTest::addColumn<QString>("value");
        QTest::newRow("over") << "over-limit" << "banner-over" << "LIMIT EXCEEDED" << "Worst violation"
                              << "5.0 dB over limit";
        QTest::newRow("warning") << "warning" << "banner-warning" << "WARNING LEVEL REACHED" << "Tightest margin"
                                 << "2.0 dB under limit";
        QTest::newRow("under") << "under-limit" << "banner-under" << "BELOW LIMITS IN RECORDED DATA"
                               << "Tightest margin"
                               << "2.0 dB under limit";
        QTest::newRow("unavailable") << "not-assessable" << "banner-unavailable" << "ASSESSMENT UNAVAILABLE"
                                     << "Highest observed value" << "<b>140.0</b>";
    }

    void bannerShowsTheStateAndTheDecidingValue()
    {
        QFETCH(QString, status);
        QFETCH(QString, style);
        QFETCH(QString, headline);
        QFETCH(QString, label);
        QFETCH(QString, value);
        const QJsonObject point{{"id", "point"}, {"durationSeconds", 60}};
        const QJsonArray rules{QJsonObject{{"metric", "leqADb"},
                                           {"label", "Near"},
                                           {"observedDb", 97.0},
                                           {"limitDb", 99},
                                           {"unit", "dB(A)"},
                                           {"status", status == "over-limit" ? "warning" : status}},
                               QJsonObject{{"metric", "lcpeakInterpolatedEstimateDb"},
                                           {"label", "Peak"},
                                           {"observedDb", 140.0},
                                           {"limitDb", 135},
                                           {"unit", "dB(C)"},
                                           {"status", status == "over-limit" ? "over-limit" : status}}};
        auto snapshot = recordedSnapshot("en", point, rules);
        auto measurement = snapshot.value("measurement").toObject();
        auto assessment = measurement.value("profileAssessment").toObject();
        assessment["status"] = status;
        measurement["profileAssessment"] = assessment;
        snapshot["measurement"] = measurement;
        QString html, error;
        QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains("class=\"" + style + "\""));
        QVERIFY(html.contains(headline));
        QVERIFY(html.contains(label));
        if (status == "over-limit" || status == "not-assessable")
            QVERIFY(html.contains("140.0"));
        else
            QVERIFY(html.contains("97.0"));
        QVERIFY2(html.contains(value), qPrintable(value));
    }

    // The evidence bar is complete only with both checks, a steady input volume and no overload.
    void evidenceBarNeedsEveryCheck()
    {
        const auto check = [](const char* phase) {
            return QJsonObject{{"observation", QJsonObject{{"phase", phase}}}};
        };
        QJsonObject point{{"id", "point"},
                          {"durationSeconds", 60},
                          {"clippedSamples", "0"},
                          {"inputGain", QJsonObject{{"start", QJsonObject{{"device", 2.0}}},
                                                    {"end", QJsonObject{{"device", 2.0}}},
                                                    {"changes", QJsonArray{}}}}};
        auto snapshot = recordedSnapshot("en", point, {});
        QString html, error;
        QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains("gate-incomplete"));
        QVERIFY(html.contains("Evidence incomplete"));
        QVERIFY(html.contains("? missing"));
        auto measurement = snapshot.value("measurement").toObject();
        auto points = measurement.value("points").toArray();
        auto first = points.first().toObject();
        first["checks"] = QJsonArray{check("pre"), check("post")};
        points[0] = first;
        measurement["points"] = points;
        snapshot["measurement"] = measurement;
        QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains("gate-complete"));
        QVERIFY(html.contains("Evidence complete"));
        point["clippedSamples"] = "3";
        auto clipped = snapshot;
        auto clippedEvidence = clipped.value("measurement").toObject().value("recordingEvidence").toObject();
        clippedEvidence["points"] = QJsonArray{point};
        measurement["recordingEvidence"] = clippedEvidence;
        clipped["measurement"] = measurement;
        QVERIFY2(report::measurementReportHtml(clipped, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains("gate-incomplete"));
        QVERIFY(html.contains("3 samples"));
    }

    // One complete clock window is enough for the evidence bar; partial edge windows are shown but do not count.
    void evidenceBarNeedsOneCompleteClockWindow()
    {
        const auto window = [](bool complete) {
            return QJsonObject{{"startUtc", "2026-11-03T10:00:00.000Z"}, {"complete", complete}};
        };
        const auto check = [](const char* phase) {
            return QJsonObject{{"observation", QJsonObject{{"phase", phase}}}};
        };
        QJsonObject point{{"id", "point"},
                          {"durationSeconds", 60},
                          {"clippedSamples", "0"},
                          {"inputGain", QJsonObject{{"start", QJsonObject{{"device", 2.0}}},
                                                    {"end", QJsonObject{{"device", 2.0}}},
                                                    {"changes", QJsonArray{}}}}};
        const auto render = [&](const QJsonArray& windows) {
            auto evidence = point;
            evidence["halfHourLeqA"] = windows;
            auto snapshot = recordedSnapshot("en", evidence, {});
            auto measurement = snapshot.value("measurement").toObject();
            auto points = measurement.value("points").toArray();
            auto first = points.first().toObject();
            first["checks"] = QJsonArray{check("pre"), check("post")};
            points[0] = first;
            measurement["points"] = points;
            snapshot["measurement"] = measurement;
            QString html, error;
            [&] {
                QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
            }();
            return html;
        };
        const auto partial = render({window(false), window(false)});
        QVERIFY(partial.contains("Evidence incomplete"));
        QVERIFY(partial.contains("0 of 2 complete"));
        const auto mixed = render({window(false), window(true), window(false)});
        QVERIFY(mixed.contains("Evidence complete"));
        QVERIFY(mixed.contains("1 of 3 complete"));
    }

    // The level table groups the intervals by clock window, shows the running window level, marks a peak above its
    // limit and says where nothing was recorded.
    void levelTableGroupsIntervalsByWindow()
    {
        const auto row = [](int second, double leq, double peak, double window) {
            return QJsonObject{{"startSeconds", second},
                               {"endSeconds", second + 10},
                               {"recordedSeconds", 10.0},
                               {"startUtc", QString("2026-11-03T10:00:%1.000Z").arg(second % 60, 2, 10, QChar('0'))},
                               {"inputClean", true},
                               {"clockKnown", true},
                               {"leqADb", leq},
                               {"leqCDb", leq + 5},
                               {"leqZDb", leq + 6},
                               {"lcpeakInterpolatedEstimateDb", peak},
                               {"windowLeqADb", window}};
        };
        const QJsonArray rules{
            QJsonObject{{"metric", "clock30mA"}, {"limitDb", 99}, {"unit", "dB(A)"}},
            QJsonObject{{"metric", "lcpeakInterpolatedEstimateDb"}, {"limitDb", 135}, {"unit", "dB(C)"}}};
        const QJsonObject point{{"id", "point"},
                                {"durationSeconds", 60},
                                {"measurementTimeZone", "UTC"},
                                {"sampleRate", 48000},
                                {"halfHourLeqA", QJsonArray{QJsonObject{{"startUtc", "2026-11-03T10:00:00.000Z"},
                                                                        {"endUtc", "2026-11-03T10:30:00.000Z"},
                                                                        {"recordedSamples", "1920000"},
                                                                        {"expectedSamples", "86400000"},
                                                                        {"complete", false},
                                                                        {"observedLeqADb", 90.0},
                                                                        {"lcpeakDb", 140.0},
                                                                        {"lcpeakUtc", "2026-11-03T10:00:10.000Z"},
                                                                        {"clippedSamples", "0"}}}}};
        auto snapshot = recordedSnapshot("en", point, rules);
        snapshot["reportTimelines"] = QJsonArray{QJsonObject{
            {"id", "point"},
            {"available", true},
            {"bucketSeconds", 10},
            {"rows", QJsonArray{row(0, 90.0, 120.0, 90.0), row(10, 90.0, 140.0, 90.0), row(40, 100.0, 110.0, 95.5)}},
            {"clipping", QJsonArray{}}}};
        QString html, error;
        QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains("Window 1 | 10:00:00 - 10:30:00 | recorded from 10:00:00"));
        QVERIFY(html.contains("Window 1 provisional | LAeq,30min 90.0 dB(A)"));
        QVERIFY(html.contains("Not recorded 10:00:20 - 10:00:40"));
        QVERIFY(html.contains("LCpeak &gt; 135.0"));
        QVERIFY(html.contains("LAeq &gt; 99.0 (info)"));
        // The running level of the window is the one the archive supplies, never derived again from the rows.
        QVERIFY(html.contains(">95.5</td><td align=\"right\">+3.5</td>"));
        QVERIFY(html.contains("Recording ended 10:00:50"));
    }

    // A level that equals the limit at one decimal is shown with enough decimals to tell them apart.
    void aLevelNextToItsLimitShowsMoreDecimals()
    {
        const QJsonObject point{{"id", "point"}, {"durationSeconds", 60}};
        const QJsonArray rules{QJsonObject{{"metric", "leqADb"},
                                           {"label", "Near"},
                                           {"observedDb", 99.04},
                                           {"limitDb", 99},
                                           {"unit", "dB(A)"},
                                           {"status", "over-limit"}},
                               QJsonObject{{"metric", "leqCDb"},
                                           {"label", "Equal"},
                                           {"observedDb", 99.0},
                                           {"limitDb", 99},
                                           {"unit", "dB(C)"},
                                           {"status", "under-limit"}},
                               QJsonObject{{"metric", "leqZDb"},
                                           {"label", "Far"},
                                           {"observedDb", 90.0},
                                           {"limitDb", 99},
                                           {"unit", "dB(Z)"},
                                           {"status", "under-limit"}}};
        QString html, error;
        QVERIFY2(report::measurementReportHtml(recordedSnapshot("en", point, rules), {}, defaultLayout(), html, error),
                 qPrintable(error));
        QVERIFY(html.contains("<b>99.04</b> dB(A)</td><td>99.00</td>"));
        QVERIFY(html.contains("0.04 dB over limit"));
        QVERIFY(html.contains("<b>99.0</b> dB(C)</td><td>99.0</td>"));
        QVERIFY(html.contains("0.0 dB under limit"));
        QVERIFY(html.contains("<b>90.0</b> dB(Z)</td><td>99.0</td>"));
        QVERIFY(html.contains("9.0 dB under limit"));
    }

    // A recording made before a time was captured says so instead of leaving the cell empty.
    void recordingsWithoutTimesSayTheTimeWasNotRecorded_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("text");
        QTest::newRow("english") << QString("en") << QString("Time not recorded");
        QTest::newRow("german") << QString("de") << QString("Zeit nicht erfasst");
    }

    void recordingsWithoutTimesSayTheTimeWasNotRecorded()
    {
        QFETCH(QString, language);
        QFETCH(QString, text);
        const QJsonObject point{{"id", "point"}, {"durationSeconds", 60}, {"measurementTimeZone", "UTC"}};
        const QJsonArray rules{QJsonObject{{"metric", "rollingLeqADb"},
                                           {"windowMinutes", 15},
                                           {"observedDb", 90.0},
                                           {"limitDb", 100},
                                           {"unit", "dB(A)"},
                                           {"status", "under-limit"}},
                               QJsonObject{{"metric", "lcpeakInterpolatedEstimateDb"},
                                           {"observedDb", 120.0},
                                           {"limitDb", 135},
                                           {"unit", "dB(C)"},
                                           {"status", "under-limit"}},
                               QJsonObject{{"metric", "fastMaximumADb"},
                                           {"observedDb", 100.0},
                                           {"limitDb", 115},
                                           {"unit", "dB(A)"},
                                           {"status", "under-limit"}},
                               QJsonObject{{"metric", "leqADb"},
                                           {"observedDb", 90.0},
                                           {"limitDb", 99},
                                           {"unit", "dB(A)"},
                                           {"status", "under-limit"}}};
        QString html, error;
        QVERIFY2(
            report::measurementReportHtml(recordedSnapshot(language, point, rules), {}, defaultLayout(), html, error),
            qPrintable(error));
        // Three of the four metrics have a time in the result table, and so has the peak line at the point.
        QCOMPARE(html.count("<span class=\"muted\">" + text + "</span>"), 4);
        auto timed = point;
        timed.insert("fastMaximumAUtc", "2026-11-03T10:00:30.000Z");
        QVERIFY2(
            report::measurementReportHtml(recordedSnapshot(language, timed, rules), {}, defaultLayout(), html, error),
            qPrintable(error));
        QCOMPARE(html.count("<span class=\"muted\">" + text + "</span>"), 3);
        QVERIFY(html.contains("10:00:30"));
    }

    // A time carries its date when the recording runs over midnight of its time zone.
    void timesCarryTheDateWhenTheRecordingCrossesMidnight()
    {
        const QJsonObject point{{"id", "point"},
                                {"durationSeconds", 3600},
                                {"measurementTimeZone", "Europe/Berlin"},
                                {"lcpeakPeakUtc", "2026-11-03T23:15:00.000Z"}};
        const QJsonArray rules{QJsonObject{{"metric", "lcpeakInterpolatedEstimateDb"},
                                           {"observedDb", 120.0},
                                           {"limitDb", 135},
                                           {"unit", "dB(C)"},
                                           {"status", "under-limit"}}};
        QString html, error;
        QJsonObject evidence{{"startedUtc", "2026-11-03T22:30:00.000Z"}, {"endedUtc", "2026-11-03T23:30:00.000Z"}};
        QVERIFY2(report::measurementReportHtml(recordedSnapshot("en", point, rules, evidence), {}, defaultLayout(),
                                               html, error),
                 qPrintable(error));
        QVERIFY(html.contains("11/4/26 00:15:00"));
        evidence = {{"startedUtc", "2026-11-03T20:30:00.000Z"}, {"endedUtc", "2026-11-03T21:30:00.000Z"}};
        QVERIFY2(report::measurementReportHtml(recordedSnapshot("en", point, rules, evidence), {}, defaultLayout(),
                                               html, error),
                 qPrintable(error));
        QVERIFY(html.contains("00:15:00"));
        QVERIFY(!html.contains("11/4/26"));
    }

    // The operator's notes, the age of the calibration and the range of the chain are part of a point.
    void notesCalibrationAgeAndRangeAreReported()
    {
        const QJsonObject limits{{"metric", "lcpeakInterpolatedEstimateDb"},
                                 {"observedDb", 120.0},
                                 {"limitDb", 135},
                                 {"unit", "dB(C)"},
                                 {"status", "under-limit"},
                                 {"label", "LCpeak"}};
        for (const auto& scale : {2.0, 400.0}) {
            auto point = QJsonObject{{"id", "point"},
                                     {"durationSeconds", 60},
                                     {"measurementTimeZone", "UTC"},
                                     {"pascalsPerFullScale", scale},
                                     {"sampleRate", 48000}};
            auto snapshot = recordedSnapshot("en", point, {limits}, {{"startedUtc", "2026-11-03T12:00:00.000Z"}});
            snapshot.insert("journal", QJsonArray{QJsonObject{{"kind", "operator-annotation-recorded"},
                                                              {"utc", "2026-11-03T12:10:00.000Z"},
                                                              {"payload", QJsonObject{{"measurementPointId", "point"},
                                                                                      {"author", "Ann"},
                                                                                      {"category", "Stage"},
                                                                                      {"text", "Guitar swap"}}}},
                                                  QJsonObject{{"kind", "operator-annotation-recorded"},
                                                              {"utc", "2026-11-03T12:20:00.000Z"},
                                                              {"payload", QJsonObject{{"measurementPointId", "other"},
                                                                                      {"author", "Bob"},
                                                                                      {"category", "Stage"},
                                                                                      {"text", "Other point"}}}}});
            auto measurement = snapshot.value("measurement").toObject();
            auto prepared = measurement.value("points").toArray().first().toObject();
            auto setup = prepared.value("snapshot").toObject();
            setup.insert("chain", QJsonObject{{"microphone", "Mic"},
                                              {"acousticCalibration", QJsonObject{{"checkId", "check"},
                                                                                  {"pascalsPerFullScale", scale},
                                                                                  {"capturedDigest", "abc"}}}});
            prepared.insert("snapshot", setup);
            prepared.insert(
                "checks",
                QJsonArray{QJsonObject{
                    {"id", "check"},
                    {"observation", QJsonObject{{"observedUtc", "2026-11-03T09:45:00.000Z"}, {"phase", "pre"}}}}});
            measurement.insert("points", QJsonArray{prepared});
            snapshot.insert("measurement", measurement);
            QString html, error;
            QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
            QVERIFY(html.contains("Operator notes"));
            QVERIFY(html.contains("<td>12:10:00</td><td>Ann</td><td>Stage</td><td>Guitar swap</td>"));
            QVERIFY(!html.contains("Other point"));
            QVERIFY(html.contains("Age at the start of the recording"));
            QVERIFY(html.contains("2:15:00 h"));
            // 2 Pa at full scale clips below the 135 dB(C) limit, 400 Pa does not.
            if (scale < 10)
                QVERIFY(
                    html.contains("The full-scale level is too low for these limits; peaks above it clip: LCpeak:"));
            else
                QVERIFY(html.contains("The full-scale level covers every limit of the profile."));
        }
    }

    // One point needs no overview: the verdict and the point share the first page, and nothing is shown twice.
    void aSinglePointHasNoOverviewAndShowsItsChartOnce()
    {
        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot("audience-clipping-en", snapshot, digest, error), qPrintable(error));
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(!html.contains("name=\"Overview\""));
        QVERIFY(!html.contains("Tightest margin"));
        QCOMPARE(html.count("<img"), 1);
        QCOMPARE(html.count("Result</a></h3>"), 1);
        QVERIFY(html.contains("<h3><a name=\"Point: "));
        QVERIFY(!html.contains("<h2><a name=\"Point: ") && !html.contains("(1 of 1)"));
        QVERIFY(!html.contains("<th width=\"22%\">Point</th>"));
        QVERIFY(html.indexOf("Result</a></h3>") < html.indexOf("<img"));
    }

    // Several points: the first page has one row per point and one chart of all points, every point its own page.
    void severalPointsHaveOneOverviewRowEachAndOnePageEach()
    {
        QJsonObject snapshot;
        QByteArray digest;
        QString html, error;
        QVERIFY2(loadGoldenSnapshot("audience-recorded-en", snapshot, digest, error), qPrintable(error));
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error), qPrintable(error));
        QCOMPARE(html.count("name=\"Overview\""), 1);
        QCOMPARE(html.count("<th>Tightest margin</th>"), 1);
        QCOMPARE(html.count("<h3>Result</h3>"), 2);
        QCOMPARE(html.count("<h2 class=\"page-start\"><a name=\"Point: "), 2);
        QCOMPARE(html.count("<h3>Level overview (LAeq)"), 1);
        QVERIFY(html.indexOf("<h3>Level overview (LAeq)") < html.indexOf("<h3>Result</h3>"));
        QVERIFY(html.indexOf("<h3>Level overview (LAeq)") < html.indexOf("Level history"));

        QByteArray pdf;
        QBuffer buffer(&pdf);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        int pages = 0;
        QStringList sections;
        QVERIFY2(report::writeMeasurementReportPdf(buffer, snapshot, digest, defaultLayout(), pages, error, nullptr,
                                                   &sections),
                 qPrintable(error));
        QCOMPARE(sections.size(), pages);
        QCOMPARE(sections.first(), QString("Overview"));
        QVERIFY(sections.contains("Point: FOH <literal>"));
        QVERIFY(sections.contains("Point: Stage left"));
        QVERIFY(sections.indexOf("Point: FOH <literal>") < sections.indexOf("Point: Stage left"));
        QVERIFY(sections.contains("Measurement profile & responsibilities"));
        QCOMPARE(sections.last(), QString("Measurement profile & responsibilities"));
    }

    // Every page of the PDF names its section, also for the level tables and in the language of the report.
    void pageHeadersNameTheSection()
    {
        QJsonObject snapshot;
        QByteArray digest;
        QString error;
        QVERIFY2(loadGoldenSnapshot("audience-clipping-en", snapshot, digest, error), qPrintable(error));
        for (const auto& language : {QString("en"), QString("de")}) {
            snapshot["language"] = language;
            QByteArray pdf;
            QBuffer buffer(&pdf);
            QVERIFY(buffer.open(QIODevice::WriteOnly));
            int pages = 0;
            QStringList sections;
            QVERIFY2(report::writeMeasurementReportPdf(buffer, snapshot, digest, defaultLayout(), pages, error, nullptr,
                                                       &sections),
                     qPrintable(error));
            QCOMPARE(sections.size(), pages);
            const auto point = sections.first();
            QVERIFY2(point.startsWith(language == "de" ? "Messpunkt: " : "Point: "), qPrintable(point));
            const auto name = point.mid(point.indexOf(": ") + 2);
            QVERIFY(sections.contains((language == "de" ? "Pegeltabelle: " : "Level table: ") + name));
        }
    }

    // The note column only takes width when an interval has a note.
    void theNoteColumnOfTheLevelTableAppearsOnlyWithNotes()
    {
        const auto timeline = [](bool problem) {
            QJsonArray rows;
            for (int i = 0; i < 6; ++i)
                rows.append(QJsonObject{{"startSeconds", i * 10},
                                        {"endSeconds", (i + 1) * 10},
                                        {"recordedSeconds", 10},
                                        {"inputClean", !(problem && i == 3)},
                                        {"leqADb", 60.0},
                                        {"leqCDb", 62.0},
                                        {"leqZDb", 64.0},
                                        {"lcpeakInterpolatedEstimateDb", 80.0}});
            return QJsonArray{QJsonObject{{"id", "point"}, {"available", true}, {"bucketSeconds", 10}, {"rows", rows}}};
        };
        const QJsonObject point{{"id", "point"}, {"durationSeconds", 60}, {"leqADb", 60.0}};
        for (const bool problem : {false, true}) {
            auto snapshot = recordedSnapshot("en", point, {});
            snapshot["reportTimelines"] = timeline(problem);
            QString html, error;
            QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
            QVERIFY(html.contains("Interval of 10 s"));
            QCOMPARE(html.contains("<th rowspan=\"2\">Note</th>"), problem);
            QCOMPARE(html.contains("Input problem"), problem);
        }
    }

    // The venue and the client are optional: they are printed when given and never replaced by a placeholder.
    void venueAndClientArePrintedOnlyWhenGiven()
    {
        const QJsonObject point{{"id", "point"}, {"durationSeconds", 60}};
        auto snapshot = recordedSnapshot("en", point, {});
        QString html, error;
        QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(!html.contains("Venue") && !html.contains("Client"));
        snapshot["job"] = QJsonObject{{"name", "Show"}, {"venue", "Town hall"}, {"client", ""}};
        QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains("Venue</span><br>Town hall"));
        QVERIFY(!html.contains("Client"));
    }

    // The level table moves to the annex behind the events; a layout without the annex keeps it at the point.
    void historyAndClockFollowTheAnnexSection()
    {
        const QJsonObject point{{"id", "point"}, {"durationSeconds", 60}};
        auto snapshot = recordedSnapshot("en", point, {});
        snapshot["reportTimelines"] =
            QJsonArray{QJsonObject{{"id", "point"},
                                   {"available", true},
                                   {"bucketSeconds", 10},
                                   {"rows", QJsonArray{QJsonObject{{"startSeconds", 0},
                                                                   {"endSeconds", 10},
                                                                   {"inputClean", true},
                                                                   {"leqADb", 90.0},
                                                                   {"leqCDb", 95.0},
                                                                   {"lcpeakInterpolatedEstimateDb", 110.0}}}},
                                   {"clipping", QJsonArray{}}}};
        QString html, error;
        QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
        const auto annexAt = html.indexOf("Level table /");
        QVERIFY(annexAt > 0);
        QCOMPARE(html.count("Level table /"), 1);
        QVERIFY(html.indexOf(">Events<") < annexAt);
        QVERIFY(html.indexOf("Measurement profile &amp; responsibilities") > annexAt);
        const auto json = QByteArray(R"({"schema":1,"id":"inline","name":"Inline","sections":[{"id":"metadata"},)"
                                     R"({"id":"summary"},{"id":"points"},{"id":"integrity"}]})");
        report::ReportLayout layout;
        QVERIFY2(report::ReportLayout::parse(json, layout, error), qPrintable(error));
        QVERIFY2(report::measurementReportHtml(snapshot, {}, layout, html, error), qPrintable(error));
        QCOMPARE(html.count("Level table /"), 1);
    }

    // Overloads sit in the event list by their position after the start; with an uncertain clock the time is the
    // offset only, and a long list is cut after ten entries per point.
    void eventsListOverloadsAndCutLongLists()
    {
        QJsonArray overloads;
        for (int i = 0; i < 12; ++i)
            overloads.append(QJsonObject{
                {"startSeconds", 10.0 * (i + 1)}, {"endSeconds", 10.0 * (i + 1) + 1}, {"clippedSamples", "5"}});
        const QJsonObject point{{"id", "point"}, {"durationSeconds", 300}, {"uncertainIntervals", "2"}};
        auto snapshot = recordedSnapshot("en", point, {},
                                         QJsonObject{{"startedUtc", "2026-11-03T10:00:00.000Z"},
                                                     {"endedUtc", "2026-11-03T10:05:00.000Z"},
                                                     {"measurementTimeZone", "UTC"}});
        snapshot["reportTimelines"] = QJsonArray{QJsonObject{{"id", "point"},
                                                             {"available", true},
                                                             {"bucketSeconds", 10},
                                                             {"rows", QJsonArray{}},
                                                             {"clipping", overloads}}};
        QString html, error;
        QVERIFY2(report::measurementReportHtml(snapshot, {}, defaultLayout(), html, error), qPrintable(error));
        QCOMPARE(html.count("Input overload, 5 clipped samples"), 10);
        QVERIFY(html.contains("2 more input overloads, listed in the level history"));
        QVERIFY(html.contains("0:10 after start"));
        QVERIFY(html.indexOf("Recording started") < html.indexOf("0:10 after start"));
        QVERIFY(html.indexOf("0:10 after start") < html.indexOf("Recording ended"));
    }

    // The signature line follows the layout; the end of the report is always marked.
    void signatureLineFollowsTheLayout()
    {
        const QJsonObject point{{"id", "point"}, {"durationSeconds", 60}};
        QString html, error;
        QVERIFY2(report::measurementReportHtml(recordedSnapshot("en", point, {}), {}, defaultLayout(), html, error),
                 qPrintable(error));
        QVERIFY(html.contains("Confirmation"));
        QVERIFY(html.contains("End of report"));
        const auto json = QByteArray(R"({"schema":1,"id":"plain","name":"Plain","sections":[{"id":"metadata"},)"
                                     R"({"id":"summary"},{"id":"integrity"}],"options":{"signature":false}})");
        report::ReportLayout layout;
        QVERIFY2(report::ReportLayout::parse(json, layout, error), qPrintable(error));
        QVERIFY(!layout.signature());
        QVERIFY2(report::measurementReportHtml(recordedSnapshot("en", point, {}), {}, layout, html, error),
                 qPrintable(error));
        QVERIFY(!html.contains("Confirmation"));
        QVERIFY(html.contains("End of report"));
        QVERIFY(!report::ReportLayout::parse(
            QByteArray(R"({"schema":1,"id":"bad","name":"Bad","sections":[{"id":"metadata"},)"
                       R"({"id":"summary"},{"id":"integrity"}],"options":{"signature":"yes"}})"),
            layout, error));
    }

    // The preferred length of a history bin is part of the layout and is validated.
    void layoutHistoryBinLengthIsValidated_data()
    {
        QTest::addColumn<QString>("value");
        QTest::addColumn<bool>("valid");
        QTest::addColumn<int>("seconds");
        QTest::newRow("default") << QString() << true << 10;
        QTest::newRow("automatic") << QString("0") << true << 0;
        QTest::newRow("five minutes") << QString("300") << true << 300;
        QTest::newRow("too short") << QString("5") << false << 0;
        QTest::newRow("too long") << QString("7200") << false << 0;
        QTest::newRow("fraction") << QString("30.5") << false << 0;
        QTest::newRow("text") << QString("\"60\"") << false << 0;
    }

    void layoutHistoryBinLengthIsValidated()
    {
        QFETCH(QString, value);
        QFETCH(bool, valid);
        QFETCH(int, seconds);
        const QString options = value.isEmpty() ? QString() : QString(R"(,"options":{"historySeconds":%1})").arg(value);
        const auto json = QString(R"({"schema":1,"id":"bins","name":"Bins","sections":[{"id":"metadata"},)"
                                  R"({"id":"summary"},{"id":"integrity"}]%1})")
                              .arg(options)
                              .toUtf8();
        report::ReportLayout layout;
        QString error;
        QCOMPARE(report::ReportLayout::parse(json, layout, error), valid);
        if (valid) {
            QCOMPARE(layout.historySeconds(), seconds);
            QCOMPARE(layout.toJson().value("options").toObject().value("historySeconds").toInt(), seconds);
        } else {
            QVERIFY(error.contains("historySeconds"));
        }
    }

    void layoutCanonicalFormDoesNotDependOnTheInputFormatting()
    {
        const QByteArray loose =
            R"({ "sections": [ {"id":"integrity"}, {"id":"summary","enabled":true}, {"id":"metadata"} ],
            "name": "  Short  ", "options": {"points": {"history": false}}, "id": "short-1", "schema": 1 })";
        report::ReportLayout layout, again;
        QString error;
        QVERIFY2(report::ReportLayout::parse(loose, layout, error), qPrintable(error));
        QCOMPARE(layout.name(), QString("Short"));
        QVERIFY(!layout.pointPartEnabled("history"));
        QVERIFY(layout.pointPartEnabled("results"));
        QCOMPARE(layout.sections().first().id, QString("integrity"));
        QCOMPARE(
            layout.canonicalJson(),
            QByteArray(
                R"({"id":"short-1","name":"Short","options":{"historySeconds":10,"points":{"chain":true,"checks":true,)"
                R"("clipping":true,"clock":true,"history":false,"inputGain":true,"quality":true,)"
                R"("results":true},"signature":true},"schema":1,"sections":[{"enabled":true,"id":"integrity"},)"
                R"({"enabled":true,"id":"summary"},{"enabled":true,"id":"metadata"}]})"));
        QVERIFY2(report::ReportLayout::parse(layout.canonicalJson(), again, error), qPrintable(error));
        QCOMPARE(again.canonicalJson(), layout.canonicalJson());
        QCOMPARE(again.sha256(), layout.sha256());
        QCOMPARE(again.toJson(), layout.toJson());
    }

    void invalidLayoutsAreRejectedWithTheirReason_data()
    {
        QTest::addColumn<QString>("json");
        QTest::addColumn<QString>("message");
        const auto head = QString(R"("schema":1,"id":"x","name":"X")");
        const auto required = QString(R"({"id":"metadata"},{"id":"summary"},{"id":"integrity"})");
        const auto with = [&](const QString& sections, const QString& more = {}) {
            return "{" + head + R"(,"sections":[)" + sections + "]" + (more.isEmpty() ? QString() : "," + more) + "}";
        };
        QTest::newRow("not json") << QString("{") << "not valid JSON";
        QTest::newRow("not an object") << QString("[]") << "must be a JSON object";
        QTest::newRow("unknown key") << with(required, R"("extra":1)") << R"(Unknown key "extra" in the report layout)";
        QTest::newRow("no schema") << QString(R"({"id":"x","name":"X","sections":[)" + required + "]}")
                                   << "schema must be 1";
        QTest::newRow("other schema") << QString(R"({"schema":2,"id":"x","name":"X","sections":[)" + required + "]}")
                                      << "schema must be 1";
        QTest::newRow("no id") << QString(R"({"schema":1,"name":"X","sections":[)" + required + "]}")
                               << "layout id must be 1-64 characters";
        QTest::newRow("id with space") << QString(R"({"schema":1,"id":"a b","name":"X","sections":[)" + required + "]}")
                                       << "layout id must be 1-64 characters";
        QTest::newRow("id not text") << QString(R"({"schema":1,"id":7,"name":"X","sections":[)" + required + "]}")
                                     << "layout id must be 1-64 characters";
        QTest::newRow("empty name") << QString(R"({"schema":1,"id":"x","name":"  ","sections":[)" + required + "]}")
                                    << "name must be 1-200 characters";
        QTest::newRow("name too long") << QString(R"({"schema":1,"id":"x","name":")" + QString(201, 'n') +
                                                  R"(","sections":[)" + required + "]}")
                                       << "name must be 1-200 characters";
        QTest::newRow("name not text") << QString(R"({"schema":1,"id":"x","name":3,"sections":[)" + required + "]}")
                                       << "name must be 1-200 characters";
        QTest::newRow("no sections") << QString("{" + head + "}") << "sections must be a non-empty list";
        QTest::newRow("empty sections") << with({}) << "sections must be a non-empty list";
        QTest::newRow("sections not a list")
            << QString("{" + head + R"(,"sections":{}})") << "sections must be a non-empty list";
        QTest::newRow("section not an object") << with(R"("metadata")") << "Section #1 must be an object";
        QTest::newRow("section without id") << with(R"({"enabled":true})") << "Section #1 has no id";
        QTest::newRow("section id not text") << with(required + R"(,{"id":4})") << "The id of section #4 must be text";
        QTest::newRow("unknown section") << with(required + R"(,{"id":"footer"})") << R"(Unknown section "footer")";
        QTest::newRow("duplicate section")
            << with(required + R"(,{"id":"summary"})") << R"(Duplicate section "summary")";
        QTest::newRow("enabled not boolean") << with(required + R"(,{"id":"points","enabled":"yes"})")
                                             << R"(Section "points": enabled must be true or false)";
        QTest::newRow("unknown section key")
            << with(required + R"(,{"id":"points","title":"T"})") << R"(Unknown key "title" in section "points")";
        QTest::newRow("metadata missing")
            << with(R"({"id":"summary"},{"id":"integrity"})") << R"(Required section "metadata" is missing)";
        QTest::newRow("summary missing") << with(R"({"id":"metadata"},{"id":"integrity"})")
                                         << R"(Required section "summary" is missing)";
        QTest::newRow("integrity missing")
            << with(R"({"id":"metadata"},{"id":"summary"})") << R"(Required section "integrity" is missing)";
        QTest::newRow("integrity disabled")
            << with(R"({"id":"metadata"},{"id":"summary"},{"id":"integrity","enabled":false})")
            << R"(Required section "integrity" cannot be disabled)";
        QTest::newRow("options not an object") << with(required, R"("options":[])") << "options must be an object";
        QTest::newRow("unknown option group")
            << with(required, R"("options":{"page":{}})") << R"(Unknown key "page" in the report layout options)";
        QTest::newRow("point options not an object")
            << with(required, R"("options":{"points":true})") << "point options must be an object";
        QTest::newRow("unknown point part")
            << with(required, R"("options":{"points":{"footer":true}})") << R"(Unknown point part "footer")";
        QTest::newRow("point part not boolean") << with(required, R"("options":{"points":{"history":1}})")
                                                << R"(Point part "history" must be true or false)";
        QTest::newRow("results disabled") << with(required, R"("options":{"points":{"results":false}})")
                                          << R"(Point part "results" is required and cannot be disabled)";
    }

    void invalidLayoutsAreRejectedWithTheirReason()
    {
        QFETCH(QString, json);
        QFETCH(QString, message);
        report::ReportLayout layout;
        QString error;
        QVERIFY(!report::ReportLayout::parse(json.toUtf8(), layout, error));
        QVERIFY2(error.contains(message), qPrintable(error));
        QVERIFY(!layout.isValid());
        QString html;
        QVERIFY(!report::measurementReportHtml(QJsonObject{{"language", "en"}}, {}, layout, html, error));
        QVERIFY(error.contains("layout is not valid"));
    }

    void customLayoutOrdersSectionsAndSelectsPoints()
    {
        QJsonObject snapshot;
        QByteArray digest;
        QString error;
        QVERIFY2(loadGoldenSnapshot("audience-recorded-en", snapshot, digest, error), qPrintable(error));
        QString defaultHtml;
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), defaultHtml, error),
                 qPrintable(error));
        const QStringList markers{"Event / job",
                                  ">Points<",
                                  "Measurement chain",
                                  "Calibrator checks",
                                  "Levels of the whole recording",
                                  "Recording quality",
                                  "Level history",
                                  "Clock-aligned 30-minute windows",
                                  "Input volume (system)",
                                  "Measurement profile &amp; responsibilities",
                                  "Export &amp; traceability"};
        for (const auto& marker : markers)
            QVERIFY2(defaultHtml.contains(marker), qPrintable(marker));
        QVERIFY(defaultHtml.indexOf(">Points<") < defaultHtml.indexOf("Measurement chain"));

        const QByteArray custom = R"({"schema":1,"id":"custom","name":"Custom","sections":[
            {"id":"metadata"},{"id":"points"},{"id":"summary"},{"id":"profile","enabled":false},{"id":"integrity"}],
            "options":{"points":{"checks":false,"history":false,"clock":false,"inputGain":false}}})";
        report::ReportLayout layout;
        QVERIFY2(report::ReportLayout::parse(custom, layout, error), qPrintable(error));
        QString html;
        QVERIFY2(report::measurementReportHtml(snapshot, digest, layout, html, error), qPrintable(error));
        for (const auto& marker : {"Event / job", ">Points<", "Measurement chain", "Levels of the whole recording",
                                   "Recording quality", "Export &amp; traceability"})
            QVERIFY2(html.contains(marker), marker);
        for (const auto& marker : {"Calibrator checks", "Level history", "Clock-aligned half-hour",
                                   "Input volume (system)", "Measurement profile &amp; responsibilities"})
            QVERIFY2(!html.contains(marker), marker);
        const auto positions = QList<qsizetype>{html.indexOf("Event / job"), html.indexOf("Measurement chain"),
                                                html.indexOf(">Points<"), html.indexOf("Export &amp; traceability")};
        QVERIFY(std::is_sorted(positions.cbegin(), positions.cend()));
        QVERIFY(positions.first() >= 0);

        QByteArray pdf, defaultPdf;
        QBuffer buffer(&pdf), defaultBuffer(&defaultPdf);
        QVERIFY(buffer.open(QIODevice::WriteOnly) && defaultBuffer.open(QIODevice::WriteOnly));
        int pages = 0, defaultPages = 0;
        QVERIFY2(report::writeMeasurementReportPdf(buffer, snapshot, digest, layout, pages, error), qPrintable(error));
        QVERIFY2(
            report::writeMeasurementReportPdf(defaultBuffer, snapshot, digest, defaultLayout(), defaultPages, error),
            qPrintable(error));
        QVERIFY(pdf.startsWith("%PDF-"));
        QVERIFY(pages > 0);
        QVERIFY(pages < defaultPages);
    }

    void clippingIsAPartOfTheHistory()
    {
        QJsonObject snapshot;
        QByteArray digest;
        QString error, html, hidden;
        QVERIFY2(loadGoldenSnapshot("audience-clipping-en", snapshot, digest, error), qPrintable(error));
        QVERIFY2(report::measurementReportHtml(snapshot, digest, defaultLayout(), html, error), qPrintable(error));
        QVERIFY(html.contains("<h3>Overloads</h3>"));
        report::ReportLayout layout;
        QVERIFY2(report::ReportLayout::parse(
                     R"({"schema":1,"id":"quiet","name":"Quiet","sections":[{"id":"metadata"},{"id":"summary"},
                         {"id":"points"},{"id":"integrity"}],"options":{"points":{"clipping":false}}})",
                     layout, error),
                 qPrintable(error));
        QVERIFY2(report::measurementReportHtml(snapshot, digest, layout, hidden, error), qPrintable(error));
        QVERIFY(hidden.contains("Level history"));
        QVERIFY(!hidden.contains("<h3>Overloads</h3>"));
    }

    void exportRecordsTheChosenLayout()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto target = QUrl::fromLocalFile(directory.path());
        const auto layoutId = workspace.saveReportLayout(
            {{"name", "Short"},
             {"schema", 1},
             {"sections", QJsonArray{QJsonObject{{"id", "integrity"}}, QJsonObject{{"id", "summary"}},
                                     QJsonObject{{"id", "metadata"}}, QJsonObject{{"id", "points"}}}},
             {"options", QJsonObject{{"points", QJsonObject{{"chain", false}}}}}});
        QVERIFY2(!layoutId.isEmpty(), qPrintable(workspace.lastError()));
        QVERIFY(workspace.exportMeasurementReport(measurementId, target, "en", "missing-layout").isEmpty());
        QVERIFY(!workspace.lastError().isEmpty());

        const auto exported = workspace.exportMeasurementReport(measurementId, target, "en", layoutId);
        QVERIFY2(!exported.isEmpty(), qPrintable(workspace.lastError()));
        const auto folder = exported.directory.toLocalFile();
        const auto manifest = QJsonDocument::fromJson(readFile(QDir(folder).filePath("manifest.json"))).object();
        const auto rendering = manifest.value("rendering").toObject();
        const auto stored = workspace.reportLayout(layoutId);
        QCOMPARE(rendering.value("layoutId").toString(), layoutId);
        QCOMPARE(rendering.value("layoutSha256").toString(), stored.value("sha256").toString());
        QCOMPARE(rendering.value("layout").toObject(), stored.value("layout").toObject());

        // The snapshot, the manifest's layout and the templates reproduce the exported report.
        report::ReportLayout layout;
        QString error, html;
        QVERIFY2(report::ReportLayout::fromJson(rendering.value("layout").toObject(), layout, error),
                 qPrintable(error));
        QCOMPARE(QString::fromLatin1(layout.sha256()), rendering.value("layoutSha256").toString());
        const auto snapshotBytes = readFile(exportedreport::snapshotPath(folder));
        QVERIFY2(report::measurementReportHtml(QJsonDocument::fromJson(snapshotBytes).object(), exported.snapshotSha256,
                                               layout, html, error),
                 qPrintable(error));
        QVERIFY(html.indexOf("Export &amp; traceability") < html.indexOf("Event / job"));
        QVERIFY(!html.contains("Measurement chain"));
        QVERIFY(!html.contains("Measurement profile &amp; responsibilities"));

        const auto explicitDefault = workspace.exportMeasurementReport(measurementId, target, "en", "default");
        QVERIFY2(!explicitDefault.isEmpty(), qPrintable(workspace.lastError()));
        const auto defaultManifest =
            QJsonDocument::fromJson(readFile(QDir(explicitDefault.directory.toLocalFile()).filePath("manifest.json")))
                .object();
        QCOMPARE(defaultManifest.value("rendering").toObject().value("layoutId").toString(), QString("default"));
    }

    void fileNamesAreSanitizedForEveryPlatform_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        QTest::newRow("umlauts are kept")
            << QString::fromUtf8("Müller Größe Ärger") << QString::fromUtf8("Müller-Größe-Ärger");
        QTest::newRow("decomposed umlaut is normalized")
            << QString::fromUtf8("Mu\u0308ller") << QString::fromUtf8("Müller");
        QTest::newRow("separators") << QString("a/b\\c:d*e?f\"g<h>i|j") << QString("a-b-c-d-e-f-g-h-i-j");
        QTest::newRow("whitespace runs") << QString("  a \t\n b  ") << QString("a-b");
        QTest::newRow("only dots") << QString("...") << QString("report");
        QTest::newRow("parent directory") << QString("../../etc") << QString("etc");
        QTest::newRow("leading and trailing dots") << QString(". .name. .") << QString("name");
        QTest::newRow("inner dot") << QString("v1.2") << QString("v1.2");
        QTest::newRow("reserved") << QString("CON") << QString("CON_");
        QTest::newRow("reserved lower case") << QString("nul") << QString("nul_");
        QTest::newRow("reserved with extension") << QString("Com1.txt") << QString("Com1_.txt");
        QTest::newRow("not reserved") << QString("COM10") << QString("COM10");
        QTest::newRow("empty") << QString() << QString("report");
        QTest::newRow("only punctuation") << QString("///") << QString("report");
        QTest::newRow("control characters") << QString("a\x01\x02"
                                                       "b")
                                            << QString("a-b");
        QTest::newRow("long ascii") << QString(300, 'a') << QString(80, 'a');
        QTest::newRow("long umlauts") << QString(100, QChar(0x00E4)) << QString(40, QChar(0x00E4));
    }

    void fileNamesAreSanitizedForEveryPlatform()
    {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const auto sanitized = report::sanitizeFileName(input, "report");
        QCOMPARE(sanitized, expected);
        QCOMPARE(report::sanitizeFileName(sanitized, "report"), sanitized);
        QVERIFY(sanitized.toUtf8().size() <= 80);
        QVERIFY(report::isSafeFileName(sanitized));
    }

    void unsafeFileNamesAreRejected()
    {
        for (const auto* name : {"", "..", "../escape.json", "a/b.json", "a\\b", ".hidden", "trailing.", "NUL", "a b"})
            QVERIFY2(!report::isSafeFileName(name), name);
        QVERIFY(report::isSafeFileName("manifest.json"));
        QVERIFY(report::isSafeFileName(QString::fromUtf8("Büro_Messung_20261124-1155Z.pdf")));
    }

    void reportBaseNameUsesUtcTimestamp()
    {
        const auto base = [](const QString& created) { return report::reportBaseName("Hall / A", "FOH", created); };
        QCOMPARE(base("2026-11-24T11:55:30.123Z"), QString("Hall-A_FOH_20261124-1155Z"));
        QCOMPARE(base("2026-11-24T13:55:30.123+02:00"), QString("Hall-A_FOH_20261124-1155Z"));
        QCOMPARE(report::reportBaseName("", "  ", "2026-01-02T03:04:05.000Z"),
                 QString("report_measurement_20260102-0304Z"));
    }

    void claimedDirectoriesNeverOverwrite()
    {
        QTemporaryDir directory;
        QVERIFY(QDir(directory.path()).mkdir("existing"));
        QVERIFY(QDir(directory.path()).mkdir("existing-2"));
        QVERIFY(QFile(QDir(directory.path()).filePath("existing-2/content")).open(QIODevice::WriteOnly));
        QVERIFY(QDir(directory.path()).mkdir("staging"));
        QFile marker(QDir(directory.path()).filePath("staging/marker"));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.close();
        const auto claimed = report::claimUniqueDirectory(directory.path(), "existing", [&](const QString& path) {
            return QDir().rename(QDir(directory.path()).filePath("staging"), path);
        });
        QCOMPARE(claimed, QDir(directory.path()).filePath("existing-3"));
        QVERIFY(QFileInfo::exists(claimed + "/marker"));
        QVERIFY(QDir(QDir(directory.path()).filePath("existing")).isEmpty());
        QVERIFY(QFileInfo::exists(QDir(directory.path()).filePath("existing-2/content")));
    }

    void exportedFilesHaveReadableNamesAndModes()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto target = QDir(directory.path()).filePath("out");
        QVERIFY(QDir().mkpath(target));
        const auto first = workspace.exportMeasurementReport(measurementId, QUrl::fromLocalFile(target), "en");
        QVERIFY2(!first.isEmpty(), qPrintable(workspace.lastError()));
        const auto folder = first.directory.toLocalFile();
        const auto snapshot = QJsonDocument::fromJson(readFile(exportedreport::snapshotPath(folder))).object();
        const auto base = report::reportBaseName("Job {{points}} <script>literal</script>", "Individual measurement",
                                                 snapshot.value("createdUtc").toString());
        QVERIFY(QFileInfo(folder).fileName().startsWith("Job-points-script-literal-script_Individual-measurement_"));
        QCOMPARE(QFileInfo(folder).fileName(), base);
        QCOMPARE(QDir(folder).entryList(QDir::Files | QDir::Hidden, QDir::Name),
                 QStringList({base + ".json", base + ".pdf", "manifest.json"}));
        QCOMPARE(first.pdf.toLocalFile(), QDir(folder).filePath(base + ".pdf"));
        QCOMPARE(snapshot.value("reportId").toString(), first.reportId);
        const auto manifest = QJsonDocument::fromJson(readFile(QDir(folder).filePath("manifest.json"))).object();
        QStringList listed;
        for (const auto& file : manifest.value("files").toArray())
            listed.append(file.toObject().value("path").toString());
        QCOMPARE(listed, QStringList({base + ".json", base + ".pdf"}));
        QCOMPARE(QDir(target).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size(), 1);
#ifndef Q_OS_WIN
        QCOMPARE(exportedreport::firstUnexpectedMode(folder), QString());
#endif
        // A second export in the same minute takes the next free suffix; it never overwrites the first.
        const auto second = workspace.exportMeasurementReport(measurementId, QUrl::fromLocalFile(target), "en");
        QVERIFY2(!second.isEmpty(), qPrintable(workspace.lastError()));
        const auto secondFolder = second.directory.toLocalFile();
        const auto secondSnapshot =
            QJsonDocument::fromJson(readFile(exportedreport::snapshotPath(secondFolder))).object();
        const auto secondBase =
            report::reportBaseName("Job {{points}} <script>literal</script>", "Individual measurement",
                                   secondSnapshot.value("createdUtc").toString());
        QCOMPARE(QFileInfo(secondFolder).fileName(), secondBase == base ? base + "-2" : secondBase);
        QVERIFY(QFileInfo::exists(folder));
        QVERIFY(first.reportId != second.reportId);
    }

    // The export runs on a pool thread of the workspace, not on the thread that started it; destroying the
    // workspace waits for a running export and leaves nothing behind.
    void asyncExportRunsOffThreadAndEndsWithTheWorkspace()
    {
        QTemporaryDir directory;
        const auto target = QUrl::fromLocalFile(directory.path());
        QSemaphore gate;
        std::atomic<QThread*> stagingThread{nullptr};
        std::atomic<bool> staged{false};
        std::unique_ptr<QThread> releaser;
        {
            workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
            const auto measurementId = prepare(workspace);
            QVERIFY(!measurementId.isEmpty());
            workspace.setExportStagingHook([&]() {
                stagingThread = QThread::currentThread();
                gate.acquire();
                staged = true;
            });
            QSignalSpy finished(&workspace, &workspace::Workspace::reportExportFinished);
            QVERIFY(!workspace.exportReportAsync(measurementId, target, "en", false).isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(stagingThread.load() != nullptr, 10000);
            QVERIFY(stagingThread.load() != QThread::currentThread());
            QCOMPARE(stagingThread.load()->priority(), QThread::LowPriority);
            QVERIFY(workspace.reportExportRunning());
            // The destructor blocks this thread until the staging task is over.
            releaser.reset(QThread::create([&gate]() {
                QThread::msleep(200);
                gate.release();
            }));
            releaser->start();
        }
        QVERIFY(releaser->wait(10000));
        QVERIFY(staged.load());
        QVERIFY(exportedreport::folders(directory.path()).isEmpty());
        QVERIFY(QDir(directory.path()).entryList({".ofm-report-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }

    void asyncExportJournalsAndRejectsConcurrentExports()
    {
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto target = QUrl::fromLocalFile(directory.path());
        QSignalSpy finished(&workspace, &workspace::Workspace::reportExportFinished);
        const auto requestId = workspace.exportReportAsync(measurementId, target, "de", false);
        QVERIFY2(!requestId.isEmpty(), qPrintable(workspace.lastError()));
        QCOMPARE(finished.size(), 0);
        QVERIFY(workspace.exportReportAsync(measurementId, target, "en", false).isEmpty());
        QVERIFY(workspace.lastError().contains("already running"));
        QVERIFY(workspace.exportMeasurementReport(measurementId, target, "en").isEmpty());
        QVERIFY(workspace.lastError().contains("already running"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
        QCOMPARE(finished.first().at(0).toString(), requestId);
        const auto result = finished.first().at(1).value<workspace::ReportExportResult>();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(result.pages > 0);
        QVERIFY(QFileInfo::exists(result.pdf.toLocalFile()));
        QVERIFY(QFileInfo::exists(result.snapshot.toLocalFile()));
        QCOMPARE(exportedreport::folders(directory.path()).size(), 1);
        QVERIFY(QDir(directory.path()).entryList({".ofm-report-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
        int journaled = 0;
        withDatabase(databasePath, [&](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("SELECT payload FROM events WHERE kind='measurement-report-exported'"));
            while (query.next()) {
                const auto payload = QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object();
                QCOMPARE(payload.value("reportId").toString(), result.reportId);
                QCOMPARE(payload.value("manifest").toObject().value("files").toArray().size(), 2);
                ++journaled;
            }
        });
        QCOMPARE(journaled, 1);
        // The guard is released: a new export starts again.
        QVERIFY(!workspace.exportReportAsync(measurementId, target, "en", false).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 20000);
    }

    void asyncExportFailsWhenTheMeasurementChanges()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        QSignalSpy finished(&workspace, &workspace::Workspace::reportExportFinished);
        QVERIFY(
            !workspace.exportReportAsync(measurementId, QUrl::fromLocalFile(directory.path()), "en", false).isEmpty());
        QVERIFY(workspace.cancelPreparation(measurementId, "Cancelled during export"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
        QVERIFY(finished.first().at(1).value<workspace::ReportExportResult>().error.contains(
            "changed during the report export"));
        QVERIFY(exportedreport::folders(directory.path()).isEmpty());
        QTRY_VERIFY(QDir(directory.path()).entryList({".ofm-report-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }

    void capturedChecksPreserveUnavailableValues()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto point =
            testsupport::measurementJson(workspace).last().toMap().value("points").toList().first().toMap();
        const auto measurementPointId = point.value("id").toString();
        const auto archivePath = directory.filePath("capture");
        const auto observed = QDateTime::currentDateTimeUtc();
        {
            storage::TimeSeriesArchive archive(archivePath,
                                               {QUuid(measurementId), QUuid(measurementPointId), 48000, 2.0});
            QVERIFY(archive.open());
            const storage::SourceArchiveStart start{QUuid(point.value("snapshot").toMap().value("sourceId").toString()),
                                                    chain().value("sourceSnapshot").toObject(), 2, 1,
                                                    math::FieldCheckConfiguration{}};
            QVERIFY(archive.recordSourceStart(start));
            const float sample = 1.0f;
            math::FieldCheckAccumulator accumulator(48000, 2.0, *start.fieldCheck);
            accumulator.addSamples(&sample, 1);
            math::EnergyInterval interval;
            interval.sampleCount = 1;
            interval.sumSquaredFullScale = 1;
            interval.peakFullScale = 1;
            interval.clippedSampleCount = 1;
            QVERIFY(archive.append({interval}));
            storage::SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = 2;
            closure.channel = 1;
            closure.observedFrames = 1;
            QVERIFY(archive.finalize(closure));
            QVERIFY(archive.recordFieldCheck(accumulator.result()));
        }
        auto documentation = observation();
        documentation.insert("observedUtc", observed.toString(Qt::ISODateWithMs));
        documentation.insert("confirmedForThisMeasurement", true);
        const auto preview = workspace.inspectCapturedPreCheck(measurementPointId, archivePath);
        QVERIFY(!preview.isEmpty());
        QVERIFY(workspace.recordCapturedPreCheck(measurementPointId, archivePath, preview.value("digest").toString(),
                                                 QJsonObject::fromVariantMap(documentation)));
        const auto exported =
            workspace.exportMeasurementReport(measurementId, QUrl::fromLocalFile(directory.path()), "en");
        QVERIFY2(!exported.isEmpty(), qPrintable(workspace.lastError()));
        const auto snapshot =
            QJsonDocument::fromJson(readFile(exportedreport::snapshotPath(exported.directory.toLocalFile()))).object();
        const auto retained = snapshot.value("measurement")
                                  .toObject()
                                  .value("points")
                                  .toArray()
                                  .first()
                                  .toObject()
                                  .value("checks")
                                  .toArray()
                                  .first()
                                  .toObject()
                                  .value("observation")
                                  .toObject();
        QCOMPARE(retained.value("evidence").toObject(), preview.value("evidence").toObject());
        QString html, error;
        QVERIFY(report::measurementReportHtml(snapshot, exported.snapshotSha256, defaultLayout(), html, error));
        QTextDocument document;
        document.setHtml(html);
        const auto plain = document.toPlainText();
        QVERIFY(plain.contains("Reading dB"));
        QVERIFY(!plain.contains("Range dB"));
        QVERIFY(plain.count("unavailable") >= 2);
        QVERIFY(plain.contains("Clipped samples: 1"));
        QVERIFY(plain.contains("Automatic capture"));
        QVERIFY(plain.contains(preview.value("digest").toString()));
    }

    void pointsCanBeEditedAndDeleted()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto job = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        const auto sourceId = QUuid::createUuid().toString();
        QVERIFY2(workspace.addPoint(job, "FOH", sourceId, chain()), qPrintable(workspace.lastError()));
        const auto point = testsupport::jobJson(workspace).last().toMap().value("points").toList().first().toMap();
        const auto jobPointId = point.value("id").toString();
        QVERIFY(!jobPointId.isEmpty());

        // Editing keeps the point identity and replaces name, source and chain.
        const auto newSourceId = QUuid::createUuid().toString();
        auto edited = chain();
        edited["microphone"] = "Other mic";
        QVERIFY2(workspace.updatePoint(job, jobPointId, "Front row", newSourceId, edited),
                 qPrintable(workspace.lastError()));
        const auto updated = testsupport::jobJson(workspace).last().toMap().value("points").toList().first().toMap();
        QCOMPARE(updated.value("id").toString(), jobPointId);
        QCOMPARE(updated.value("name").toString(), QString("Front row"));
        QCOMPARE(updated.value("sourceId").toString(), QUuid(newSourceId).toString(QUuid::WithoutBraces));
        QCOMPARE(updated.value("chain").toMap().value("microphone").toString(), QString("Other mic"));

        // An incomplete chain is rejected and leaves the point untouched.
        auto incomplete = chain();
        incomplete["calibrator"] = "  ";
        QVERIFY(!workspace.updatePoint(job, jobPointId, "Front row", newSourceId, incomplete));
        QVERIFY(!workspace.lastError().isEmpty());
        QCOMPARE(testsupport::jobJson(workspace).last().toMap().value("points").toList().size(), 1);

        // Deleting removes the point from the job.
        QVERIFY2(workspace.deletePoint(job, jobPointId), qPrintable(workspace.lastError()));
        QVERIFY(testsupport::jobJson(workspace).last().toMap().value("points").toList().isEmpty());
        // Deleting again reports a missing point instead of succeeding silently.
        QVERIFY(!workspace.deletePoint(job, jobPointId));
    }

    void pointUsedByPreparationCannotBeDeleted()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto job = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        const auto jobPointId = testsupport::jobJson(workspace)
                                    .last()
                                    .toMap()
                                    .value("points")
                                    .toList()
                                    .first()
                                    .toMap()
                                    .value("id")
                                    .toString();
        QVERIFY(!workspace.deletePoint(job, jobPointId));
        QVERIFY(workspace.lastError().contains("unrecorded measurement"));
        QCOMPARE(testsupport::jobJson(workspace).last().toMap().value("points").toList().size(), 1);
    }

    void recordingNeedsRunningInputs()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        workspace.setRecordingSourceResolver(
            [](const QString&, const QJsonObject&, QJsonObject&, QString&) { return true; });
        bool exists = false;
        QStringList activated;
        bool canStart = false;
        workspace.setSourceSnapshotReader([&](const QString&, QJsonObject& snapshot, QString& error) {
            if (!exists) {
                error = "gone";
                return false;
            }
            snapshot = QJsonObject{{"gain", 0}};
            return true;
        });
        workspace.setSourceActivator([&](const QString& id, QString& error) {
            activated.append(id);
            if (!canStart)
                error = "no device";
            return canStart;
        });
        // A deleted input stops the recording before anything is frozen.
        QVERIFY(workspace.prepareRecording(measurementId, true, false, 0).isEmpty());
        QVERIFY(workspace.lastError().contains("no longer available"));
        QVERIFY(activated.isEmpty());
        // An input that cannot be switched on stops it as well.
        exists = true;
        QVERIFY(workspace.prepareRecording(measurementId, true, false, 0).isEmpty());
        QVERIFY(workspace.lastError().contains("could not be switched on: no device"));
        QCOMPARE(activated.size(), 1);
        QCOMPARE(testsupport::measurementJson(workspace).last().toMap().value("state").toString(),
                 QString("preparing"));
    }

    void preparationFollowsAPointThatGetsAnotherInput()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto job = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        const auto jobPointId = testsupport::jobJson(workspace)
                                    .last()
                                    .toMap()
                                    .value("points")
                                    .toList()
                                    .first()
                                    .toMap()
                                    .value("id")
                                    .toString();
        const auto newSourceId = QUuid::createUuid().toString();
        auto edited = chain();
        edited["sourceSnapshot"] = QJsonObject{{"name", "Replacement"}, {"gain", 0}};
        QVERIFY2(workspace.updatePoint(job, jobPointId, "FOH", newSourceId, edited), qPrintable(workspace.lastError()));
        const auto point =
            testsupport::measurementJson(workspace).last().toMap().value("points").toList().first().toMap();
        QCOMPARE(point.value("snapshot").toMap().value("sourceId").toString(),
                 QUuid(newSourceId).toString(QUuid::WithoutBraces));
        QCOMPARE(point.value("snapshot")
                     .toMap()
                     .value("chain")
                     .toMap()
                     .value("sourceSnapshot")
                     .toMap()
                     .value("name")
                     .toString(),
                 QString("Replacement"));
    }

    void pointOfACancelledPreparationCanBeDeleted()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto job = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        const auto jobPointId = testsupport::jobJson(workspace)
                                    .last()
                                    .toMap()
                                    .value("points")
                                    .toList()
                                    .first()
                                    .toMap()
                                    .value("id")
                                    .toString();
        QVERIFY(workspace.cancelPreparation(measurementId, "Test"));
        QVERIFY2(workspace.deletePoint(job, jobPointId), qPrintable(workspace.lastError()));
        QVERIFY(testsupport::jobJson(workspace).last().toMap().value("points").toList().isEmpty());
        // The cancelled measurement keeps its own snapshot of the deleted point.
        const auto measurement = testsupport::measurementJson(workspace).last().toMap();
        QCOMPARE(measurement.value("points").toList().size(), 1);
        QCOMPARE(
            measurement.value("points").toList().first().toMap().value("snapshot").toMap().value("name").toString(),
            QString("FOH"));
        // A new point can reuse the name, and preparing sees only the new one.
        QVERIFY2(workspace.addPoint(job, "FOH", QUuid::createUuid().toString(), chain()),
                 qPrintable(workspace.lastError()));
        QVERIFY2(workspace.prepareMeasurement(job, "Second", "Operator"), qPrintable(workspace.lastError()));
        QCOMPARE(testsupport::measurementJson(workspace).last().toMap().value("points").toList().size(), 1);
    }

    void preparationRefusesAPointWhoseSourceIsGone()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto job = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        QVERIFY2(workspace.addPoint(job, "FOH", QUuid::createUuid().toString(), chain()),
                 qPrintable(workspace.lastError()));
        workspace.setSourceSnapshotReader([](const QString&, QJsonObject&, QString& error) {
            error = "The configured input source is unavailable.";
            return false;
        });
        QVERIFY(!workspace.prepareMeasurement(job, "Measurement", "Operator"));
        QVERIFY(workspace.lastError().contains("“FOH” is no longer available"));
        QVERIFY(workspace.lastError().contains("Choose an input"));
    }

    void missingChecksAndCancelledPreparation()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto measurementId = prepare(workspace);
        QVERIFY(!measurementId.isEmpty());
        QVERIFY(workspace.cancelPreparation(measurementId, "Cancelled <test>"));
        const auto exported =
            workspace.exportMeasurementReport(measurementId, QUrl::fromLocalFile(directory.path()), "en");
        QVERIFY2(!exported.isEmpty(), qPrintable(workspace.lastError()));
        const auto snapshot =
            QJsonDocument::fromJson(readFile(exportedreport::snapshotPath(exported.directory.toLocalFile()))).object();
        QString html, error;
        QVERIFY(report::measurementReportHtml(snapshot, exported.snapshotSha256, defaultLayout(), html, error));
        QVERIFY(html.contains("Pre-check") && html.contains("? missing"));
        QVERIFY(html.contains("CANCELLED / NO RECORDING"));
        QVERIFY(html.contains("Cancelled &lt;test&gt;"));
        QVERIFY(snapshot.value("journal").toArray().size() > 0);
        QVERIFY(!html.contains("Original event payload"));
    }

    void invalidExports_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto* name :
             {"not-ready", "missing-measurement", "empty-measurement", "language", "remote", "relative",
              "missing-directory", "file", "journal-failure", "damaged-event", "unknown-check"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void invalidExports()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        QTemporaryDir destination;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        auto measurementId = scenario == "not-ready" ? QString("not-ready") : prepare(workspace);
        auto target = QUrl::fromLocalFile(destination.path());
        if (scenario == "missing-measurement")
            measurementId = QUuid::createUuid().toString();
        if (scenario == "empty-measurement")
            measurementId.clear();
        if (scenario == "remote")
            target = QUrl("https://example.invalid/export");
        if (scenario == "relative")
            target = QUrl("relative");
        if (scenario == "missing-directory")
            target = QUrl::fromLocalFile(directory.filePath("does-not-exist"));
        if (scenario == "file")
            target = QUrl::fromLocalFile(databasePath);
        if (scenario == "journal-failure" || scenario == "damaged-event" || scenario == "unknown-check") {
            withDatabase(databasePath, [&](QSqlDatabase& database) {
                QSqlQuery query(database);
                if (scenario == "journal-failure")
                    QVERIFY(query.exec("CREATE TRIGGER reject_report BEFORE INSERT ON events "
                                       "WHEN NEW.kind='measurement-report-exported' "
                                       "BEGIN SELECT RAISE(FAIL,'Injected journal failure'); END"));
                if (scenario == "damaged-event")
                    QVERIFY(query.exec("UPDATE events SET payload='broken' WHERE kind='measurement-prepared'"));
                if (scenario == "unknown-check") {
                    query.prepare(
                        "INSERT INTO field_checks VALUES('unknown',?,?,'{\"kind\":\"future-kind\"}',NULL,'')");
                    query.addBindValue(testsupport::measurementJson(workspace)
                                           .last()
                                           .toMap()
                                           .value("points")
                                           .toList()
                                           .first()
                                           .toMap()
                                           .value("id"));
                    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
                    QVERIFY(query.exec());
                }
            });
        }
        QVERIFY(
            workspace.exportMeasurementReport(measurementId, target, scenario == "language" ? "xx" : "en").isEmpty());
        QVERIFY(!workspace.lastError().isEmpty());
        QCOMPARE(QDir(destination.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size(), 0);
    }
};

QTEST_MAIN(MeasurementReportTest)
#include "tst_measurementreport.moc"
