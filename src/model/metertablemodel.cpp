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
#include "model/metertablemodel.h"
#include "sourcelist.h"

#include <QDebug>

#include <algorithm>
#include <cmath>

MeterTableModel::MeterTableModel(QObject *parent) : QAbstractTableModel(parent),
    m_sourceList(nullptr), m_settings(nullptr)
{
    resize();
}

namespace {

// Measurement views offer catalog metrics and a few level meters ("meterType");
// a cell showing anything else is moved to the first offered entry.
void restrictToOptions(Chart::MeterPlot &cell, const QVariantList &options)
{
    if (options.isEmpty())
        return;
    const auto metric = cell.metric();
    const auto type = cell.typeName();
    const bool allowed = std::any_of(options.cbegin(), options.cend(), [&](const QVariant &value) {
        const auto entry = value.toMap();
        const auto meterType = entry.value(QStringLiteral("meterType")).toString();
        return metric.isEmpty() ? !meterType.isEmpty() && meterType == type
                                : meterType.isEmpty() && entry.value(QStringLiteral("id")).toString() == metric;
    });
    if (allowed) {
        if (metric.isEmpty())
            cell.setMode(Chart::LevelObject::SPL);
        return;
    }
    const auto first = options.first().toMap();
    const auto meterType = first.value(QStringLiteral("meterType")).toString();
    if (meterType.isEmpty()) {
        cell.setMetric(first.value(QStringLiteral("id")).toString());
    } else {
        cell.setMetric({});
        cell.setType(meterType);
        cell.setMode(Chart::LevelObject::SPL);
    }
}

} // namespace

void MeterTableModel::resize()
{
    m_data.resize(m_rows);
    int r = 0;
    for (auto &row : m_data) {
        row.resize(m_columns);
        int c = 0;
        for (auto &cell : row) {
            if (!cell) {
                cell = std::make_shared<Chart::MeterPlot>(this);
                cell->setMetricOptions(m_metricOptions);
                if (m_settings)
                    cell->setSettings(m_settings->getSubGroup(QStringLiteral("/%1/%2").arg(r).arg(c)));
                if (sourceList()) {
                    if (!m_sourceId.isNull())
                        cell->setSource(m_sourceId);
                    cell->setSourceList(sourceList());
                }
                restrictToOptions(*cell, m_metricOptions);
            }
            c++;
        }
        r++;
    }
}

Settings *MeterTableModel::settings() const
{
    return m_settings;
}

void MeterTableModel::setSettings(Settings *newSettings)
{
    if (m_settings == newSettings)
        return;
    m_settings = newSettings;
    emit settingsChanged();

    setRows(
        m_settings->reactValue<MeterTableModel, int>("rows", this, &MeterTableModel::rowsChanged, m_rows).toInt()
    );
    setColumns(
        m_settings->reactValue<MeterTableModel, int>("columns", this, &MeterTableModel::columnsChanged, m_columns).toInt()
    );

    int r = 0;
    for (auto &row : m_data) {
        row.resize(m_columns);
        int c = 0;
        for (auto &cell : row) {
            if (cell) {
                auto *cellSourceList = cell->sourceList();
                if (!m_sourceId.isNull())
                    cell->setSourceList(nullptr);
                cell->setSettings(m_settings->getSubGroup(QStringLiteral("/%1/%2").arg(r).arg(c)));
                if (!m_sourceId.isNull()) {
                    cell->setSource(m_sourceId);
                    cell->setSourceList(cellSourceList);
                }
            }
            c++;
        }
        r++;
    }
    applyRules();
}

SourceList *MeterTableModel::sourceList() const
{
    return m_sourceList;
}

void MeterTableModel::setSourceList(SourceList *newSourceList)
{
    if (m_sourceList == newSourceList)
        return;

    m_sourceList = newSourceList;

    for (auto &row : m_data) {
        for (auto &cell : row) {
            if (cell) {
                // MeterPlot restores a source remembered from settings here, so
                // only a pinned source may override it.
                cell->setSourceList(sourceList());
                if (!m_sourceId.isNull())
                    cell->setSource(m_sourceId);
            }
        }
    }

    emit sourceListChanged();
}

QUuid MeterTableModel::sourceId() const
{
    return m_sourceId;
}

void MeterTableModel::setSourceId(const QUuid &newSourceId)
{
    if (m_sourceId == newSourceId)
        return;

    m_sourceId = newSourceId;

    for (auto &row : m_data) {
        for (auto &cell : row) {
            if (cell)
                cell->setSource(tileSourceId());
        }
    }

    emit sourceIdChanged();
}

