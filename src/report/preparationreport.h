#ifndef SOUNDLEVEL_PREPARATIONREPORT_H
#define SOUNDLEVEL_PREPARATIONREPORT_H

#include <QByteArray>
#include <QJsonObject>
#include <QString>

class QIODevice;

namespace soundlevel {

// Both outputs consume the same immutable JSON snapshot, never live UI state.
bool preparationReportHtml(const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                           QString &html, QString &error);
bool writePreparationPdf(QIODevice &output, const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                         int &pageCount, QString &error);

} // namespace soundlevel

#endif
