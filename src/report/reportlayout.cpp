#include "reportlayout.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSet>
#include <cmath>

namespace report
{
namespace
{

constexpr auto DefaultId = "default";
constexpr auto BuiltInResource = ":/measurement/report/layouts/default.json";
// Order of the sections of the default report; the page shows the enabled sections in layout order.
constexpr const char* const SectionIdList[] = {"metadata", "summary", "points",   "events",
                                               "annex",    "profile", "integrity"};
constexpr const char* const RequiredSectionIdList[] = {"metadata", "summary", "integrity"};
constexpr const char* const PointPartList[] = {"chain",   "checks",  "results",  "inputGain",
                                               "quality", "history", "clipping", "clock"};
constexpr auto RequiredPointPart = "results";
constexpr int MaxNameLength = 200;

QStringList toList(const char* const* begin, const char* const* end)
{
    QStringList list;
    for (auto it = begin; it != end; ++it)
        list.append(QString::fromLatin1(*it));
    return list;
}

bool fail(QString& error, const QString& message)
{
    error = message;
    return false;
}

bool checkKeys(const QJsonObject& object, const QStringList& allowed, const QString& where, QString& error)
{
    for (const auto& key : object.keys()) {
        if (!allowed.contains(key))
            return fail(error, QString("Unknown key \"%1\" in %2.").arg(key, where));
    }
    return true;
}

bool parseSections(const QJsonValue& value, QVector<ReportLayout::Section>& sections, QString& error)
{
    if (!value.isArray() || value.toArray().isEmpty())
        return fail(error, "Report layout sections must be a non-empty list.");
    const auto known = ReportLayout::sectionIds();
    QSet<QString> seen;
    int position = 0;
    for (const auto& entry : value.toArray()) {
        ++position;
        if (!entry.isObject())
            return fail(error, QString("Section #%1 must be an object.").arg(position));
        const auto object = entry.toObject();
        if (!object.contains("id"))
            return fail(error, QString("Section #%1 has no id.").arg(position));
        if (!object.value("id").isString())
            return fail(error, QString("The id of section #%1 must be text.").arg(position));
        const auto id = object.value("id").toString();
        if (!known.contains(id))
            return fail(error, QString("Unknown section \"%1\".").arg(id));
        if (seen.contains(id))
            return fail(error, QString("Duplicate section \"%1\".").arg(id));
        if (!checkKeys(object, {"id", "enabled"}, QString("section \"%1\"").arg(id), error))
            return false;
        if (object.contains("enabled") && !object.value("enabled").isBool())
            return fail(error, QString("Section \"%1\": enabled must be true or false.").arg(id));
        seen.insert(id);
        sections.append({id, object.value("enabled").toBool(true)});
    }
    for (const auto& id : ReportLayout::requiredSectionIds()) {
        if (!seen.contains(id))
            return fail(error, QString("Required section \"%1\" is missing.").arg(id));
        for (const auto& section : std::as_const(sections)) {
            if (section.id == id && !section.enabled)
                return fail(error, QString("Required section \"%1\" cannot be disabled.").arg(id));
        }
    }
    return true;
}

bool parsePointParts(const QJsonValue& value, QMap<QString, bool>& parts, QString& error)
{
    for (const auto& part : ReportLayout::pointParts())
        parts.insert(part, true);
    if (value.isUndefined())
        return true;
    if (!value.isObject())
        return fail(error, "Report layout point options must be an object.");
    const auto object = value.toObject();
    for (const auto& key : object.keys()) {
        if (!parts.contains(key))
            return fail(error, QString("Unknown point part \"%1\".").arg(key));
        if (!object.value(key).isBool())
            return fail(error, QString("Point part \"%1\" must be true or false.").arg(key));
        parts[key] = object.value(key).toBool();
    }
    if (!parts.value(RequiredPointPart))
        return fail(error, QString("Point part \"%1\" is required and cannot be disabled.").arg(RequiredPointPart));
    return true;
}

bool parseHistorySeconds(const QJsonValue& value, int& seconds, QString& error)
{
    seconds = ReportLayout::DefaultHistorySeconds;
    if (value.isUndefined())
        return true;
    const double number = value.toDouble(-1);
    if (!value.isDouble() || number != std::floor(number) ||
        (number != 0 && (number < 10 || number > ReportLayout::MaximumHistorySeconds)))
        return fail(error, QString("historySeconds must be 0 (automatic) or a whole number of 10-%1 seconds.")
                               .arg(ReportLayout::MaximumHistorySeconds));
    seconds = int(number);
    return true;
}

bool parseOptions(const QJsonValue& value, QMap<QString, bool>& parts, int& historySeconds, bool& signature,
                  QString& error)
{
    signature = true;
    if (value.isUndefined())
        return parsePointParts(QJsonValue::Undefined, parts, error) &&
               parseHistorySeconds(QJsonValue::Undefined, historySeconds, error);
    if (!value.isObject())
        return fail(error, "Report layout options must be an object.");
    const auto options = value.toObject();
    if (!checkKeys(options, {"points", "historySeconds", "signature"}, "the report layout options", error))
        return false;
    if (options.contains("signature")) {
        if (!options.value("signature").isBool())
            return fail(error, "The report layout option signature must be true or false.");
        signature = options.value("signature").toBool();
    }
    return parsePointParts(options.value("points"), parts, error) &&
           parseHistorySeconds(options.value("historySeconds"), historySeconds, error);
}

} // namespace

QString ReportLayout::defaultId()
{
    return QString::fromLatin1(DefaultId);
}

bool ReportLayout::sectionEnabled(const QString& id) const
{
    for (const auto& section : m_sections) {
        if (section.id == id)
            return section.enabled;
    }
    return false;
}

QStringList ReportLayout::sectionIds()
{
    return toList(std::begin(SectionIdList), std::end(SectionIdList));
}

QStringList ReportLayout::requiredSectionIds()
{
    return toList(std::begin(RequiredSectionIdList), std::end(RequiredSectionIdList));
}

QStringList ReportLayout::pointParts()
{
    return toList(std::begin(PointPartList), std::end(PointPartList));
}

bool ReportLayout::builtIn(ReportLayout& layout, QString& error)
{
    QFile file(BuiltInResource);
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, QString("Cannot load the built-in report layout: %1").arg(file.errorString()));
    if (!parse(file.readAll(), layout, error))
        return false;
    if (layout.id() != defaultId())
        return fail(error, "The built-in report layout must have the id \"default\".");
    return true;
}

