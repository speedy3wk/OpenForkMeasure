/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "variablechart.h"
#include "rtaplot.h"
#include "magnitudeplot.h"
#include "phaseplot.h"
#include "impulseplot.h"
#include "stepplot.h"
#include "coherenceplot.h"
#include "groupdelayplot.h"
#include "phasedelayplot.h"
#include "spectrogramplot.h"
#include "crestfactorplot.h"
#include "pianonotes.h"
#include "nyquistplot.h"
#include "levelplot.h"
#include "timelineplot.h"
#include "source/sourcelist.h"
#include "source/group.h"
#include "remote/items/groupitem.h"

#include <cmath>

using namespace Chart;

namespace
{
void appendTraceIds(const Shared::Source& source, QList<QUuid>& ids);
}

VariableChart::VariableChart(QQuickItem* parent)
    : QQuickItem(parent), m_plot(nullptr), m_sources(nullptr), m_settings(nullptr), m_selected(RTA), m_darkMode(false)
{
    setFlag(QQuickItem::ItemHasContents);
    initType();
}
void VariableChart::initType()
{
    XYPlot* newPlot = nullptr;
    switch (m_selected) {
    case RTA:
        newPlot = new RTAPlot(m_settings, this);
        break;

    case Magnitude:
        newPlot = new MagnitudePlot(m_settings, this);
        break;

    case Phase:
        newPlot = new PhasePlot(m_settings, this);
        break;

    case Impulse:
        newPlot = new ImpulsePlot(m_settings, this);
        break;

    case Step:
        newPlot = new StepPlot(m_settings, this);
        break;

    case Coherence:
        newPlot = new CoherencePlot(m_settings, this);
        break;

    case GroupDelay:
        newPlot = new GroupDelayPlot(m_settings, this);
        break;

    case PhaseDelay:
        newPlot = new PhaseDelayPlot(m_settings, this);
        break;

    case Spectrogram:
        newPlot = new SpectrogramPlot(m_settings, this);
        newPlot->setSelectAppended(false);
        break;

    case CrestFactor:
        newPlot = new CrestFactorPlot(m_settings, this);
        break;

    case Nyquist:
        newPlot = new NyquistPlot(m_settings, this);
        break;

    case Level:
        newPlot = new LevelPlot(m_settings, this);
        break;

    case Timeline:
        newPlot = new TimelinePlot(m_settings, this);
        break;

    case SPL:
        newPlot = nullptr;
        break;

    default:
        qCritical("unknown plot");
        return;
    }
    if (newPlot) {
        newPlot->setParentItem(this);
        newPlot->setDarkMode(darkMode());
        newPlot->inheritSettings(m_plot);
    }

    const bool replacingPlot = m_plot;
    if (m_plot) {
        if (newPlot && !qobject_cast<SpectrogramPlot*>(m_plot)) {
            if (m_selected != Spectrogram) {
                newPlot->setSelected(m_plot->selected());
            } else if (m_sources) {
                for (const auto& id : m_plot->selected()) {
                    QList<QUuid> traces;
                    appendTraceIds(m_sources->getByUUid(id), traces);
                    if (!traces.isEmpty()) {
                        newPlot->setSelected({traces.first()});
                        break;
                    }
                }
            }
        }

        m_plot->clear();
        m_plot->disconnectFromParent();
        m_plot->setParent(nullptr);
        m_plot->setParentItem(nullptr);
        m_plot->deleteLater();
        if (newPlot)
            newPlot->storeSettings();
    }

    m_plot = newPlot;
    if (m_settings) {
        m_settings->setValue("type", typeString());
        if (m_plot) {
            if (!replacingPlot)
                m_plot->storeSettings();
            m_plot->setSettings(m_settings);
        }
    }
}
QString VariableChart::typeString() const
{
    try {
        return typeMap.at(m_selected);
    } catch (std::exception& e) {
        qDebug() << __FILE__ << ":" << __LINE__ << e.what();
    }
    Q_ASSERT(false);
    return "";
}
void VariableChart::setType(const Type& type)
{
    if (m_selected != type) {
        const bool preserveSelection = m_plot && m_selected != Spectrogram && type != Spectrogram;
        m_selected = type;
        initType();
        if (m_plot && (type != Spectrogram)) {
            m_plot->setSelectAppended(true);
        }
        connectSources(m_sources, !preserveSelection);
        updateZOrders();
        emit typeChanged();
    }
}
void VariableChart::setTypeByString(const QString& type)
{
    for (auto& it : typeMap) {
        if (it.second == type) {
            return setType(it.first);
        }
    }
    qDebug() << "unknown type" << type;
}
Settings* VariableChart::settings() const noexcept
{
    return m_settings;
}
void VariableChart::setSettings(Settings* settings) noexcept
{
    if (m_settings == settings) {
        return;
    }
    m_settings = settings;
    if (m_settings) {
        bool positionOk = false;
        bool pitchOk = false;
        const int position = m_settings->value("keyboardPosition", KeyboardOff).toInt(&positionOk);
        const double pitch = m_settings->value("referencePitch", 440.0).toDouble(&pitchOk);
        const bool harmonics = m_settings->value("keyboardHarmonics", true).toBool();
        const bool highlight = m_settings->value("keyboardHighlight", true).toBool();
        bool temperamentOk = false;
        const int temperament = m_settings->value("keyboardTemperament", 0).toInt(&temperamentOk);
        bool layoutOk = false;
        const int layout = m_settings->value("keyboardLayout", KeyboardPiano).toInt(&layoutOk);
        if (positionOk)
            setKeyboardPosition(position);
        else
            qWarning("Invalid saved piano keyboard position.");
        if (pitchOk)
            setReferencePitch(pitch);
        else
            qWarning("Invalid saved piano reference pitch.");
        setKeyboardHarmonics(harmonics);
        setKeyboardHighlight(highlight);
        if (temperamentOk)
            setKeyboardTemperament(temperament);
        else
            qWarning("Invalid saved piano temperament.");
        if (layoutOk)
            setKeyboardLayout(layout);
        else
            qWarning("Invalid saved piano keyboard layout.");
    }
    if (m_plot) {
        m_plot->setSettings(m_settings);
    }
    emit settingsChanged();
}
void VariableChart::removeDataSource(const Shared::Source& source)
{
    if (m_plot) {
        m_plot->removeDataSource(source);
    }
}

