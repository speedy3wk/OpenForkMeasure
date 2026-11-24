#ifndef REPORT_MEASUREMENTREPORT_H
#define REPORT_MEASUREMENTREPORT_H

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

class QIODevice;

namespace report {

// Both outputs consume the same immutable JSON snapshot, never live UI state. The snapshot's
// language must be one of availableLanguages(). `missingTranslations`, when given, receives the
// source texts the language's catalog does not translate.
bool measurementReportHtml(const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                           QString &html, QString &error, QStringList *missingTranslations = nullptr);
bool writeMeasurementReportPdf(QIODevice &output, const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                         int &pageCount, QString &error, QStringList *missingTranslations = nullptr);

// English sentences of assessment reasons stored in snapshots; each is translated when rendering.
QStringList assessmentReasons();

} // namespace report

#endif
