#include "templateengine.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <vector>

#include "reporttranslator.h"

namespace report
{
namespace
{

QString failure(const QString& name, int line, const QString& message)
{
    return QString("%1:%2: %3").arg(name).arg(line).arg(message);
}

QString escaped(const QString& value)
{
    return value.toHtmlEscaped().replace('\n', "<br>");
}

struct Token {
    enum class Type { Text, Tag, Raw };
    Type type;
    QString text;
    int line;
};

int lineBreaks(const QString& source, qsizetype from, qsizetype to)
{
    return int(std::count(source.cbegin() + from, source.cbegin() + to, QChar('\n')));
}

// Block and comment tags alone on a line take the line with them, so templates can be indented.
bool isLineTag(const QString& content)
{
    return content == "else" || content.startsWith('#') || content.startsWith('/') || content.startsWith('!');
}

bool standsAlone(const QString& source, qsizetype open, qsizetype end, qsizetype& lineStart, qsizetype& next)
{
    lineStart = open == 0 ? 0 : source.lastIndexOf('\n', open - 1) + 1;
    for (auto i = lineStart; i < open; ++i)
        if (source[i] != ' ' && source[i] != '\t')
            return false;
    auto after = end;
    while (after < source.size() && (source[after] == ' ' || source[after] == '\t'))
        ++after;
    if (after < source.size() && source[after] != '\n')
        return false;
    next = after < source.size() ? after + 1 : after;
    return true;
}

bool tokenize(const QString& name, const QString& source, std::vector<Token>& tokens, QString& error)
{
    QString text;
    qsizetype position = 0;
    int line = 1;
    const auto flush = [&] {
        if (!text.isEmpty())
            tokens.push_back({Token::Type::Text, text, line});
        text.clear();
    };
    for (auto open = source.indexOf("{{"); open >= 0; open = source.indexOf("{{", position)) {
        const bool raw = source.mid(open, 3) == "{{{";
        const QString closer = raw ? "}}}" : "}}";
        const auto start = open + (raw ? 3 : 2);
        const auto close = source.indexOf(closer, start);
        const auto tagLine = line + lineBreaks(source, position, open);
        if (close < 0) {
            error = failure(name, tagLine, "unclosed tag");
            return false;
        }
        const auto content = source.mid(start, close - start).trimmed();
        const auto end = close + closer.size();
        text += source.mid(position, open - position);
        auto next = end;
        qsizetype lineStart = 0;
        if (!raw && isLineTag(content) && standsAlone(source, open, end, lineStart, next))
            text.chop(std::min(text.size(), open - lineStart));
        flush();
        tokens.push_back({raw ? Token::Type::Raw : Token::Type::Tag, content, tagLine});
        line = tagLine + lineBreaks(source, open, next);
        position = next;
    }
    text += source.mid(position);
    flush();
    return true;
}

enum class Kind { Text, Value, Raw, Translate, If, Each, With, Partial };

struct Node {
    Kind kind = Kind::Text;
    int line = 0;
    QString text; // literal text, partial name or translation source
    QString path;
    bool negate = false;   // {{#unless}} and {{#if !path}}
    QStringList arguments; // paths of the translation placeholders
    std::vector<Node> body;
    std::vector<Node> otherwise;
};

struct Template {
    QString name;
    std::vector<Node> nodes;
};

bool validPath(const QString& path)
{
    static const QRegularExpression pattern("^(@index|[A-Za-z_][A-Za-z0-9_]*(\\.[A-Za-z_][A-Za-z0-9_]*)*)$");
    return pattern.match(path).hasMatch();
}

bool validPartialName(const QString& name)
{
    static const QRegularExpression pattern("^[A-Za-z0-9_-]+$");
    return pattern.match(name).hasMatch();
}

class Parser
{
public:
    Parser(const QString& name, std::vector<Token> tokens) : m_name(name), m_tokens(std::move(tokens)) {}

    bool parse(std::vector<Node>& nodes, QString& error)
    {
        Terminator stop;
        if (sequence(nodes, stop) && stop.tag.isEmpty())
            return true;
        if (m_error.isEmpty())
            m_error = failure(m_name, stop.line, QString("unexpected {{%1}}").arg(stop.tag));
        error = m_error;
        return false;
    }

private:
    struct Terminator {
        QString tag;
        int line = 0;
    };

    bool fail(int line, const QString& message)
    {
        m_error = failure(m_name, line, message);
        return false;
    }