void VariableChart::setSourceZIndex(const QUuid& source, int index)
{
    if (m_plot) {
        m_plot->setSourceZIndex(source, index);
    }
}

XYPlot* VariableChart::plot() const noexcept
{
    return m_plot;
}

QString VariableChart::urlForGrab(QUrl url) const
{
    return url.toLocalFile();
}

QStringList VariableChart::selectedSourceIds() const
{
    QStringList ids;
    if (m_plot) {
        for (const auto& id : m_plot->selected())
            if (!id.isNull() && (!m_sources || m_sources->getByUUid(id)) && !ids.contains(id.toString()))
                ids.append(id.toString());
    }
    return ids;
}

bool VariableChart::setSelectedSourceIds(const QStringList& ids)
{
    if (!m_plot) {
        qWarning("Cannot select traces on a chart without a plot.");
        return false;
    }
    QList<QUuid> selected;
    for (const auto& value : ids) {
        const QUuid id(value);
        if (id.isNull() || selected.contains(id)) {
            qWarning() << "Invalid or duplicate analysis trace ID:" << value;
            return false;
        }
        selected.append(id);
    }
    if (m_selected == Spectrogram && selected.size() > 1)
        selected.resize(1);
    m_plot->setSelected(selected);
    return true;
}

void VariableChart::selectOnlySource(Abstract::Source* source)
{
    if (!m_plot) {
        qWarning("Cannot select traces on a chart without a plot.");
        return;
    }
    m_plot->setSelected(source ? QList<QUuid>{source->uuid()} : QList<QUuid>{});
}

void VariableChart::saveSelectedSourceIds()
{
    if (!m_settings) {
        qWarning("Cannot save trace selection without chart settings.");
        return;
    }
    // INI settings can read a one-element QStringList back as a scalar.
    QVariantList stored;
    for (const auto& id : selectedSourceIds())
        stored.append(id);
    m_settings->setValue("selectedSources", stored);
}

bool VariableChart::restoreSelectedSourceIds()
{
    if (!m_settings) {
        qWarning("Cannot restore trace selection without chart settings.");
        return false;
    }
    const auto stored = m_settings->value("selectedSources");
    if (!stored.isValid())
        return true;
    if (stored.metaType() != QMetaType::fromType<QStringList>() &&
        stored.metaType() != QMetaType::fromType<QVariantList>()) {
        qWarning("Invalid saved analysis trace selection.");
        return false;
    }
    QStringList ids;
    for (const auto& entry : stored.toList()) {
        if (entry.metaType() != QMetaType::fromType<QString>()) {
            qWarning("Invalid saved analysis trace selection.");
            return false;
        }
        ids.append(entry.toString());
    }
    return setSelectedSourceIds(ids);
}

namespace
{
void appendTraceIds(const SourceList* list, QList<QUuid>& ids);

void appendTraceIds(const Shared::Source& source, QList<QUuid>& ids)
{
    if (auto group = std::dynamic_pointer_cast<Source::Group>(source))
        appendTraceIds(group->sourceList(), ids);
    else if (auto remoteGroup = std::dynamic_pointer_cast<remote::GroupItem>(source))
        appendTraceIds(remoteGroup->sourceList(), ids);
    else if (source && !ids.contains(source.uuid()))
        ids.append(source.uuid());
}

void appendTraceIds(const SourceList* list, QList<QUuid>& ids)
{
    for (const auto& item : list->items())
        appendTraceIds(item, ids);
}
}

bool VariableChart::showSource(const Shared::Source& source)
{
    if (!m_plot || !source)
        return false;
    QList<QUuid> ids;
    appendTraceIds(source, ids);
    if (ids.isEmpty())
        return false;
    if (m_selected == Spectrogram) {
        m_plot->setSelected({ids.first()});
        return true;
    }
    auto selected = m_plot->selected();
    for (const auto& id : ids)
        if (!selected.contains(id))
            selected.append(id);
    m_plot->setSelected(selected);
    return true;
}

