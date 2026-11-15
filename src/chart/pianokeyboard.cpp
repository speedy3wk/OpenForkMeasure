#include "pianokeyboard.h"

#include "chart/frequencybasedplot.h"
#include "chart/rtaplot.h"
#include "chart/variablechart.h"
#include "math/calibration.h"
#include "math/equalloudnesscontour.h"
#include "meta/metagroup.h"
#include "sourcelist.h"

#include <QDebug>
#include <QFontMetricsF>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>

namespace Chart {
namespace {

bool sharp(int note)
{
    const int pitchClass = (note % 12 + 12) % 12;
    return pitchClass == 1 || pitchClass == 3 || pitchClass == 6 ||
           pitchClass == 8 || pitchClass == 10;
}

int adjacentWhite(int note, int direction)
{
    do {
        note += direction;
    } while (sharp(note));
    return note;
}

}

PianoKeyboard::PianoKeyboard(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    // A steady tick decouples the keyboard from data-arrival jitter: a one-shot
    // timer restarted per block drifts and makes the highlight look sluggish.
    m_levelTimer.setSingleShot(false);
    m_levelTimer.setInterval(33);
    m_fadeClock.start();
    connect(&m_levelTimer, &QTimer::timeout, this, &PianoKeyboard::refreshLevels);
    connect(this, &QQuickItem::visibleChanged, this, &PianoKeyboard::scheduleSourcesRefresh);
}

VariableChart *PianoKeyboard::chart() const
{
    return m_chart;
}

void PianoKeyboard::setChart(VariableChart *chart)
{
    if (m_chart == chart)
        return;
    if (m_chart)
        disconnect(m_chart, nullptr, this, nullptr);
    m_chart = chart;
    if (m_chart) {
        connect(m_chart, &VariableChart::typeChanged, this, &PianoKeyboard::reconnectPlot);
        connect(m_chart, &VariableChart::sourcesChanged, this, &PianoKeyboard::scheduleSourcesRefresh);
        connect(m_chart, &VariableChart::keyboardPositionChanged, this, [this]() { update(); });
        connect(m_chart, &VariableChart::keyboardHarmonicsChanged, this, [this]() {
            ++m_revision;
            emit dataChanged();
            update();
        });
        connect(m_chart, &VariableChart::referencePitchChanged, this, [this]() {
            for (auto &trace : m_traces)
                trace.bands.values.clear();
            ++m_revision;
            emit dataChanged();
            scheduleLevelsRefresh();
            update();
        });
    }
    reconnectPlot();
    emit chartChanged();
}

qreal PianoKeyboard::hoverX() const
{
    return m_hoverX;
}

void PianoKeyboard::setHoverX(qreal x)
{
    if (m_hoverX == x)
        return;
    m_hoverX = x;
    emit hoverXChanged();
    update();
}

quint64 PianoKeyboard::revision() const
{
    return m_revision;
}

void PianoKeyboard::reconnectPlot()
{
    if (m_plot) {
        disconnect(m_plot, nullptr, this, nullptr);
        disconnect(m_plot->xAxis(), nullptr, this, nullptr);
        disconnect(&m_plot->palette(), nullptr, this, nullptr);
    }
    m_plot = m_chart ? qobject_cast<FrequencyBasedPlot *>(m_chart->plot()) : nullptr;
    if (m_plot && (m_plot->xLabel() != QStringLiteral("Hz") ||
                   m_plot->xAxis()->type() != AxisType::Logarithmic))
        m_plot = nullptr;
    m_spectrum = m_plot ? qobject_cast<RTAPlot *>(m_plot.data()) : nullptr;
    if (m_plot) {
        connect(m_plot, &XYPlot::xminChanged, this, [this]() {
            scheduleLevelsRefresh();
            update();
        });
        connect(m_plot, &XYPlot::xmaxChanged, this, [this]() {
            scheduleLevelsRefresh();
            update();
        });
        connect(m_plot, &XYPlot::yminChanged, this, [this]() { update(); });
        connect(m_plot, &XYPlot::ymaxChanged, this, [this]() { update(); });
        connect(m_plot, &XYPlot::sizeChanged, this, [this]() { update(); });
        connect(m_plot, &Plot::selectedChanged, this, &PianoKeyboard::scheduleSourcesRefresh);
        connect(m_plot->xAxis(), &Axis::helperValueChanged, this, [this]() { update(); });
        connect(&m_plot->palette(), &Palette::changed, this, [this]() { update(); });
        if (m_spectrum) {
            connect(m_spectrum, &RTAPlot::scaleChanged, this, [this]() {
                ++m_revision;
                emit dataChanged();
                update();
            });
        }
    }
    scheduleSourcesRefresh();
    update();
}

void PianoKeyboard::scheduleSourcesRefresh()
{
    if (m_sourcesRefreshPending)
        return;
    m_sourcesRefreshPending = true;
    QMetaObject::invokeMethod(this, [this]() {
        m_sourcesRefreshPending = false;
        rebuildSources();
    }, Qt::QueuedConnection);
}

void PianoKeyboard::rebuildSources()
{
    for (const auto &connection : m_sourceConnections)
        disconnect(connection);
    m_sourceConnections.clear();
    m_traces.clear();
    m_levelTimer.stop();

    if (isVisible() && m_plot && m_chart && m_chart->sources()) {
        QSet<SourceList *> visited;
        collectSources(m_chart->sources(), true, visited);
        scheduleLevelsRefresh();
    }
    QSet<QUuid> currentSources;
    for (const auto &trace : m_traces)
        currentSources.insert(trace.source.uuid());
    m_invalidFrequencySources.intersect(currentSources);
    ++m_revision;
    emit dataChanged();
    update();
}

void PianoKeyboard::collectSources(SourceList *list, bool active, QSet<SourceList *> &visited)
{
    if (!list || visited.contains(list))
        return;
    visited.insert(list);
    m_sourceConnections.push_back(connect(list, &SourceList::postItemAppended, this,
        [this](const Shared::Source &) { scheduleSourcesRefresh(); }));
    m_sourceConnections.push_back(connect(list, &SourceList::postItemRemoved, this,
        &PianoKeyboard::scheduleSourcesRefresh));
    m_sourceConnections.push_back(connect(list, &SourceList::postItemMoved, this,
        &PianoKeyboard::scheduleSourcesRefresh));

    for (const auto &source : list->items()) {
        if (!source)
            continue;
        m_sourceConnections.push_back(connect(source.get(), &Abstract::Source::activeChanged, this,
            &PianoKeyboard::scheduleSourcesRefresh));
        if (auto *group = dynamic_cast<Meta::Group *>(source.get())) {
            collectSources(group->sourceList(), active && source->active(), visited);
            continue;
        }
        if (!active || !source->active() || !m_plot->isSelected(source.uuid()))
            continue;
        m_sourceConnections.push_back(connect(source.get(), &Abstract::Source::readyRead, this,
            &PianoKeyboard::scheduleLevelsRefresh));
        m_sourceConnections.push_back(connect(source.get(), &Abstract::Source::colorChanged, this,
            [this]() { update(); }));
        m_sourceConnections.push_back(connect(source.get(), &Abstract::Source::nameChanged, this,
            [this]() { ++m_revision; emit dataChanged(); }));
        Trace trace;
        trace.source = source;
        m_traces.push_back(std::move(trace));
    }
}

void PianoKeyboard::scheduleLevelsRefresh()
{
    if (!isVisible() || !m_plot) {
        m_levelTimer.stop();
        return;
    }
    if (!m_levelTimer.isActive())
        m_levelTimer.start();
}

void PianoKeyboard::refreshLevels()
{
    if (!isVisible() || !m_chart || !m_plot)
        return;
    const auto low = Piano::pitch(m_plot->xAxis()->min(), m_chart->referencePitch());
    const auto high = Piano::pitch(m_plot->xAxis()->max(), m_chart->referencePitch());
    if (!low || !high || low->note > high->note) {
        qWarning("Cannot display piano levels with an invalid frequency axis.");
        return;
    }
    for (auto &trace : m_traces) {
        {
            std::lock_guard<Abstract::Data> guard(*trace.source);
            trace.bands = Piano::collect(*trace.source, m_chart->referencePitch(),
                                         low->note - 2, high->note + 2);
        }
        if (!trace.bands.validFrequencyAxis) {
            if (!m_invalidFrequencySources.contains(trace.source.uuid()))
                qWarning() << "Cannot display piano levels for an invalid frequency axis:" << trace.source->name();
            m_invalidFrequencySources.insert(trace.source.uuid());
        } else {
            m_invalidFrequencySources.remove(trace.source.uuid());
        }
    }
    ++m_revision;
    updateLoudestNotes();
    updateHarmonics();
    updateHighlightFade();
    emit dataChanged();
    update();
}

const Piano::Band *PianoKeyboard::bandFor(const Trace &trace, int note) const
{
    const auto index = static_cast<qint64>(note) - trace.bands.firstNote;
    if (!trace.bands.validFrequencyAxis || index < 0 ||
        index >= static_cast<qint64>(trace.bands.values.size()))
        return nullptr;
    return &trace.bands.values[static_cast<std::size_t>(index)];
}

void PianoKeyboard::updateLoudestNotes()
{
    for (auto &trace : m_traces) {
        int loudestNote = 0;
        double loudestLevel = -std::numeric_limits<double>::infinity();
        double currentLevel = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < trace.bands.values.size(); ++i) {
            const auto &band = trace.bands.values[i];
            if (!band.bins || !band.meanAvailable)
                continue;
            const int note = trace.bands.firstNote + static_cast<int>(i);
            const double level = displayLevel(band.meanSquared, note);
            if (!std::isfinite(level))
                continue;
            if (level > loudestLevel) {
                loudestLevel = level;
                loudestNote = note;
            }
            if (note == trace.loudestNote)
                currentLevel = level;
        }
        if (!std::isfinite(loudestLevel)) {
            trace.loudestNote = 0;
            trace.loudestLevel = std::numeric_limits<double>::quiet_NaN();
            continue;
        }
        // Hysteresis against the *current* level of the highlighted note, not
        // against a stored one: the highlight follows real changes at once but
        // does not flicker between neighbours that are within 1 dB.
        if (std::isfinite(currentLevel) && loudestNote != trace.loudestNote &&
            currentLevel >= loudestLevel - 1.0)
            continue;
        trace.loudestNote = loudestNote;
        trace.loudestLevel = loudestLevel;
    }
}