    bool sequence(std::vector<Node>& nodes, Terminator& stop)
    {
        while (m_index < m_tokens.size()) {
            const auto& token = m_tokens[m_index++];
            if (token.type == Token::Type::Text) {
                Node node;
                node.line = token.line;
                node.text = token.text;
                nodes.push_back(std::move(node));
            } else if (token.type == Token::Type::Raw) {
                if (!pathNode(token, Kind::Raw, token.text, nodes))
                    return false;
            } else if (token.text == "else" || token.text.startsWith('/')) {
                stop = {token.text, token.line};
                return true;
            } else if (!tag(token, nodes)) {
                return false;
            }
        }
        stop = {};
        return true;
    }

    bool pathNode(const Token& token, Kind kind, const QString& path, std::vector<Node>& nodes)
    {
        if (!validPath(path))
            return fail(token.line, QString("invalid path '%1'").arg(path));
        Node node;
        node.kind = kind;
        node.line = token.line;
        node.path = path;
        nodes.push_back(std::move(node));
        return true;
    }

    bool tag(const Token& token, std::vector<Node>& nodes)
    {
        const auto& content = token.text;
        if (content.startsWith('!'))
            return true;
        if (content.startsWith('>'))
            return partial(token, content.mid(1).trimmed(), nodes);
        const auto split = content.indexOf(QRegularExpression("\\s"));
        const auto keyword = split < 0 ? content : content.left(split);
        const auto argument = split < 0 ? QString() : content.mid(split).trimmed();
        if (keyword == "tr")
            return translation(token, argument, nodes);
        if (keyword.startsWith('#'))
            return block(token, keyword.mid(1), argument, nodes);
        return pathNode(token, Kind::Value, content, nodes);
    }

    bool partial(const Token& token, const QString& name, std::vector<Node>& nodes)
    {
        if (!validPartialName(name))
            return fail(token.line, QString("invalid partial name '%1'").arg(name));
        Node node;
        node.kind = Kind::Partial;
        node.line = token.line;
        node.text = name;
        nodes.push_back(std::move(node));
        return true;
    }

    bool block(const Token& token, const QString& keyword, QString argument, std::vector<Node>& nodes)
    {
        Node node;
        node.line = token.line;
        if (keyword == "if" || keyword == "unless") {
            node.kind = Kind::If;
            node.negate = keyword == "unless";
            if (argument.startsWith('!')) {
                node.negate = !node.negate;
                argument = argument.mid(1).trimmed();
            }
        } else if (keyword == "each" || keyword == "with") {
            node.kind = keyword == "each" ? Kind::Each : Kind::With;
        } else {
            return fail(token.line, QString("unknown block '#%1'").arg(keyword));
        }
        if (!validPath(argument))
            return fail(token.line, QString("invalid path '%1' in {{#%2}}").arg(argument, keyword));
        node.path = argument;
        Terminator stop;
        if (!sequence(node.body, stop))
            return false;
        if (stop.tag == "else" && !sequence(node.otherwise, stop))
            return false;
        if (stop.tag != "/" + keyword)
            return fail(
                stop.tag.isEmpty() ? token.line : stop.line,
                stop.tag.isEmpty()
                    ? QString("{{#%1}} is not closed").arg(keyword)
                    : QString("{{%1}} does not close {{#%2}} of line %3").arg(stop.tag, keyword).arg(token.line));
        nodes.push_back(std::move(node));
        return true;
    }

    // {{tr "source text" path...}}
    bool translation(const Token& token, const QString& argument, std::vector<Node>& nodes)
    {
        Node node;
        node.kind = Kind::Translate;
        node.line = token.line;
        if (!argument.startsWith('"'))
            return fail(token.line, "{{tr}} needs a quoted source text");
        qsizetype i = 1;
        for (; i < argument.size() && argument[i] != '"'; ++i) {
            if (argument[i] == '\\') {
                ++i;
                if (i >= argument.size() || (argument[i] != '"' && argument[i] != '\\'))
                    return fail(token.line, "{{tr}} text supports only the escapes \\\" and \\\\");
            }
            node.text += argument[i];
        }
        if (i >= argument.size())
            return fail(token.line, "{{tr}} text is not closed");
        node.arguments = argument.mid(i + 1).split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
        for (const auto& path : std::as_const(node.arguments))
            if (!validPath(path))
                return fail(token.line, QString("invalid path '%1' in {{tr}}").arg(path));
        nodes.push_back(std::move(node));
        return true;
    }

    const QString m_name;
    const std::vector<Token> m_tokens;
    size_t m_index = 0;
    QString m_error;
};

class TemplateStore
{
public:
    explicit TemplateStore(TemplateEngine::Loader loader) : m_loader(std::move(loader)) {}