void VariableChart::persistPlotSettings()
{
    if (m_plot)
        m_plot->storeSettings();
}

QString VariableChart::frequencyNote(double frequency, double referencePitch) const
{
    return Piano::label(frequency, referencePitch, temperament());
}

QString VariableChart::frequencyNote(double frequency, double referencePitch, int temperament) const
{
    return Piano::label(frequency, referencePitch, temperamentFromIndex(temperament));
}

int VariableChart::keyboardPosition() const noexcept
{
    return m_keyboardPosition;
}

void VariableChart::setKeyboardPosition(int position)
{
    if (position < KeyboardOff || position > KeyboardBelow) {
        qWarning() << "Invalid piano keyboard position:" << position;
        return;
    }
    if (m_keyboardPosition == position)
        return;
    m_keyboardPosition = position;
    if (m_settings)
        m_settings->setValue("keyboardPosition", position);
    emit keyboardPositionChanged(position);
}

double VariableChart::referencePitch() const noexcept
{
    return m_referencePitch;
}

void VariableChart::setReferencePitch(double frequency)
{
    if (!std::isfinite(frequency) || frequency < 1.0 || frequency > 20000.0) {
        qWarning() << "Piano reference pitch must be between 1 and 20000 Hz:" << frequency;
        return;
    }
    if (m_referencePitch == frequency)
        return;
    m_referencePitch = frequency;
    if (m_settings)
        m_settings->setValue("referencePitch", frequency);
    emit referencePitchChanged(frequency);
}

bool VariableChart::keyboardHarmonics() const noexcept
{
    return m_keyboardHarmonics;
}

void VariableChart::setKeyboardHarmonics(bool enabled)
{
    if (m_keyboardHarmonics == enabled)
        return;
    m_keyboardHarmonics = enabled;
    if (m_settings)
        m_settings->setValue("keyboardHarmonics", enabled);
    emit keyboardHarmonicsChanged(enabled);
}

bool VariableChart::keyboardHighlight() const noexcept
{
    return m_keyboardHighlight;
}

void VariableChart::setKeyboardHighlight(bool enabled)
{
    if (m_keyboardHighlight == enabled)
        return;
    m_keyboardHighlight = enabled;
    if (m_settings)
        m_settings->setValue("keyboardHighlight", enabled);
    emit keyboardHighlightChanged(enabled);
}

Piano::Temperament VariableChart::temperament() const noexcept
{
    return temperamentFromIndex(m_keyboardTemperament);
}

Piano::Temperament VariableChart::temperamentFromIndex(int index) noexcept
{
    if (index < 0 || index >= Piano::TemperamentCount)
        return Piano::Temperament::Equal;
    return static_cast<Piano::Temperament>(index);
}

int VariableChart::keyboardLayout() const noexcept
{
    return m_keyboardLayout;
}

void VariableChart::setKeyboardLayout(int layout)
{
    if (layout < KeyboardBands || layout > KeyboardPiano) {
        qWarning() << "Invalid piano keyboard layout:" << layout;
        return;
    }
    if (m_keyboardLayout == layout)
        return;
    m_keyboardLayout = layout;
    if (m_settings)
        m_settings->setValue("keyboardLayout", layout);
    emit keyboardLayoutChanged(layout);
}

int VariableChart::keyboardTemperament() const noexcept
{
    return m_keyboardTemperament;
}

void VariableChart::setKeyboardTemperament(int temperament)
{
    if (temperament < 0 || temperament >= Piano::TemperamentCount) {
        qWarning() << "Invalid piano temperament:" << temperament;
        return;
    }
    if (m_keyboardTemperament == temperament)
        return;
    m_keyboardTemperament = temperament;
    if (m_settings)
        m_settings->setValue("keyboardTemperament", temperament);
    emit keyboardTemperamentChanged(temperament);
}

SourceList* VariableChart::sources() const noexcept
{
    return m_sources;
}

void VariableChart::setSources(SourceList* sourceList)
{
    if (m_sources == sourceList)
        return;

    if (m_sources)
        m_sources->disconnect(this);

    m_sources = sourceList;
    connectSources(m_sources);
    updateZOrders();
    emit sourcesChanged();
}

void VariableChart::connectSources(SourceList* sourceList, bool selectExisting)
{
    if (m_plot) {
        m_plot->connectSources(sourceList, selectExisting);
    }
}

const bool& VariableChart::darkMode() const noexcept
{
    return m_darkMode;
}

void VariableChart::setDarkMode(const bool& darkMode) noexcept
{
    m_darkMode = darkMode;
    if (m_plot) {
        m_plot->setDarkMode(darkMode);
        emit darkModeChanged();
    }
}

void VariableChart::updateZOrders() noexcept
{
    if (!m_plot || !m_sources) {
        return;
    }
    auto total = m_sources->count();
    for (auto&& source : *m_sources) {
        if (source) {
            auto z = total - m_sources->indexOf(source);
            setSourceZIndex(source->uuid(), z);
        }
    }
    update();
}
