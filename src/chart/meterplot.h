/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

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
#ifndef CHART_METERPLOT_H
#define CHART_METERPLOT_H

#include <QtQml/qqmlregistration.h>
#include <QTimer>
#include "levelobject.h"
#include "abstract/source.h"
#include "math/leq.h"
#include "workspace/workspacevalues.h"
#include "common/settings.h"
#include "shared/source_shared.h"
#include "source/sourcelist.h"

namespace Chart
{

class MeterPlot : public QObject, public LevelObject
{
public:
    enum Type {
        RMS = 0x00,
        Peak = 0x01,
        Crest = 0x02,
        THDN = 0x03,
        Time = 0x04,
        Leq = 0x05,
        Gain = 0x06,
        Delay = 0x07,
        LeqRaster = 0x08,
        LE = 0x09,
        LEX = 0x0A,
    };
    enum Capability {
        SourceSelection = 0x01,
        ScaleSelection = 0x02,
        AnalysisSpecificTypes = 0x04,
        FullAnalysis = SourceSelection | ScaleSelection | AnalysisSpecificTypes,
    };

    Q_OBJECT
    QML_ELEMENT
    Q_ENUM(Type);
    Q_ENUM(Capability)

    Q_PROPERTY(QStringList availableCurves READ getAvailableCurves CONSTANT)
    Q_PROPERTY(QStringList availableTimes READ getAvailableTimes NOTIFY typeChanged)
    Q_PROPERTY(QStringList availableTypes READ getAvailableTypes NOTIFY choicesChanged)

    Q_PROPERTY(QUuid source READ source WRITE setSource NOTIFY sourceChanged FINAL)
    Q_PROPERTY(SourceList* list READ sourceList WRITE setSourceList NOTIFY sourceListChanged FINAL)

    Q_PROPERTY(QString curve READ curveName WRITE setCurve NOTIFY curveChanged)
    Q_PROPERTY(QString time READ timeName WRITE setTime NOTIFY timeChanged)
    Q_PROPERTY(QString type READ typeName WRITE setType NOTIFY typeChanged FINAL)
    Q_PROPERTY(Chart::LevelObject::Mode mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(QString modeName READ modeName NOTIFY modeChanged)

    Q_PROPERTY(QString title READ title NOTIFY titleChanged FINAL)
    Q_PROPERTY(QString titleDetail READ titleDetail NOTIFY titleChanged)
    Q_PROPERTY(QString value READ value NOTIFY valueChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY valueChanged)
    Q_PROPERTY(QString previewText READ previewText NOTIFY valueChanged)
    Q_PROPERTY(QString previewVerdict READ previewVerdict NOTIFY valueChanged)
    Q_PROPERTY(QString budget READ budget NOTIFY valueChanged)
    Q_PROPERTY(QString indication READ indication NOTIFY valueChanged)
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY sourceNameChanged)
    Q_PROPERTY(float threshold READ threshold WRITE setThreshold NOTIFY thresholdChanged)
    Q_PROPERTY(bool pause READ pause WRITE setPause NOTIFY pauseChanged)
    //! Highest value since the start (or reset) of the source's statistics.
    Q_PROPERTY(bool maximum READ maximum WRITE setMaximum NOTIFY maximumChanged FINAL)
    Q_PROPERTY(bool maximumAvailable READ maximumAvailable NOTIFY titleChanged FINAL)
    //! Peak maximum refined between samples.
    Q_PROPERTY(bool interpolated READ interpolated WRITE setInterpolated NOTIFY interpolatedChanged FINAL)
    Q_PROPERTY(bool resettable READ resettable NOTIFY titleChanged FINAL)
    //! A verified recording: no clock or crest meters, and level meters need the History cursor.
    Q_PROPERTY(bool historyMode READ historyMode WRITE setHistoryMode NOTIFY historyModeChanged FINAL)
    Q_PROPERTY(int capabilities READ capabilities WRITE setCapabilities NOTIFY capabilitiesChanged FINAL)
    //! Profile rules and display name of the view.
    Q_PROPERTY(QList<workspace::ProfileRule> rules READ rules WRITE setRules NOTIFY rulesChanged FINAL)
    Q_PROPERTY(bool profileMatched READ profileMatched NOTIFY profileChanged FINAL)
    Q_PROPERTY(QString profileLabel READ profileLabel NOTIFY profileChanged FINAL)
    Q_PROPERTY(QString profileName READ profileName WRITE setProfileName NOTIFY profileNameChanged FINAL)
    Q_PROPERTY(QStringList profileChoices READ profileChoices NOTIFY rulesChanged FINAL)
    //! Type selector entries: "● " profile choices first, then availableTypes.
    Q_PROPERTY(QStringList choices READ choices NOTIFY choicesChanged FINAL)
    //! Writing selects that profile choice or type.
    //! True while a History cursor selects the shown value: it replays the archive at that time and
    //! is no longer the profile rule's assessment.
    Q_PROPERTY(bool atCursor READ atCursor NOTIFY valueChanged FINAL)
    Q_PROPERTY(int choiceIndex READ choiceIndex WRITE setChoiceIndex NOTIFY profileChanged FINAL)
    //! choices index of the profile rule closest to the current configuration.
    Q_PROPERTY(int nearestProfileChoice READ nearestProfileChoice NOTIFY profileChanged FINAL)

public:
    MeterPlot(QObject* parent = nullptr);

