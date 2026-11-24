#include "reporttranslator.h"

#include <QDir>
#include <QLocale>
#include <QVariantMap>

namespace report {
namespace {

constexpr auto SourceLanguage = "en";
constexpr auto CatalogDirectory = ":/i18n";

QString catalogName(const QString &language)
{
    return "report_" + language + ".qm";
}

QString nativeName(const QString &language)
{
    const QLocale locale(language);
    // Without a territory, the world locale names the language itself ("English", not "American English").
    return language.contains('_') ? locale.nativeLanguageName() :
        QLocale(locale.language(), QLocale::World).nativeLanguageName();
}

} // namespace

Translator::Translator(const QString &language)
    : m_translated(language != SourceLanguage)
{
    if (m_translated && !m_catalog.load(QDir(CatalogDirectory).filePath(catalogName(language))))
        qWarning("Cannot load the report catalog for language '%s'.", qPrintable(language));
}

QString Translator::translate(const char *context, const char *sourceText) const
{
    if (!m_translated)
        return QString::fromUtf8(sourceText);
    const auto translation = m_catalog.translate(context, sourceText);
    if (!translation.isEmpty())
        return translation;
    const auto source = QString::fromUtf8(sourceText);
    if (!m_missing.contains(source))
        m_missing.append(source);
    return source;
}

QStringList Translator::missing() const
{
    return m_missing;
}

QStringList availableLanguages()
{
    QStringList languages{SourceLanguage};
    const QString prefix = "report_", suffix = ".qm";
    for (const auto &name : QDir(CatalogDirectory).entryList({prefix + "*" + suffix}))
        languages.append(name.mid(prefix.size(), name.size() - prefix.size() - suffix.size()));
    languages.removeDuplicates();
    languages.sort();
    return languages;
}

bool isAvailableLanguage(const QString &language)
{
    return availableLanguages().contains(language);
}

QVariantList languageChoices()
{
    QVariantList choices;
    for (const auto &language : availableLanguages())
        choices.append(QVariantMap{{"code", language}, {"name", nativeName(language)}});
    return choices;
}

} // namespace report