void PianoKeyboard::updateHarmonics()
{
    // The spectrum shows peaks, but not which of them belong to the series of
    // the note being played. Marking the harmonics on the keys they land on
    // makes that relationship visible, which neither the keys nor the plot can
    // show on their own.
    constexpr int harmonicCount = 8;
    constexpr double searchCents = 60.0;
    for (auto &trace : m_traces) {
        trace.harmonics.clear();
        if (!std::isfinite(trace.loudestLevel) || !trace.bands.validFrequencyAxis)
            continue;
        const double fundamental = Piano::frequency(trace.loudestNote, m_chart->referencePitch());
        if (!std::isfinite(fundamental) || fundamental <= 0)
            continue;
        std::lock_guard<Abstract::Data> guard(*trace.source);
        const unsigned int size = trace.source->frequencyDomainSize();
        if (!size)
            continue;
        std::vector<double> levels;
        levels.reserve(harmonicCount);
        for (int harmonic = 1; harmonic <= harmonicCount; ++harmonic) {
            const double target = fundamental * harmonic;
            const double lowEdge = target * std::exp2(-searchCents / 1200.0);
            const double highEdge = target * std::exp2(searchCents / 1200.0);
            double loudest = -std::numeric_limits<double>::infinity();
            for (unsigned int i = 0; i < size; ++i) {
                const double frequency = trace.source->frequency(i);
                if (!std::isfinite(frequency) || frequency < lowEdge || frequency > highEdge)
                    continue;
                const double power = trace.source->meanSquared(i);
                if (!std::isfinite(power) || power <= 0)
                    continue;
                loudest = std::max(loudest, 10.0 * std::log10(power));
            }
            levels.push_back(loudest);
        }
        const double reference = levels.front();
        if (!std::isfinite(reference))
            continue;
        for (int harmonic = 1; harmonic <= harmonicCount; ++harmonic) {
            const double level = levels[static_cast<std::size_t>(harmonic - 1)];
            if (!std::isfinite(level))
                continue;
            const auto pitch = Piano::pitch(fundamental * harmonic, m_chart->referencePitch());
            if (!pitch)
                continue;
            trace.harmonics.emplace_back(pitch->note, level - reference);
        }
    }
}

