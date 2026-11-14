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
    m_levelTimer.setSingleShot(true);
    m_levelTimer.setInterval(33);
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

    if (isVisible() && m_spectrum && m_chart && m_chart->sources()) {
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
        m_traces.push_back({source, {}});
    }
}

void PianoKeyboard::scheduleLevelsRefresh()
{
    if (isVisible() && m_spectrum && !m_levelTimer.isActive())
        m_levelTimer.start();
}

void PianoKeyboard::refreshLevels()
{
    if (!isVisible() || !m_chart || !m_plot || !m_spectrum)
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

double PianoKeyboard::displayLevel(double power, int note) const
{
    if (!m_spectrum || !std::isfinite(power) || power < 0)
        return std::numeric_limits<double>::quiet_NaN();
    if (power == 0)
        return -std::numeric_limits<double>::infinity();
    double level = 10.0 * std::log10(power);
    if (m_spectrum->scale() != RTAPlot::DBfs)
        level += math::Calibration::splOffsetDb;
    if (m_spectrum->scale() == RTAPlot::Phon) {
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
    const QString unit = m_spectrum->scale() == RTAPlot::DBfs ? QStringLiteral("dBFS") :
                         m_spectrum->scale() == RTAPlot::SPL ? QStringLiteral("dB SPL") :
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
    if (m_spectrum) {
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
    const bool above = m_chart->keyboardPosition() == VariableChart::KeyboardAbove;
    const qreal meterHeight = m_spectrum ? std::min<qreal>(23, height() * 0.4) : 0;
    const qreal keyHeight = height() - meterHeight;
    const qreal keyY = above ? 0 : meterHeight;
    const qreal meterY = above ? keyHeight : 0;

    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(boundingRect(), m_plot->palette().backgroundColor());
    if (m_spectrum && meterHeight >= 12) {
        QFont font = painter->font();
        font.setPixelSize(8);
        painter->setFont(font);
        painter->setPen(m_plot->palette().textColor());
        painter->drawText(QRectF(0, meterY, left - 3, meterHeight),
                          Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("RMS\npeak"));
    }

    painter->setClipRect(QRectF(left, 0, right - left, height()));
    const double cursorFrequency = m_hoverX >= left && m_hoverX <= right ?
        m_plot->x2v(m_hoverX) : m_plot->xAxis()->helperValue();
    const auto cursor = Piano::pitch(cursorFrequency, reference);
    const QColor whiteKey = m_whiteKey;
    const QColor blackKey = m_blackKey;
    const QColor keyBorder = m_keyBorder;
    QColor highlight = m_plot->palette().cursorLineColor();
    highlight.setAlpha(100);
    const auto xFor = [this, reference](double note) {
        return m_plot->v2x(reference * std::exp2((note - 69.0) / 12.0));
    };

    painter->setPen(QPen(keyBorder, 1));
    for (int note = low->note - 3; note <= high->note + 3; ++note) {
        if (sharp(note))
            continue;
        const qreal center = xFor(note);
        const qreal begin = (xFor(adjacentWhite(note, -1)) + center) / 2;
        const qreal end = (center + xFor(adjacentWhite(note, 1))) / 2;
        const QRectF key(begin, keyY, end - begin, keyHeight);
        painter->setBrush(whiteKey);
        painter->drawRect(key);
        if (cursor && cursor->note == note)
            painter->fillRect(key.adjusted(1, 1, -1, -1), highlight);
    }

    painter->setPen(Qt::NoPen);
    for (int note = low->note - 3; note <= high->note + 3; ++note) {
        if (!sharp(note))
            continue;
        const qreal center = xFor(note);
        const qreal keyWidth = std::max<qreal>(1, (xFor(note + 0.5) - xFor(note - 0.5)) * 0.7);
        const QRectF key(center - keyWidth / 2, keyY, keyWidth, keyHeight * 0.62);
        painter->fillRect(key, blackKey);
        if (cursor && cursor->note == note)
            painter->fillRect(key, highlight);
    }

    QFont labelFont = painter->font();
    labelFont.setPixelSize(9);
    painter->setFont(labelFont);
    painter->setPen(m_keyLabel);
    qreal lastLabelRight = left - 1;
    for (int note = low->note - 3; note <= high->note + 3; ++note) {
        if ((note % 12 + 12) % 12 != 0 || keyHeight < 15)
            continue;
        const auto text = Piano::name(note);
        const qreal textWidth = QFontMetricsF(labelFont).horizontalAdvance(text) + 4;
        const qreal center = xFor(note);
        const QRectF label(center - textWidth / 2, keyY + keyHeight - 13, textWidth, 12);
        if (label.left() >= left && label.right() <= right && label.left() > lastLabelRight) {
            painter->drawText(label, Qt::AlignCenter, text);
            lastLabelRight = label.right();
        }
    }

    if (m_spectrum && meterHeight > 0 && !m_traces.empty()) {
        const double minimum = m_plot->yAxis()->min();
        const double maximum = m_plot->yAxis()->max();
        if (maximum > minimum) {
            const auto fraction = [minimum, maximum](double value) {
                if (!std::isfinite(value))
                    return 0.0;
                return std::clamp((value - minimum) / (maximum - minimum), 0.0, 1.0);
            };
            const qreal bottom = meterY + meterHeight - 1;
            for (int note = low->note - 1; note <= high->note + 1; ++note) {
                const qreal begin = xFor(note - 0.5);
                const qreal end = xFor(note + 0.5);
                const qreal columnWidth = (end - begin) / m_traces.size();
                for (std::size_t i = 0; i < m_traces.size(); ++i) {
                    const auto &trace = m_traces[i];
                    const auto *band = bandFor(trace, note);
                    const qreal x = begin + columnWidth * i;
                    QColor unavailable = m_plot->palette().textColor();
                    unavailable.setAlpha(110);
                    QColor color = trace.source->color();
                    if (!color.isValid())
                        color = m_plot->palette().cursorLineColor();
                    if (!band || !band->bins) {
                        painter->fillRect(QRectF(x, meterY + meterHeight / 2,
                                                 std::max<qreal>(columnWidth, 0.5), 1), unavailable);
                        continue;
                    }
                    const double meanLevel = band->meanAvailable ?
                        displayLevel(band->meanSquared, note) : std::numeric_limits<double>::quiet_NaN();
                    if (std::isnan(meanLevel) || (std::isinf(meanLevel) && meanLevel > 0)) {
                        painter->fillRect(QRectF(x, meterY + meterHeight / 2,
                                                 std::max<qreal>(columnWidth, 0.5), 1), unavailable);
                    } else {
                        const qreal barHeight = fraction(meanLevel) * (meterHeight - 2);
                        painter->fillRect(QRectF(x, bottom - barHeight, std::max<qreal>(columnWidth, 0.5),
                                                 barHeight), color);
                    }
                    if (band->peakAvailable) {
                        const double peakLevel = displayLevel(band->peakSquared, note);
                        if (std::isfinite(peakLevel)) {
                            const qreal peakY = bottom - fraction(peakLevel) * (meterHeight - 2);
                            painter->fillRect(QRectF(x, peakY, std::max<qreal>(columnWidth, 0.5), 1), color);
                        } else if (std::isnan(peakLevel) || peakLevel > 0) {
                            painter->fillRect(QRectF(x, meterY + 1, std::max<qreal>(columnWidth, 0.5), 1),
                                              unavailable);
                        }
                    } else {
                        painter->fillRect(QRectF(x, meterY + 1, std::max<qreal>(columnWidth, 0.5), 1),
                                          unavailable);
                    }
                }
            }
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
