#ifndef REPORT_MEASUREMENTREPORT_H
#define REPORT_MEASUREMENTREPORT_H

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

class QIODevice;

namespace report
{

class ReportLayout;

// Both outputs consume the same immutable JSON snapshot, never live UI state. The snapshot's
// language must be one of availableLanguages(). The layout selects and orders the sections and the
// parts of a point. `missingTranslations`, when given, receives the source texts the language's catalog
// does not translate. The header of every PDF page names the section the page belongs to; `pageSections`,
// when given, receives these names, one per page.
bool measurementReportHtml(const QJsonObject& snapshot, const QByteArray& snapshotDigest, const ReportLayout& layout,
                           QString& html, QString& error, QStringList* missingTranslations = nullptr);
bool writeMeasurementReportPdf(QIODevice& output, const QJsonObject& snapshot, const QByteArray& snapshotDigest,
                               const ReportLayout& layout, int& pageCount, QString& error,
                               QStringList* missingTranslations = nullptr, QStringList* pageSections = nullptr);

// The family of the bundled report font (Roboto, resource :/fonts/Roboto). The first call registers the
// font files with the font database, once and thread-safely; every report text, header, footer and chart
// uses this family, so a report renders the same on a host without system fonts.
QString reportFontFamily();

// Reads the template `name` of the built-in template set (the engine's Loader).
bool loadReportTemplate(const QString& name, QString& source, QString& error);
// Identifies the built-in template set; it is part of the export manifest.
QString templateSetId();
// The names of all template files, sorted by file name.
QStringList templateNames();
// The page template followed by the partial of each section in default order; every other template is
// reached from these through partial includes.
QStringList sectionTemplates();
// SHA-256 (hex) over the template files concatenated in file-name order; empty when one cannot be read.
QByteArray templateSetDigest();

} // namespace report

#endif