bool ReportLayout::parse(const QByteArray& json, ReportLayout& layout, QString& error)
{
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError)
        return fail(error, QString("The report layout is not valid JSON: %1 (offset %2).")
                               .arg(parseError.errorString())
                               .arg(parseError.offset));
    if (!document.isObject())
        return fail(error, "The report layout must be a JSON object.");
    return fromJson(document.object(), layout, error);
}

bool ReportLayout::fromJson(const QJsonObject& object, ReportLayout& layout, QString& error)
{
    error.clear();
    layout = {};
    if (!checkKeys(object, {"schema", "id", "name", "sections", "options"}, "the report layout", error))
        return false;
    const auto schema = object.value("schema");
    if (!schema.isDouble() || schema.toDouble() != Schema)
        return fail(error, QString("The report layout schema must be %1.").arg(Schema));
    static const QRegularExpression idPattern("^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$");
    const auto id = object.value("id");
    if (!id.isString() || !idPattern.match(id.toString()).hasMatch())
        return fail(error, "The report layout id must be 1-64 characters: letters, digits, '.', '_' or '-'.");
    const auto name = object.value("name").toString().trimmed();
    if (!object.value("name").isString() || name.isEmpty() || name.size() > MaxNameLength)
        return fail(error, QString("The report layout name must be 1-%1 characters.").arg(MaxNameLength));
    ReportLayout parsed;
    parsed.m_id = id.toString();
    parsed.m_name = name;
    if (!parseSections(object.value("sections"), parsed.m_sections, error) ||
        !parseOptions(object.value("options"), parsed.m_pointParts, parsed.m_historySeconds, parsed.m_signature, error))
        return false;
    layout = parsed;
    return true;
}

QJsonObject ReportLayout::toJson() const
{
    QJsonArray sections;
    for (const auto& section : m_sections)
        sections.append(QJsonObject{{"id", section.id}, {"enabled", section.enabled}});
    QJsonObject parts;
    for (auto it = m_pointParts.cbegin(); it != m_pointParts.cend(); ++it)
        parts.insert(it.key(), it.value());
    return {
        {"schema", Schema},
        {"id", m_id},
        {"name", m_name},
        {"sections", sections},
        {"options", QJsonObject{{"points", parts}, {"historySeconds", m_historySeconds}, {"signature", m_signature}}}};
}

QByteArray ReportLayout::canonicalJson() const
{
    return QJsonDocument(toJson()).toJson(QJsonDocument::Compact);
}

QByteArray ReportLayout::sha256() const
{
    return QCryptographicHash::hash(canonicalJson(), QCryptographicHash::Sha256).toHex();
}

} // namespace report