void PianoKeyboard::updateHighlightFade()
{
    // A short ease keeps the highlight from snapping between keys. The fade
    // runs on wall-clock time, so it looks the same at any refresh rate.
    constexpr double fadeSeconds = 0.25;
    const double elapsed = m_fadeClock.isValid() ? m_fadeClock.restart() / 1000.0 : 0.0;
    const double step = elapsed > 0 ? std::min(1.0, elapsed / fadeSeconds) : 0.0;
    for (auto &trace : m_traces) {
        if (!std::isfinite(trace.loudestLevel)) {
            trace.fade = std::max(0.0, trace.fade - step);
            continue;
        }
        if (trace.loudestNote != trace.shownNote) {
            // Fade the old key out first, then bring the new one in.
            trace.fade -= step;
            if (trace.fade <= 0.0) {
                trace.fade = 0.0;
                trace.shownNote = trace.loudestNote;
            }
        } else {
            trace.fade = std::min(1.0, trace.fade + step);
        }
    }
}

namespace {

// The Spectrum chart is the only one with a selectable scale. Every other
// frequency plot shows raw FFT power, which is dBFS.
RTAPlot::Scale levelScaleOf(const RTAPlot *spectrum)
{
    return spectrum ? spectrum->scale() : RTAPlot::DBfs;
}

}