    // `loaded` tells a template that cannot be read (error from the loader) from one that cannot be parsed.
    std::shared_ptr<const Template> load(const QString& name, QString& error, bool& loaded)
    {
        loaded = true;
        const auto cached = m_cache.constFind(name);
        if (cached != m_cache.cend())
            return *cached;
        QString source;
        if (!m_loader(name, source, error)) {
            loaded = false;
            return nullptr;
        }
        source.replace("\r\n", "\n");
        if (source.endsWith('\n'))
            source.chop(1);
        std::vector<Token> tokens;
        auto parsed = std::make_shared<Template>();
        parsed->name = name;
        if (!tokenize(name, source, tokens, error) || !Parser(name, std::move(tokens)).parse(parsed->nodes, error))
            return nullptr;
        m_cache.insert(name, parsed);
        return parsed;
    }

private:
    TemplateEngine::Loader m_loader;
    QHash<QString, std::shared_ptr<const Template>> m_cache;
};

struct Scope {
    QVariant value;
    int index = -1;
};

bool isMap(const QVariant& value)
{
    return value.typeId() == QMetaType::QVariantMap;
}

bool isList(const QVariant& value)
{
    return value.typeId() == QMetaType::QVariantList || value.typeId() == QMetaType::QStringList;
}

QVariantList listItems(const QVariant& value)
{
    return value.typeId() == QMetaType::QStringList ? QVariant(value.toStringList()).toList() : value.toList();
}

bool truthy(const QVariant& value)
{
    switch (value.typeId()) {
    case QMetaType::UnknownType:
        return false;
    case QMetaType::Bool:
        return value.toBool();
    case QMetaType::QString:
        return !value.toString().isEmpty();
    case QMetaType::QVariantMap:
        return !value.toMap().isEmpty();
    case QMetaType::QVariantList:
    case QMetaType::QStringList:
        return !listItems(value).isEmpty();
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
    case QMetaType::Double:
    case QMetaType::Float:
        return value.toDouble() != 0;
    default:
        return !value.isNull();
    }
}

// %1 to %9 are replaced in one pass, so inserted values are never scanned for placeholders.
QString substitute(const QString& text, const QStringList& arguments)
{
    QString result;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto digit = i + 1 < text.size() ? text[i + 1].digitValue() : -1;
        if (text[i] == '%' && digit >= 1 && digit <= arguments.size()) {
            result += arguments[digit - 1];
            ++i;
        } else {
            result += text[i];
        }
    }
    return result;
}

class Renderer
{
public:
    Renderer(TemplateStore& store, const Translator& translator, bool strict)
        : m_store(store), m_translator(translator), m_strict(strict)
    {
    }

    bool render(const QString& name, const QVariant& data, QString& html, QString& error)
    {
        bool loaded = true;
        const auto top = m_store.load(name, error, loaded);
        if (!top)
            return false;
        m_scopes.push_back({data, -1});
        if (!nodes(*top, top->nodes, 0)) {
            error = m_error;
            return false;
        }
        html = m_out;
        return true;
    }

private:
    bool fail(const Template& tpl, const Node& node, const QString& message)
    {
        m_error = failure(tpl.name, node.line, message);
        return false;
    }

    bool nodes(const Template& tpl, const std::vector<Node>& list, int depth)
    {
        for (const auto& node : list) {
            bool ok = true;
            switch (node.kind) {
            case Kind::Text:
                m_out += node.text;
                break;
            case Kind::Value:
            case Kind::Raw:
                ok = value(tpl, node);
                break;
            case Kind::Translate:
                ok = translation(tpl, node);
                break;
            case Kind::Partial:
                ok = partial(tpl, node, depth);
                break;
            default:
                ok = block(tpl, node, depth);
                break;
            }
            if (!ok)
                return false;
        }
        return true;
    }

    bool missing(const Template& tpl, const Node& node, const QString& path, QVariant& result)
    {
        result = {};
        return m_strict ? fail(tpl, node, QString("unknown value '%1'").arg(path)) : true;
    }

    bool lookup(const Template& tpl, const Node& node, const QString& path, QVariant& result)
    {
        if (path == "@index") {
            for (auto scope = m_scopes.rbegin(); scope != m_scopes.rend(); ++scope)
                if (scope->index >= 0) {
                    result = scope->index;
                    return true;
                }
            return missing(tpl, node, path, result);
        }
        const auto segments = path.split('.');
        bool found = segments.first() == "this";
        if (found)
            result = m_scopes.back().value;
        for (auto scope = m_scopes.rbegin(); !found && scope != m_scopes.rend(); ++scope)
            if (isMap(scope->value) && scope->value.toMap().contains(segments.first())) {
                result = scope->value.toMap().value(segments.first());
                found = true;
            }
        for (qsizetype i = 1; found && i < segments.size(); ++i) {
            found = isMap(result) && result.toMap().contains(segments[i]);
            if (found)
                result = result.toMap().value(segments[i]);
        }
        return found ? true : missing(tpl, node, path, result);
    }

