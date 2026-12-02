#include <QtTest>
#include <QMap>

#include "report/reporttranslator.h"
#include "report/templateengine.h"

namespace
{

using Templates = QMap<QString, QString>;

QVariantMap map(std::initializer_list<std::pair<QString, QVariant>> entries)
{
    return QVariantMap(entries);
}

// Renders `source` as the template "page"; `others` holds the partials.
struct Rendering {
    bool ok = false;
    QString html;
    QString error;
    QStringList missing;
};

Rendering render(const QString& source, const QVariant& data = QVariantMap{}, const Templates& others = {},
                 const QString& language = "en", bool strict = true)
{
    Templates templates = others;
    templates.insert("page", source);
    const report::Translator translator(language);
    report::TemplateEngine engine(
        [&](const QString& name, QString& text, QString& error) {
            if (!templates.contains(name)) {
                error = "no template " + name;
                return false;
            }
            text = templates.value(name);
            return true;
        },
        translator, strict);
    Rendering result;
    result.ok = engine.render("page", data, result.html, result.error);
    result.missing = translator.missing();
    return result;
}

void verifyRendered(const Rendering& result, const QString& expected)
{
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.html, expected);
}

void verifyError(const Rendering& result, const QString& expected)
{
    QVERIFY(!result.ok);
    QVERIFY2(result.error == expected, qPrintable("error: " + result.error + ", expected: " + expected));
}

} // namespace

class TemplateEngineTest : public QObject
{
    Q_OBJECT

private slots:
    void valuesAreEscapedAndRawValuesAreNot()
    {
        const auto data =
            map({{"text", "<b>\"a\" & 'b'</b>\nnext"}, {"html", "<i>x</i>"}, {"number", 4.5}, {"flag", true}});
        verifyRendered(render("[{{text}}] [{{{html}}}] [{{number}}] [{{flag}}] [{{ text }}]", data),
                       "[&lt;b&gt;&quot;a&quot; &amp; 'b'&lt;/b&gt;<br>next] [<i>x</i>] [4.5] [true] "
                       "[&lt;b&gt;&quot;a&quot; &amp; 'b'&lt;/b&gt;<br>next]");
    }

    void insertedValuesAreNeverInterpreted()
    {
        const auto data = map({{"user", "{{secret}} {{{secret}}} {{> page}} {{#if x}} {{tr \"Complete\"}}"},
                               {"secret", "no"},
                               {"x", true}});
        const auto expected = QString("{{secret}} {{{secret}}} {{&gt; page}} {{#if x}} {{tr &quot;Complete&quot;}}");
        verifyRendered(render("{{user}}", data), expected);
        verifyRendered(render("{{> inner}}", data, {{"inner", "{{user}}"}}), expected);
        verifyRendered(render("{{tr \"%1\" user}}", data, {}, "de"), expected);
        verifyRendered(render("{{{user}}}", data), QString(data.value("user").toString()));
    }

    void pathsResolveThroughScopes()
    {
        const auto data = map({{"title", "T"},
                               {"job", map({{"name", "N"}, {"owner", map({{"id", 7}})}})},
                               {"rows", QVariantList{map({{"name", "A"}}), map({{"name", "B"}, {"title", "inner"}})}}});
        verifyRendered(render("{{job.name}} {{job.owner.id}}", data), "N 7");
        verifyRendered(render("{{#each rows}}[{{name}}|{{title}}|{{job.name}}]{{/each}}", data), "[A|T|N][B|inner|N]");
        verifyRendered(render("{{#with job}}{{name}}/{{title}}/{{this.name}}{{/with}}", data), "N/T/N");
    }

    void conditions_data()
    {
        QTest::addColumn<QVariant>("value");
        QTest::addColumn<bool>("truthy");
        QTest::newRow("true") << QVariant(true) << true;
        QTest::newRow("false") << QVariant(false) << false;
        QTest::newRow("text") << QVariant("x") << true;
        QTest::newRow("empty text") << QVariant("") << false;
        QTest::newRow("zero") << QVariant(0) << false;
        QTest::newRow("number") << QVariant(2) << true;
        QTest::newRow("null") << QVariant() << false;
        QTest::newRow("list") << QVariant(QVariantList{1}) << true;
        QTest::newRow("empty list") << QVariant(QVariantList{}) << false;
        QTest::newRow("string list") << QVariant(QStringList{"a"}) << true;
        QTest::newRow("empty string list") << QVariant(QStringList{}) << false;
        QTest::newRow("map") << QVariant(map({{"a", 1}})) << true;
        QTest::newRow("empty map") << QVariant(QVariantMap{}) << false;
    }

