#ifndef CHART_PIANOKEYBOARD_H
#define CHART_PIANOKEYBOARD_H

#include <QtQml/qqmlregistration.h>
#include "chart/pianonotes.h"
#include "shared/source_shared.h"

#include <QPointer>
#include <QQuickPaintedItem>
#include <QSet>
#include <QTimer>
#include <vector>

class SourceList;

Q_MOC_INCLUDE("chart/variablechart.h")

namespace Chart {

class FrequencyBasedPlot;
class RTAPlot;
class VariableChart;

class PianoKeyboard : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(Chart::VariableChart *chart READ chart WRITE setChart NOTIFY chartChanged)
    Q_PROPERTY(qreal hoverX READ hoverX WRITE setHoverX NOTIFY hoverXChanged)
    Q_PROPERTY(quint64 revision READ revision NOTIFY dataChanged)

public:
    explicit PianoKeyboard(QQuickItem *parent = nullptr);

    VariableChart *chart() const;
    void setChart(VariableChart *chart);
    qreal hoverX() const;
    void setHoverX(qreal x);
    quint64 revision() const;
    Q_INVOKABLE QString descriptionAt(qreal x) const;
    Q_INVOKABLE void setKeyColors(const QColor &whiteKey, const QColor &blackKey,
                                  const QColor &keyBorder, const QColor &keyLabel);

    void paint(QPainter *painter) override;

signals:
    void chartChanged();
    void hoverXChanged();
    void dataChanged();

private:
    struct Trace {
        Shared::Source source;
        Piano::Bands bands;
    };

    void reconnectPlot();
    void scheduleSourcesRefresh();
    void rebuildSources();
    void collectSources(SourceList *list, bool active, QSet<SourceList *> &visited);
    void scheduleLevelsRefresh();
    void refreshLevels();
    double displayLevel(double power, int note) const;
    QString formatLevel(double power, bool available, int note) const;
    const Piano::Band *bandFor(const Trace &trace, int note) const;

    QPointer<VariableChart> m_chart;
    QPointer<FrequencyBasedPlot> m_plot;
    QPointer<RTAPlot> m_spectrum;
    std::vector<QMetaObject::Connection> m_sourceConnections;
    std::vector<Trace> m_traces;
    QSet<QUuid> m_invalidFrequencySources;
    QTimer m_levelTimer;
    bool m_sourcesRefreshPending = false;
    qreal m_hoverX = -1;
    quint64 m_revision = 0;
    QColor m_whiteKey = QColor("#f2f3f4");
    QColor m_blackKey = QColor("#252a31");
    QColor m_keyBorder = QColor("#8d949e");
    QColor m_keyLabel = QColor("#30343a");
};

}

#endif // CHART_PIANOKEYBOARD_H
