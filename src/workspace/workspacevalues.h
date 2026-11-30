/**
 *  OFM
 *  Copyright (C) 2026  OpenForkMeasure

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
#ifndef WORKSPACE_WORKSPACEVALUES_H
#define WORKSPACE_WORKSPACEVALUES_H

#include <QList>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

// Small flat workspace records handed to QML. They are value types: QML copies
// them on assignment, and they carry only fields the UI reads.

namespace workspace {

//! One entry of the metric catalog: a measurable quantity and what it supports.
struct MetricCatalogEntry
{
    Q_GADGET
    QML_VALUE_TYPE(metricCatalogEntry)
    QML_UNCREATABLE("Metric catalog entries are provided by WorkspaceProxy")
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString label MEMBER label FINAL)
    Q_PROPERTY(QString unit MEMBER unit FINAL)
    Q_PROPERTY(QString correction MEMBER correction FINAL)
    Q_PROPERTY(QString basis MEMBER basis FINAL)
    Q_PROPERTY(bool customRule MEMBER customRule FINAL)
    Q_PROPERTY(bool audienceRule MEMBER audienceRule FINAL)
    Q_PROPERTY(bool recordingAvailable MEMBER recordingAvailable FINAL)
    Q_PROPERTY(bool observationAvailable MEMBER observationAvailable FINAL)
    Q_PROPERTY(bool eventTriggerAvailable MEMBER eventTriggerAvailable FINAL)
    Q_PROPERTY(QString eventTriggerBasis MEMBER eventTriggerBasis FINAL)
    Q_PROPERTY(QString observationBasis MEMBER observationBasis FINAL)
    //! "windowMinutes" for a rolling quantity, empty otherwise.
    Q_PROPERTY(QString windowConfiguration MEMBER windowConfiguration FINAL)
    Q_PROPERTY(QString assessmentBasis MEMBER assessmentBasis FINAL)
    //! Selectable window lengths in minutes; empty unless `windowConfiguration` is set.
    Q_PROPERTY(QList<int> windowOptionsMinutes MEMBER windowOptionsMinutes FINAL)

public:
    QString id;
    QString label;
    QString unit;
    QString correction;
    QString basis;
    bool customRule = false;
    bool audienceRule = false;
    bool recordingAvailable = false;
    bool observationAvailable = false;
    bool eventTriggerAvailable = false;
    QString eventTriggerBasis;
    QString observationBasis;
    QString windowConfiguration;
    QString assessmentBasis;
    QList<int> windowOptionsMinutes;
};

//! One selectable report language.
struct ReportLanguage
{
    Q_GADGET
    QML_VALUE_TYPE(reportLanguage)
    QML_UNCREATABLE("Report languages are provided by WorkspaceProxy")
    Q_PROPERTY(QString code MEMBER code FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)

public:
    QString code;
    QString name;
};

//! One report layout as a picker shows it.
struct ReportLayoutEntry
{
    Q_GADGET
    QML_VALUE_TYPE(reportLayoutEntry)
    QML_UNCREATABLE("Report layouts are provided by WorkspaceProxy")
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(bool builtIn MEMBER builtIn FINAL)

public:
    QString id;
    QString name;
    bool builtIn = false;
};

//! One input source of a remote host as its list shows it.
struct InputSourceEntry
{
    Q_GADGET
    QML_VALUE_TYPE(inputSourceEntry)
    QML_UNCREATABLE("Input sources are provided by WorkspaceProxy")
    Q_PROPERTY(QString uuid MEMBER uuid FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    //! False for a group entry, which cannot be recorded on its own.
    Q_PROPERTY(bool selectableInput MEMBER selectableInput FINAL)

public:
    QString uuid;
    QString name;
    bool selectableInput = true;
};

} // namespace workspace

#endif // WORKSPACE_WORKSPACEVALUES_H