    bool text(const Template& tpl, const Node& node, const QString& path, QString& result)
    {
        QVariant data;
        if (!lookup(tpl, node, path, data))
            return false;
        if (isMap(data) || isList(data))
            return fail(tpl, node, QString("'%1' is a list or map, not a text").arg(path));
        result = data.toString();
        return true;
    }

    bool value(const Template& tpl, const Node& node)
    {
        QString result;
        if (!text(tpl, node, node.path, result))
            return false;
        m_out += node.kind == Kind::Raw ? result : escaped(result);
        return true;
    }

    bool translation(const Template& tpl, const Node& node)
    {
        QStringList arguments;
        for (const auto& path : node.arguments) {
            QString result;
            if (!text(tpl, node, path, result))
                return false;
            arguments.append(escaped(result));
        }
        m_out += substitute(escaped(m_translator.translate("report", node.text.toUtf8().constData())), arguments);
        return true;
    }

    bool block(const Template& tpl, const Node& node, int depth)
    {
        QVariant data;
        if (!lookup(tpl, node, node.path, data))
            return false;
        if (node.kind == Kind::If)
            return nodes(tpl, truthy(data) != node.negate ? node.body : node.otherwise, depth);
        if (node.kind == Kind::With) {
            if (!truthy(data))
                return nodes(tpl, node.otherwise, depth);
            return scoped(tpl, node, data, -1, depth);
        }
        if (!isList(data) && truthy(data))
            return fail(tpl, node, QString("'%1' is not a list").arg(node.path));
        const auto items = isList(data) ? listItems(data) : QVariantList{};
        if (items.isEmpty())
            return nodes(tpl, node.otherwise, depth);
        for (int i = 0; i < items.size(); ++i)
            if (!scoped(tpl, node, items[i], i, depth))
                return false;
        return true;
    }

    bool scoped(const Template& tpl, const Node& node, const QVariant& data, int index, int depth)
    {
        m_scopes.push_back({data, index});
        const bool ok = nodes(tpl, node.body, depth);
        m_scopes.pop_back();
        return ok;
    }

    bool partial(const Template& tpl, const Node& node, int depth)
    {
        if (depth >= TemplateEngine::MaxPartialDepth)
            return fail(tpl, node,
                        QString("partials nested deeper than %1 levels (recursive include of '%2'?)")
                            .arg(TemplateEngine::MaxPartialDepth)
                            .arg(node.text));
        QString error;
        bool loaded = true;
        const auto included = m_store.load(node.text, error, loaded);
        if (!included) {
            m_error = loaded ? error
                             : failure(tpl.name, node.line, QString("unknown partial '%1': %2").arg(node.text, error));
            return false;
        }
        return nodes(*included, included->nodes, depth + 1);
    }

    TemplateStore& m_store;
    const Translator& m_translator;
    const bool m_strict;
    std::vector<Scope> m_scopes;
    QString m_out;
    QString m_error;
};

void collectPartials(const std::vector<Node>& list, QSet<QString>& partials)
{
    for (const auto& node : list) {
        if (node.kind == Kind::Partial)
            partials.insert(node.text);
        collectPartials(node.body, partials);
        collectPartials(node.otherwise, partials);
    }
}

} // namespace

struct TemplateEngine::Impl {
    Impl(Loader loader, const Translator& translatorRef, bool strictMode)
        : store(std::move(loader)), translator(translatorRef), strict(strictMode)
    {
    }

    TemplateStore store;
    const Translator& translator;
    const bool strict;
};

TemplateEngine::TemplateEngine(Loader loader, const Translator& translator, bool strict)
    : m_impl(std::make_unique<Impl>(std::move(loader), translator, strict))
{
}

TemplateEngine::~TemplateEngine() = default;

bool TemplateEngine::render(const QString& name, const QVariant& data, QString& html, QString& error)
{
    html.clear();
    error.clear();
    return Renderer(m_impl->store, m_impl->translator, m_impl->strict).render(name, data, html, error);
}

bool TemplateEngine::partialReferences(const QString& name, QStringList& partials, QString& error)
{
    partials.clear();
    error.clear();
    bool loaded = true;
    const auto parsed = m_impl->store.load(name, error, loaded);
    if (!parsed)
        return false;
    QSet<QString> names;
    collectPartials(parsed->nodes, names);
    partials = QStringList(names.cbegin(), names.cend());
    partials.sort();
    return true;
}

} // namespace report
