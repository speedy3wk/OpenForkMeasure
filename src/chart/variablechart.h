#ifndef CHART_VARIABLECHART_H
#define CHART_VARIABLECHART_H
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
#include <QtQml/qqmlregistration.h>
#include <QtQuick/QQuickItem>
#include "type.h"
#include "abstract/source.h"
#include "xyplot.h"
#include "common/settings.h"
#include "sourcelist.h"

namespace Chart {

class VariableChart : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString type READ typeString WRITE setTypeByString NOTIFY typeChanged)
    Q_PROPERTY(Settings *settings READ settings WRITE setSettings NOTIFY settingsChanged)
    Q_PROPERTY(Chart::XYPlot *plot READ plot NOTIFY typeChanged)
    Q_PROPERTY(SourceList *sources READ sources WRITE setSources NOTIFY sourcesChanged)
    Q_PROPERTY(bool darkMode READ darkMode WRITE setDarkMode NOTIFY darkModeChanged)
    Q_PROPERTY(int keyboardPosition READ keyboardPosition WRITE setKeyboardPosition NOTIFY keyboardPositionChanged)
    Q_PROPERTY(double referencePitch READ referencePitch WRITE setReferencePitch NOTIFY referencePitchChanged)
    Q_PROPERTY(bool keyboardHarmonics READ keyboardHarmonics WRITE setKeyboardHarmonics NOTIFY keyboardHarmonicsChanged)
    Q_PROPERTY(bool keyboardHighlight READ keyboardHighlight WRITE setKeyboardHighlight NOTIFY keyboardHighlightChanged)

public:
    enum KeyboardPosition { KeyboardOff, KeyboardAbove, KeyboardBelow };
    Q_ENUM(KeyboardPosition)

    VariableChart(QQuickItem *parent = Q_NULLPTR);
    QString typeString() const;
    void setType(const Type &type);
    void setTypeByString(const QString &type);

    Settings *settings() const noexcept;
    void setSettings(Settings *settings) noexcept;

    Q_INVOKABLE void removeDataSource(const Shared::Source &source);
    Q_INVOKABLE void setSourceZIndex(const QUuid &source, int index);
    Q_INVOKABLE QString urlForGrab(QUrl url) const;
    Q_INVOKABLE QStringList selectedSourceIds() const;
    Q_INVOKABLE bool setSelectedSourceIds(const QStringList &ids);
    Q_INVOKABLE bool showSource(const Shared::Source &source);
    Q_INVOKABLE void persistPlotSettings();
    Q_INVOKABLE QString frequencyNote(double frequency, double referencePitch) const;

    int keyboardPosition() const noexcept;
    void setKeyboardPosition(int position);
    double referencePitch() const noexcept;
    void setReferencePitch(double frequency);
    bool keyboardHarmonics() const noexcept;
    void setKeyboardHarmonics(bool enabled);
    bool keyboardHighlight() const noexcept;
    void setKeyboardHighlight(bool enabled);

    XYPlot *plot() const noexcept;
    SourceList *sources() const noexcept;
    void setSources(SourceList *sourceList);

    const bool &darkMode() const noexcept;
    void setDarkMode(const bool &) noexcept;

public slots:
    void updateZOrders() noexcept;

signals:
    void typeChanged();
    void settingsChanged();
    void sourcesChanged();
    void darkModeChanged();
    void keyboardPositionChanged(int);
    void referencePitchChanged(double);
    void keyboardHarmonicsChanged(bool);
    void keyboardHighlightChanged(bool);

protected:
    void initType();

private:
    void connectSources(SourceList *sourceList, bool selectExisting = true);
    XYPlot *m_plot;
    SourceList *m_sources;
    Settings *m_settings;
    Type m_selected;
    bool m_darkMode;
    int m_keyboardPosition = KeyboardOff;
    double m_referencePitch = 440.0;
    bool m_keyboardHarmonics = true;
    bool m_keyboardHighlight = true;

};

}
#endif // CHART_VARIABLECHART_H