    void conditions()
    {
        QFETCH(QVariant, value);
        QFETCH(bool, truthy);
        const auto data = map({{"v", value}});
        verifyRendered(render("{{#if v}}yes{{else}}no{{/if}}", data), truthy ? "yes" : "no");
        verifyRendered(render("{{#if !v}}yes{{else}}no{{/if}}", data), truthy ? "no" : "yes");
        verifyRendered(render("{{#unless v}}yes{{else}}no{{/unless}}", data), truthy ? "no" : "yes");
        verifyRendered(render("{{#unless !v}}yes{{else}}no{{/unless}}", data), truthy ? "yes" : "no");
        verifyRendered(render("a{{#if v}}b{{/if}}c", data), truthy ? "abc" : "ac");
    }

    void eachRepeatsItemsAndNests()
    {
        const auto data = map({{"rows", QVariantList{map({{"n", "a"}, {"cells", QStringList{"1", "2"}}}),
                                                     map({{"n", "b"}, {"cells", QStringList{}}}),
                                                     map({{"n", "c"}, {"cells", QStringList{"3"}}})}},
                               {"none", QVariantList{}},
                               {"words", QStringList{"x", "y"}}});
        verifyRendered(
            render("{{#each rows}}{{@index}}{{n}}:{{#each cells}}{{this}}{{@index}}{{else}}-{{/each}};{{/each}}", data),
            "0a:1021;1b:-;2c:30;");
        verifyRendered(render("[{{#each none}}x{{/each}}]", data), "[]");
        verifyRendered(render("[{{#each none}}x{{else}}empty{{/each}}]", data), "[empty]");
        verifyRendered(render("{{#each words}}<{{this}}>{{/each}}", data), "<x><y>");
    }

    void blockLinesAndTrailingLineBreakAreDropped()
    {
        const auto source = QString("<ul>\n{{#each rows}}\n    <li>{{this}}</li>\n{{/each}}\n  {{! note }}\n</ul>\n");
        verifyRendered(render(source, map({{"rows", QStringList{"a", "b"}}})),
                       "<ul>\n    <li>a</li>\n    <li>b</li>\n</ul>");
        verifyRendered(render("a {{#if x}}b{{/if}}\n", map({{"x", true}})), "a b");
        verifyRendered(render("{{> inner}}!", {}, {{"inner", "text\n"}}), "text!");
    }

    void partialsAreIncludedWithTheCurrentScope()
    {
        const Templates partials{{"row", "<{{name}}>{{> cell}}"}, {"cell", "[{{#with extra}}{{this}}{{/with}}]"}};
        const auto data =
            map({{"rows", QVariantList{map({{"name", "a"}, {"extra", "1"}}), map({{"name", "b"}, {"extra", ""}})}}});
        verifyRendered(render("{{#each rows}}{{> row}}{{/each}}", data, partials), "<a>[1]<b>[]");
    }

    void partialNestingIsLimited()
    {
        const Templates recursive{{"loop", "x{{> loop}}"}};
        const auto result = render("{{> loop}}", {}, recursive);
        QVERIFY(!result.ok);
        QVERIFY2(result.error.startsWith("loop:1: partials nested deeper than 16 levels"), qPrintable(result.error));

        // Sixteen nested includes are still allowed.
        Templates chain;
        for (int i = 1; i < 16; ++i)
            chain.insert(QString("p%1").arg(i), QString("{{> p%1}}").arg(i + 1));
        chain.insert("p16", "end");
        verifyRendered(render("{{> p1}}", {}, chain), "end");
        chain.insert("p16", "{{> p17}}");
        chain.insert("p17", "end");
        QVERIFY(!render("{{> p1}}", {}, chain).ok);
    }

    void translatedTextTakesArgumentsAfterTheTranslation()
    {
        const auto data = map({{"a", "<1>"}, {"b", "%1 {{x}}"}, {"c", 3}});
        verifyRendered(render("{{tr \"Correction evidence\"}}", data), "Correction evidence");
        verifyRendered(render("{{tr \"%2, %1 & %1\" a b}}", data), "%1 {{x}}, &lt;1&gt; &amp; &lt;1&gt;");
        verifyRendered(render("{{tr \"%3 %9\" a}}", data), "%3 %9");
        verifyRendered(render("{{tr \"say \\\"hi\\\" \\\\ %1\" c}}", data), "say &quot;hi&quot; \\ 3");
        verifyRendered(render("{{tr \"Correction evidence\"}}", data, {}, "de"), "Korrekturmessung / Nachweis");
        verifyRendered(
            render("{{tr \"Last 30-minute window incomplete (%1 of 30 min observed): its level is provisional.\" c}}",
                   data, {}, "de"),
            "Letztes 30-Minuten-Fenster unvollständig (3 von 30 min gemessen): sein Pegel ist vorläufig.");
    }

    void missingTranslationsAreRecorded()
    {
        const auto result = render(
            "{{tr \"Correction evidence\"}} {{tr \"Not in the catalog\"}} {{tr \"Not in the catalog\"}}", {}, {}, "de");
        verifyRendered(result, "Korrekturmessung / Nachweis Not in the catalog Not in the catalog");
        QCOMPARE(result.missing, QStringList{"Not in the catalog"});
        QVERIFY(render("{{tr \"Not in the catalog\"}}").missing.isEmpty());
    }