QUuid MeterTableModel::tileSourceId() const
{
    if (!m_sourceId.isNull())
        return m_sourceId;
    return m_sourceList ? m_sourceList->firstSource() : QUuid{};
}

QVariantList MeterTableModel::rules() const
{
    return m_rules;
}

void MeterTableModel::setRules(const QVariantList &newRules)
{
    if (m_rules == newRules)
        return;

    m_rules = newRules;
    applyRules();
    emit rulesChanged();
}

QVariantList MeterTableModel::metricOptions() const { return m_metricOptions; }

void MeterTableModel::setMetricOptions(const QVariantList &options)
{
    if (m_metricOptions == options)
        return;
    m_metricOptions = options;
    for (auto &row : m_data) {
        for (auto &cell : row) {
            cell->setMetricOptions(options);
            restrictToOptions(*cell, options);
        }
    }
    applyRules();
    emit metricOptionsChanged();
}

void MeterTableModel::applyRules()
{
    if (m_rules.isEmpty())
        return;
    if (m_settings && m_settings->value(QStringLiteral("profileMetricsInitialized"), false).toBool()) {
        for (auto &row : m_data)
            for (auto &cell : row)
                for (const auto &entry : m_rules) {
                    const auto rule = entry.toMap();
                    if (rule.value("metric").toString() == cell->metric()) {
                        const auto limit = rule.value("limitDb").toDouble();
                        if (std::isfinite(limit))
                            cell->setThreshold(float(limit));
                    }
                }
        return;
    }

    const int count = int(m_rules.size());
    const int columns = std::max(1, std::min(count, DefaultColumns));
    const int rows = (count + columns - 1) / columns;
    setColumns(columns);
    setRows(rows);

    for (int index = 0; index < count; ++index) {
        const auto rule = m_rules.at(index).toMap();
        const int row = index / columns;
        const int column = index % columns;
        if (row >= m_rows || column >= m_columns)
            continue;
        auto &cell = m_data[row][column];
        if (!cell)
            continue;

        const auto metric = rule.value("metric").toString();
        const auto correction = rule.value("correction").toString();
        const auto limit = rule.value("limitDb");

        cell->setMetric(metric);

        if (!correction.isEmpty())
            cell->setCurve(correction);
        if (limit.isValid() && std::isfinite(limit.toDouble()))
            cell->setThreshold(float(limit.toDouble()));
    }
    if (m_settings)
        m_settings->setValue(QStringLiteral("profileMetricsInitialized"), true);
}

int MeterTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows;
}

int MeterTableModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_columns;
}

QVariant MeterTableModel::data(const QModelIndex &index, int role) const
{
    if (role != MeterRole || !index.isValid() || index.row() < 0 || index.row() >= m_rows ||
        index.column() < 0 || index.column() >= m_columns)
        return {};
    return QVariant::fromValue(m_data[index.row()][index.column()].get());
}

QHash<int, QByteArray> MeterTableModel::roleNames() const
{
    return { {MeterRole, "meter"} };
}

int MeterTableModel::columns() const
{
    return m_columns;
}

void MeterTableModel::setColumns(int newColumns)
{
    if (newColumns < 1) {
        qWarning() << "A numeric meter grid needs at least one column:" << newColumns;
        return;
    }
    if (m_columns == newColumns)
        return;
    const bool inserting = newColumns > m_columns;
    if (inserting)
        beginInsertColumns({}, m_columns, newColumns - 1);
    else
        beginRemoveColumns({}, newColumns, m_columns - 1);
    m_columns = newColumns;
    resize();
    if (inserting)
        endInsertColumns();
    else
        endRemoveColumns();
    emit columnsChanged(m_columns);
}

int MeterTableModel::rows() const
{
    return m_rows;
}

void MeterTableModel::setRows(int newRows)
{
    if (newRows < 1) {
        qWarning() << "A numeric meter grid needs at least one row:" << newRows;
        return;
    }
    if (m_rows == newRows)
        return;
    const bool inserting = newRows > m_rows;
    if (inserting)
        beginInsertRows({}, m_rows, newRows - 1);
    else
        beginRemoveRows({}, newRows, m_rows - 1);
    m_rows = newRows;
    resize();
    if (inserting)
        endInsertRows();
    else
        endRemoveRows();
    emit rowsChanged(m_rows);
}
