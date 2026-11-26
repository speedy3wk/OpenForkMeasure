#ifndef REPORT_REPORTLAYOUT_H
#define REPORT_REPORTLAYOUT_H

#include <QByteArray>
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

namespace report {

// The order, visibility and parts of a report, as data (JSON, schema 1). The renderer reads it; it never
// changes the snapshot. All parsing, validation, defaults and the canonical form live here.
class ReportLayout
{
public:
    struct Section
    {
        QString id;
        bool enabled = true;
    };

    static constexpr int Schema = 1;
    // The id of the built-in layout (resource layouts/default.json).
    static QString defaultId();
    // Every section of the report in default order; the only list of sections.
    static QStringList sectionIds();
    // Sections a layout must list and enable.
    static QStringList requiredSectionIds();
    // The parts of a point (options.points); `results` cannot be disabled.
    static QStringList pointParts();

    static bool builtIn(ReportLayout &layout, QString &error);
    static bool fromJson(const QJsonObject &object, ReportLayout &layout, QString &error);
    static bool parse(const QByteArray &json, ReportLayout &layout, QString &error);

    bool isValid() const { return !m_id.isEmpty(); }
    QString id() const { return m_id; }
    QString name() const { return m_name; }
    const QVector<Section> &sections() const { return m_sections; }
    bool sectionEnabled(const QString &id) const;
    bool pointPartEnabled(const QString &part) const { return m_pointParts.value(part, false); }
    // Preferred length of a level-history bin in seconds; 0 lets the archive choose. The history of a long
    // recording is never longer than about 720 bins.
    int historySeconds() const { return m_historySeconds; }
    // Whether the report ends with a line for place, date and signature.
    bool signature() const { return m_signature; }
    static constexpr int DefaultHistorySeconds = 10;
    static constexpr int MaximumHistorySeconds = 3600;

    // All defaults written out; keys are sorted, so equal layouts have equal bytes.
    QJsonObject toJson() const;
    QByteArray canonicalJson() const;
    // SHA-256 (hex) of canonicalJson().
    QByteArray sha256() const;

private:
    QString m_id;
    QString m_name;
    QVector<Section> m_sections;
    QMap<QString, bool> m_pointParts;
    int m_historySeconds = DefaultHistorySeconds;
    bool m_signature = true;
};

} // namespace report

#endif
