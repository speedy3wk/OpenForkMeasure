/**
 *  OSM
 *  Copyright (C) 2023  Pavel Smokotnin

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
#ifndef METERTABLEMODEL_H
#define METERTABLEMODEL_H

#include <QAbstractListModel>
#include <QtQml>

#include "common/settings.h"
#include "meterplot.h"
#include "workspace/workspacevalues.h"

class MeterTableModel : public QAbstractTableModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int columns READ columns WRITE setColumns NOTIFY columnsChanged)
    Q_PROPERTY(int rows READ rows WRITE setRows NOTIFY rowsChanged)
    Q_PROPERTY(SourceList *sourceList READ sourceList WRITE setSourceList NOTIFY sourceListChanged)
    // Pins every tile to one source. The analysis leaves it empty and the tiles
    // follow the list's first source; a measurement view sets the observed one.
    Q_PROPERTY(QUuid sourceId READ sourceId WRITE setSourceId NOTIFY sourceIdChanged)
    // Profile rules of the view: tiles matching a rule are marked and use its limit.
    Q_PROPERTY(QList<workspace::ProfileRule> rules READ ruleEntries WRITE setRuleEntries
               NOTIFY rulesChanged)
    Q_PROPERTY(QString profileName READ profileName WRITE setProfileName NOTIFY profileNameChanged)
    // Measurement views offer sound level types only.
    Q_PROPERTY(bool measurementsMode READ measurementsMode WRITE setMeasurementsMode NOTIFY measurementsModeChanged)
    // A verified recording: its tiles offer only meters a recording can answer.
    Q_PROPERTY(bool historyMode READ historyMode WRITE setHistoryMode NOTIFY historyModeChanged)
    Q_PROPERTY(Settings *settings READ settings WRITE setSettings NOTIFY settingsChanged)

public:
    static constexpr int DefaultColumns = 3;
    static constexpr int DefaultRows = 1;

    explicit MeterTableModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex & = QModelIndex()) const override;
    int columnCount(const QModelIndex & = QModelIndex()) const override;

    enum {
        MeterRole   = Qt::UserRole,
    };
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int columns() const;
    void setColumns(int newColumns);

    int rows() const;
    void setRows(int newRows);

    SourceList *sourceList() const;
    void setSourceList(SourceList *newSourceList);

    QUuid sourceId() const;
    void setSourceId(const QUuid &newSourceId);

    QVariantList rules() const;
    void setRules(const QVariantList &newRules);
    QList<workspace::ProfileRule> ruleEntries() const;
    void setRuleEntries(const QList<workspace::ProfileRule> &rules);
    QString profileName() const;
    void setProfileName(const QString &profileName);
    bool historyMode() const;
    void setHistoryMode(bool historyMode);
    bool measurementsMode() const;
    void setMeasurementsMode(bool newMeasurementsMode);

    Settings *settings() const;
    void setSettings(Settings *newSettings);

signals:
    void columnsChanged(int);
    void rowsChanged(int);

    void sourceListChanged();

    void sourceIdChanged();

    void rulesChanged();
    void profileNameChanged();
    void measurementsModeChanged();
    void historyModeChanged();

    void settingsChanged();

private:
    void resize();
    QUuid tileSourceId() const;

    int m_columns = DefaultColumns;
    int m_rows = DefaultRows;

    QVector<QVector<std::shared_ptr<Chart::MeterPlot>>> m_data;
    SourceList *m_sourceList;
    QUuid       m_sourceId;
    QVariantList m_rules;
    QString m_profileName;
    bool         m_measurementsMode = false;
    bool         m_historyMode = false;
    Settings   *m_settings;
};


#endif // METERTABLEMODEL_H
