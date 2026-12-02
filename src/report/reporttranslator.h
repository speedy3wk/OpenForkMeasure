#ifndef REPORT_REPORTTRANSLATOR_H
#define REPORT_REPORTTRANSLATOR_H

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QVariantList>

namespace report
{

// Looks up report texts in the catalogs of one language: translations/report_<language>.ts (context
// "report") and translations/profile_<language>.ts (context "profile", the built-in assessment
// profiles). The catalogs are never installed globally, so the report language is independent of the
// GUI language. English is the source language and returns the source text.
class Translator
{
public:
    explicit Translator(const QString& language);

    QString translate(const char* context, const char* sourceText) const;
    // Source texts without a translation in this language, each listed once.
    QStringList missing() const;

private:
    bool m_translated;
    QTranslator m_reportCatalog;
    QTranslator m_profileCatalog;
    mutable QStringList m_missing;
};

// SHA-256 (hex) of the compiled catalogs that Translator(language) loads, report catalog first; empty
// for English, which has none, and when a catalog cannot be read.
QByteArray catalogDigest(const QString& language);

// "en" and every language with a shipped catalog, sorted.
QStringList availableLanguages();
bool isAvailableLanguage(const QString& language);
// [{code, name}] of availableLanguages() with the native language names.
QVariantList languageChoices();

} // namespace report

#endif