double PianoKeyboard::displayLevel(double power, int note) const
{
    if (!m_plot || !std::isfinite(power) || power < 0)
        return std::numeric_limits<double>::quiet_NaN();
    if (power == 0)
        return -std::numeric_limits<double>::infinity();
    double level = 10.0 * std::log10(power);
    if (levelScaleOf(m_spectrum) != RTAPlot::DBfs)
        level += math::Calibration::splOffsetDb;
    if (levelScaleOf(m_spectrum) == RTAPlot::Phon) {
        Math::EqualLoudnessContour contour;
        level = contour.phone(Piano::frequency(note, m_chart->referencePitch()), level);
    }
    return level;
}

QString PianoKeyboard::formatLevel(double power, bool available, int note) const
{
    if (!available)
        return tr("unavailable");
    const double level = displayLevel(power, note);
    if (std::isnan(level) || (std::isinf(level) && level > 0))
        return tr("unavailable");
    const auto scale = levelScaleOf(m_spectrum);
    const QString unit = scale == RTAPlot::DBfs ? QStringLiteral("dBFS") :
                         scale == RTAPlot::SPL ? QStringLiteral("dB SPL") :
                         QStringLiteral("phon");
    return (std::isinf(level) ? QStringLiteral("-inf") : QString::number(level, 'f', 1)) + ' ' + unit;
}

QString PianoKeyboard::descriptionAt(qreal x) const
{
    if (!m_chart || !m_plot || x < m_plot->v2x(m_plot->xAxis()->min()) ||
        x > m_plot->v2x(m_plot->xAxis()->max()))
        return {};
    const double frequency = m_plot->x2v(x);
    const auto pitch = Piano::pitch(frequency, m_chart->referencePitch());
    if (!pitch)
        return {};
    QStringList lines{tr("%1 (%2 Hz)").arg(Piano::label(frequency, m_chart->referencePitch()))
                          .arg(frequency, 0, 'f', 2)};
    if (m_plot) {
        for (const auto &trace : m_traces) {
            const auto *band = bandFor(trace, pitch->note);
            if (!trace.bands.validFrequencyAxis) {
                lines.append(tr("%1: invalid frequency data").arg(trace.source->name()));
            } else if (band && !band->bins) {
                lines.append(tr("%1: no FFT bins in this note").arg(trace.source->name()));
            } else {
                lines.append(tr("%1: RMS %2, bin peak %3")
                    .arg(trace.source->name(),
                         formatLevel(band ? band->meanSquared : 0, band && band->meanAvailable, pitch->note),
                         formatLevel(band ? band->peakSquared : 0, band && band->peakAvailable, pitch->note)));
            }
        }
    }
    return lines.join('\n');
}