    void errorsNameTemplateAndLine_data()
    {
        QTest::addColumn<QString>("source");
        QTest::addColumn<QString>("error");
        QTest::newRow("unclosed tag") << "a\n{{x" << "page:2: unclosed tag";
        QTest::newRow("unclosed block") << "a\n\n{{#if x}}b" << "page:3: {{#if}} is not closed";
        QTest::newRow("unmatched close") << "{{#if x}}\n{{/each}}"
                                         << "page:2: {{/each}} does not close {{#if}} of line 1";
        QTest::newRow("stray close") << "a\n{{/if}}" << "page:2: unexpected {{/if}}";
        QTest::newRow("stray else") << "{{else}}" << "page:1: unexpected {{else}}";
        QTest::newRow("second else") << "{{#if x}}\n{{else}}\n{{else}}\n{{/if}}"
                                     << "page:3: {{else}} does not close {{#if}} of line 1";
        QTest::newRow("unknown block") << "{{#loop x}}{{/loop}}" << "page:1: unknown block '#loop'";
        QTest::newRow("bad path") << "x\n{{a b}}" << "page:2: invalid path 'a b'";
        QTest::newRow("bad block path") << "{{#each}}{{/each}}" << "page:1: invalid path '' in {{#each}}";
        QTest::newRow("bad partial name") << "{{> a/b}}" << "page:1: invalid partial name 'a/b'";
        QTest::newRow("tr without text") << "{{tr}}" << "page:1: {{tr}} needs a quoted source text";
        QTest::newRow("tr unterminated") << "{{tr \"a}}" << "page:1: {{tr}} text is not closed";
        QTest::newRow("tr bad escape") << "{{tr \"a\\n\"}}"
                                       << "page:1: {{tr}} text supports only the escapes \\\" and \\\\";
        QTest::newRow("tr bad argument") << "{{tr \"%1\" a-b}}" << "page:1: invalid path 'a-b' in {{tr}}";
        QTest::newRow("unknown value") << "a\n\nb{{missing}}" << "page:3: unknown value 'missing'";
        QTest::newRow("unknown nested value") << "{{job.owner}}" << "page:1: unknown value 'job.owner'";
        QTest::newRow("unknown condition") << "{{#if missing}}{{/if}}" << "page:1: unknown value 'missing'";
        QTest::newRow("unknown tr argument") << "{{tr \"%1\" missing}}" << "page:1: unknown value 'missing'";
        QTest::newRow("index outside each") << "{{@index}}" << "page:1: unknown value '@index'";
        QTest::newRow("unknown partial") << "a\n{{> nowhere}}"
                                         << "page:2: unknown partial 'nowhere': no template nowhere";
        QTest::newRow("list as text") << "{{list}}" << "page:1: 'list' is a list or map, not a text";
        QTest::newRow("text as list") << "{{#each text}}{{/each}}" << "page:1: 'text' is not a list";
    }

    void errorsNameTemplateAndLine()
    {
        QFETCH(QString, source);
        QFETCH(QString, error);
        const auto data = map({{"job", map({{"name", "N"}})}, {"list", QVariantList{1}}, {"text", "t"}});
        const auto result = render(source, data);
        verifyError(result, error);
        QVERIFY(result.html.isEmpty());
    }

    void errorsInPartialsNameThePartial()
    {
        verifyError(render("a\n{{> inner}}", {}, {{"inner", "x\n{{#if}}"}}), "inner:2: invalid path '' in {{#if}}");
        verifyError(render("{{> inner}}", {}, {{"inner", "\n\n{{nothing}}"}}), "inner:3: unknown value 'nothing'");
    }

    void lenientModeTreatsUnknownValuesAsEmpty()
    {
        verifyRendered(render("[{{a.b}}{{#if c}}x{{else}}y{{/if}}{{#each d}}z{{/each}}{{tr \"%1\" e}}{{@index}}]", {},
                              {}, "en", false),
                       "[y]");
    }

    void partialReferencesAreListed()
    {
        const Templates templates{{"page", "{{> b}}{{#if x}}{{> a}}{{else}}{{#each y}}{{> b}}{{/each}}{{/if}}"},
                                  {"broken", "{{#if}}"}};
        const report::Translator translator("en");
        report::TemplateEngine engine(
            [&](const QString& name, QString& text, QString& error) {
                if (!templates.contains(name)) {
                    error = "no template " + name;
                    return false;
                }
                text = templates.value(name);
                return true;
            },
            translator);
        QStringList partials;
        QString error;
        QVERIFY2(engine.partialReferences("page", partials, error), qPrintable(error));
        QCOMPARE(partials, QStringList({"a", "b"}));
        QVERIFY(!engine.partialReferences("broken", partials, error));
        QCOMPARE(error, QString("broken:1: invalid path '' in {{#if}}"));
        QVERIFY(!engine.partialReferences("absent", partials, error));
    }
};

QTEST_GUILESS_MAIN(TemplateEngineTest)
#include "tst_templateengine.moc"
