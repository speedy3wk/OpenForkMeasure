#ifndef CHART_PIANOKEYBOARD_H
#define CHART_PIANOKEYBOARD_H

#include <QtQml/qqmlregistration.h>
#include "chart/pianonotes.h"
#include "shared/source_shared.h"

#include <QPointer>
#include <QQuickPaintedItem>
#include <QSet>
#include <QElapsedTimer>
#include <QTimer>
#include <limits>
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
    Q_INVOKABLE void setKeyLabelFontSize(int pixelSize);

    void paint(QPainter *painter) override;

signals:
    void chartChanged();
    void hoverXChanged();
    void dataChanged();

private:
    struct Trace {
        Shared::Source source;
        Piano::Bands bands;
        // Loudest note of this trace, highlighted in the trace colour.
        int loudestNote = 0;
        double loudestLevel = std::numeric_limits<double>::quiet_NaN();
        // Harmonics of the loudest note as (note, level relative to the
        // fundamental). They are marked on the keys they land on.
        std::vector<std::pair<int, double>> harmonics;
        // Fade state of the loudest-note highlight, so it eases in and out
        // instead of snapping between keys.
        int shownNote = 0;
        double fade = 0.0;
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
    // Per-trace loudest note, with hysteresis so the highlight does not flicker
    // between neighbouring notes.
    void updateLoudestNotes();
    // Measures how much of each harmonic of the loudest note is present.
    void updateHarmonics();
    // Advances the highlight fade towards the current loudest note.
    void updateHighlightFade();

    QPointer<VariableChart> m_chart;
    QPointer<FrequencyBasedPlot> m_plot;
    QPointer<RTAPlot> m_spectrum;
    std::vector<QMetaObject::Connection> m_sourceConnections;
    std::vector<Trace> m_traces;
    QSet<QUuid> m_invalidFrequencySources;
    QTimer m_levelTimer;
    QElapsedTimer m_fadeClock;
    bool m_sourcesRefreshPending = false;
    qreal m_hoverX = -1;
    quint64 m_revision = 0;
    QColor m_whiteKey = QColor("#f2f3f4");
    QColor m_blackKey = QColor("#252a31");
    QColor m_keyBorder = QColor("#8d949e");
    QColor m_keyLabel = QColor("#30343a");
    int m_keyLabelFontSize = 0;
};

}

#endif // CHART_PIANOKEYBOARD_H