void PianoKeyboard::setKeyColors(const QColor &whiteKey, const QColor &blackKey,
                                 const QColor &keyBorder, const QColor &keyLabel)
{
    if (m_whiteKey == whiteKey && m_blackKey == blackKey &&
        m_keyBorder == keyBorder && m_keyLabel == keyLabel)
        return;
    m_whiteKey = whiteKey;
    m_blackKey = blackKey;
    m_keyBorder = keyBorder;
    m_keyLabel = keyLabel;
    update();
}

void PianoKeyboard::setKeyLabelFontSize(int pixelSize)
{
    if (m_keyLabelFontSize == pixelSize)
        return;
    m_keyLabelFontSize = pixelSize;
    update();
}

void PianoKeyboard::paint(QPainter *painter)
{
    if (!painter || !m_chart || !m_plot || width() <= 60 || height() <= 0)
        return;
    const double reference = m_chart->referencePitch();
    const auto low = Piano::pitch(m_plot->xAxis()->min(), reference);
    const auto high = Piano::pitch(m_plot->xAxis()->max(), reference);
    if (!low || !high || low->note > high->note)
        return;

    const qreal left = m_plot->v2x(m_plot->xAxis()->min());
    const qreal right = m_plot->v2x(m_plot->xAxis()->max());
    if (right <= left)
        return;
    const qreal keyHeight = height();
    const qreal keyY = 0;

    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(boundingRect(), m_plot->palette().backgroundColor());
    painter->setClipRect(QRectF(left, 0, right - left, height()));
    const double cursorFrequency = m_hoverX >= left && m_hoverX <= right ?
        m_plot->x2v(m_hoverX) : m_plot->xAxis()->helperValue();
    const auto cursor = Piano::pitch(cursorFrequency, reference);
    const QColor whiteKey = m_whiteKey;
    const QColor blackKey = m_blackKey;
    const QColor keyBorder = m_keyBorder;
    QColor highlight = m_plot->palette().cursorLineColor();
    highlight.setAlpha(100);
    // Each trace highlights its own loudest note in its own colour, using the
    // same transparency as the cursor highlight.
    const auto traceColor = [this](const Trace &trace, int alpha) {
        QColor color = trace.source->color();
        if (!color.isValid())
            color = m_plot->palette().cursorLineColor();
        color.setAlpha(alpha);
        return color;
    };
    // Harmonics fade out with their order, so the fundamental reads as the
    // strongest and the series is visible without a second colour.
    const auto harmonicAlpha = [&highlight](int order) {
        const int alpha = highlight.alpha() - (order - 1) * 9;
        return std::clamp(alpha, 22, highlight.alpha());
    };
    const auto xFor = [this, reference](double note) {
        return m_plot->v2x(reference * std::exp2((note - 69.0) / 12.0));
    };

    // Keys and their highlights share one overlay painter so a highlight
    // covers exactly the key it belongs to, with the same transparency as the
    // cursor highlight.
    const auto paintOverlay = [this, painter, &cursor, &highlight,
                               &traceColor, &harmonicAlpha](int note, const QRectF &key) {
        if (m_plot && m_chart->keyboardHighlight()) {
            for (const auto &trace : m_traces) {
                if (trace.fade <= 0.0 || trace.shownNote != note)
                    continue;
                const int alpha = static_cast<int>(std::lround(highlight.alpha() * trace.fade));
                if (alpha > 0)
                    painter->fillRect(key, traceColor(trace, alpha));
            }
        }
        if (m_plot && m_chart->keyboardHarmonics()) {
            for (const auto &trace : m_traces) {
                if (trace.fade <= 0.0)
                    continue;
                for (std::size_t h = 0; h < trace.harmonics.size(); ++h) {
                    const auto &[harmonicNote, level] = trace.harmonics[h];
                    if (harmonicNote != note || level < -36.0)
                        continue;
                    const int alpha = static_cast<int>(
                        std::lround(harmonicAlpha(static_cast<int>(h) + 1) * trace.fade));
                    if (alpha > 0)
                        painter->fillRect(key, traceColor(trace, alpha));
                }
            }
        }
        if (cursor && cursor->note == note)
            painter->fillRect(key, highlight);
    };

    // Fill, overlay and border all use the same rect, so a highlight covers
    // exactly the key it belongs to. The border is drawn last and stays on top.
    painter->setPen(Qt::NoPen);
    for (int note = low->note - 3; note <= high->note + 3; ++note) {
        if (sharp(note))
            continue;
        const qreal center = xFor(note);
        const qreal begin = (xFor(adjacentWhite(note, -1)) + center) / 2;
        const qreal end = (center + xFor(adjacentWhite(note, 1))) / 2;
        const QRectF key(begin, keyY, end - begin, keyHeight);
        painter->fillRect(key, whiteKey);
        paintOverlay(note, key);
    }

    painter->setPen(QPen(keyBorder, 1));
    painter->setBrush(Qt::NoBrush);
    for (int note = low->note - 3; note <= high->note + 3; ++note) {
        if (sharp(note))
            continue;
        const qreal center = xFor(note);
        const qreal begin = (xFor(adjacentWhite(note, -1)) + center) / 2;
        const qreal end = (center + xFor(adjacentWhite(note, 1))) / 2;
        painter->drawRect(QRectF(begin, keyY, end - begin, keyHeight));
    }

    painter->setPen(Qt::NoPen);
    for (int note = low->note - 3; note <= high->note + 3; ++note) {
        if (!sharp(note))
            continue;
        const qreal center = xFor(note);
        const qreal keyWidth = std::max<qreal>(1, (xFor(note + 0.5) - xFor(note - 0.5)) * 0.75);
        const QRectF key(center - keyWidth / 2, keyY, keyWidth, keyHeight * 0.62);
        painter->fillRect(key, blackKey);
        // One pixel of the key stays visible around the highlight, matching
        // the border the white keys keep.
        paintOverlay(note, key.adjusted(1, 1, -1, -1));
    }

    QFont labelFont = painter->font();
    if (m_keyLabelFontSize > 0)
        labelFont.setPixelSize(m_keyLabelFontSize);
    painter->setFont(labelFont);
    painter->setPen(m_keyLabel);
    const QFontMetricsF labelMetrics(labelFont);
    // The label box follows the font so a theme change cannot clip the text.
    const qreal labelHeight = std::ceil(labelMetrics.height());
    const qreal labelInset = 1;
    qreal lastLabelRight = left - 1;
    for (int note = low->note - 3; note <= high->note + 3; ++note) {
        if ((note % 12 + 12) % 12 != 0 || keyHeight < labelHeight + 3)
            continue;
        const auto text = Piano::name(note);
        const qreal textWidth = labelMetrics.horizontalAdvance(text) + 4;
        // Anchor the label to the left edge of the C key. Centring it on the
        // key spills the text over the previous octave once the key is
        // narrower than the label, which reads as the label being misplaced.
        const qreal begin = (xFor(adjacentWhite(note, -1)) + xFor(note)) / 2;
        const QRectF label(begin + labelInset, keyY + keyHeight - labelHeight - labelInset,
                           textWidth, labelHeight);
        if (label.left() >= left && label.right() <= right && label.left() > lastLabelRight) {
            painter->drawText(label, Qt::AlignLeft | Qt::AlignVCenter, text);
            lastLabelRight = label.right();
        }
    }

    if (cursor && std::isfinite(cursorFrequency) &&
        cursorFrequency >= m_plot->xAxis()->min() && cursorFrequency <= m_plot->xAxis()->max()) {
        painter->setPen(QPen(m_plot->palette().cursorLineColor(), 1));
        const qreal x = m_plot->v2x(cursorFrequency);
        painter->drawLine(QPointF(x, 0), QPointF(x, height()));
    }
}

}