    QUuid source() const;
    void setSource(QUuid sourceId);

    QString title() const;
    QString titleDetail() const;
    QString value() const;
    QString statusText() const;
    QString previewText() const;
    QString previewVerdict() const;
    QString budget() const;
    QString indication() const;
    QString sourceName() const;

    float threshold() const;
    void setThreshold(float threshold);

    QStringList getAvailableTypes() const;
    QStringList getAvailableTimes() const override;
    QString timeName() const override;
    void setTime(const QString& time) override;

    const Type& type() const;
    QString typeName() const noexcept;
    void setType(const Type& type);
    void setType(const QString& type);

    SourceList* sourceList() const;
    void setSourceList(SourceList* sourceList);

    void setSettings(Settings* newSettings);

    bool maximum() const;
    void setMaximum(bool maximum);
    bool maximumAvailable() const;
    bool interpolated() const;
    void setInterpolated(bool interpolated);
    bool resettable() const;
    //! Restarts the source's maxima and totals.
    Q_INVOKABLE void reset();

    bool historyMode() const;
    void setHistoryMode(bool historyMode);
    int capabilities() const;
    void setCapabilities(int capabilities);
    bool supports(Capability capability) const;
    QList<workspace::ProfileRule> rules() const { return m_rules; }
    void setRules(const QList<workspace::ProfileRule>& rules);
    bool profileMatched() const;
    QString profileLabel() const;
    QString profileName() const;
    void setProfileName(const QString& profileName);
    QStringList profileChoices() const;
    QStringList choices() const;
    int choiceIndex() const;
    void applyChoice(int index);
    void setChoiceIndex(int index) { applyChoice(index); }
    int nearestProfileChoice() const;
    bool atCursor() const;

signals:
    void curveChanged(QString) override;
    void timeChanged(QString) override;
    void modeChanged(Chart::LevelObject::Mode) override;
    void pauseChanged(bool) override;

    void sourceChanged(QUuid);
    void valueChanged();
    void thresholdChanged(float);

    void typeChanged(QString);
    void titleChanged();
    void sourceNameChanged();

    void sourceListChanged();

    void maximumChanged(bool);
    void interpolatedChanged(bool);
    void capabilitiesChanged();
    void historyModeChanged();
    void profileNameChanged();
    void rulesChanged();
    void profileChanged();
    void choicesChanged();

private slots:
    void updateThreshold();
    void resetSource();
    void sourceReadyRead();
    void timeReadyRead();
    void updateLevelResponse();

private:
    QString dBValue() const;
    QString timeValue() const;
    QString thdnValue() const;
    QString delayValue() const;
    struct ProfileRule {
        QString label;
        float limit;
        QString type;
        QString curve;
        QString time;
        bool maximum;
        bool interpolated;
    };
    bool matches(const ProfileRule& rule) const;
    const ProfileRule* matchedRule() const;
    bool needsCursor() const;
    void applyRule(const ProfileRule& rule);
    bool leqTotal() const;
    bool usesStatistic() const;
    Abstract::StatisticReading reading() const;
    float displayOffset() const;
    QString statisticStatus() const;
    bool sampleEnergyLeq() const;
    math::Leq::LiveValue liveLeq() const;
    //! Clock-aligned raster windows offered by the Leq Raster type.
    static QStringList rasterTimes();
    unsigned int rasterMinutes() const;
    // Compact elapsed time: "42 s", "1 min 05 s", "2 h 07 min", "3 d 04 h".
    static QString formatElapsed(double seconds);

    Shared::Source m_source;
    QUuid m_pendingSourceId;
    SourceList* m_sourceList;
    Settings* m_settings;
    QTimer m_timer;
    // Block-rate source updates are merged to the display rate; values are read on demand.
    QTimer m_blockTimer;
    bool m_blockPending = false;
    Type m_type;
    math::Leq m_leq;
    QString m_rasterTime = QStringLiteral(" 30 min");
    bool m_leqTotal = false;
    float m_threshold;
    bool m_maximum = false;
    bool m_interpolated = false;
    int m_capabilities = FullAnalysis;
    bool m_historyMode = false;
    QList<workspace::ProfileRule> m_rules;
    QString m_profileName;
    std::vector<ProfileRule> m_profileRules;

    static const std::map<Type, QString> m_typesMap;
};

} // namespace chart

Q_DECLARE_METATYPE(Chart::MeterPlot*)

#endif // CHART_METERPLOT_H
