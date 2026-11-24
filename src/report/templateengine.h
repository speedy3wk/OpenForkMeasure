#ifndef REPORT_TEMPLATEENGINE_H
#define REPORT_TEMPLATEENGINE_H

#include <QString>
#include <QStringList>
#include <QVariant>
#include <functional>
#include <memory>

namespace report {

class Translator;

// Renders HTML templates against a data tree of QVariantMap, QVariantList, QString, bool and numbers.
//
//   {{path}}              HTML-escaped value; a line break becomes <br>
//   {{{path}}}            raw HTML; only for pre-rendered blocks and image data
//   {{tr "Text %1" a b}}  text translated in the context "report"; the values of the paths a and b replace
//                         %1 and %2 after the translation and are escaped; \" and \\ are the only escapes
//   {{#if path}}..{{else}}..{{/if}}, {{#unless path}}, {{#if !path}}
//   {{#each path}}..{{else}}..{{/each}}   one scope per item: {{this}}, {{@index}}, fields of the item
//   {{#with path}}..{{/with}}             the value becomes the scope; skipped when it is false or empty
//   {{> name}}            renders the template `name` with the current scope
//   {{! comment }}
//
// A path is a dotted name. Its first segment is looked up in the innermost scope that has it, then in
// the enclosing scopes. Block and comment tags that stand alone on a line remove the whole line, and
// one line break at the end of a template is dropped, so a partial can be placed inside a line.
// Inserted values are never interpreted as template syntax. Number and date formatting is done by the
// caller; the data holds final strings.
//
// In strict mode an unknown path is an error; otherwise it is empty and false. Every error names the
// template and line ("name:12: message") and makes the rendering fail.
class TemplateEngine {
public:
    // Reads the source of the template `name`; false with `error` set when it cannot.
    using Loader = std::function<bool(const QString &name, QString &source, QString &error)>;
    static constexpr int MaxPartialDepth = 16;

    TemplateEngine(Loader loader, const Translator &translator, bool strict = true);
    ~TemplateEngine();
    TemplateEngine(const TemplateEngine &) = delete;
    TemplateEngine &operator=(const TemplateEngine &) = delete;

    bool render(const QString &name, const QVariant &data, QString &html, QString &error);
    // The partials the template `name` includes directly, sorted and without duplicates.
    bool partialReferences(const QString &name, QStringList &partials, QString &error);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace report

#endif
