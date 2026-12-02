#include "reporttranslator.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QVariantMap>

namespace report
{
namespace
{

constexpr auto SourceLanguage = "en";
constexpr auto CatalogDirectory = ":/i18n";

QString catalogPath(const char* kind, const QString& language)
{
    return QDir(CatalogDirectory).filePath(QString::fromLatin1(kind) + "_" + language + ".qm");
}

QString nativeName(const QString& language)
{
    const QLocale locale(language);
    // Without a territory, the world locale names the language itself ("English", not "American English").
    return language.contains('_') ? locale.nativeLanguageName()
                                  : QLocale(locale.language(), QLocale::World).nativeLanguageName();
}

} // namespace

Translator::Translator(const QString& language) : m_translated(language != SourceLanguage)
{
    if (!m_translated)
        return;
    if (!m_reportCatalog.load(catalogPath("report", language)))
        qWarning("Cannot load the report catalog for language '%s'.", qPrintable(language));
    if (!m_profileCatalog.load(catalogPath("profile", language)))
        qWarning("Cannot load the profile catalog for language '%s'.", qPrintable(language));
}

QString Translator::translate(const char* context, const char* sourceText) const
{
    if (!m_translated)
        return QString::fromUtf8(sourceText);
    auto translation = m_reportCatalog.translate(context, sourceText);
    if (translation.isEmpty())
        translation = m_profileCatalog.translate(context, sourceText);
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

QByteArray catalogDigest(const QString& language)
{
    if (language == SourceLanguage)
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const char* kind : {"report", "profile"}) {
        QFile file(catalogPath(kind, language));
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
            return {};
    }
    return hash.result().toHex();
}

QStringList availableLanguages()
{
    QStringList languages{SourceLanguage};
    const QString prefix = "report_", suffix = ".qm";
    for (const auto& name : QDir(CatalogDirectory).entryList({prefix + "*" + suffix}))
        languages.append(name.mid(prefix.size(), name.size() - prefix.size() - suffix.size()));
    languages.removeDuplicates();
    languages.sort();
    return languages;
}

bool isAvailableLanguage(const QString& language)
{
    return availableLanguages().contains(language);
}

QVariantList languageChoices()
{
    QVariantList choices;
    for (const auto& language : availableLanguages())
        choices.append(QVariantMap{{"code", language}, {"name", nativeName(language)}});
    return choices;
}

} // namespace report
