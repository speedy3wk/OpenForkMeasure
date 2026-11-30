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
#include "workspace/workspacevalues.h"

#include <QVariantList>
#include <QVariantMap>

namespace workspace {

namespace {

QStringList stringListFrom(const QVariant &value)
{
    QStringList list;
    for (const auto &entry : value.toList())
        list.append(entry.toString());
    return list;
}

} // namespace

WorkerStatus WorkerStatus::fromVariantMap(const QVariantMap &status)
{
    WorkerStatus result;
    result.state = status.value("state").toString();
    result.instanceId = status.value("instanceId").toString();
    result.startedUtc = status.value("startedUtc").toString();
    result.activeMeasurements = status.value("activeMeasurements").toInt();
    result.activeDevices = status.value("activeDevices").toInt();
    result.measurementRecordingAvailable = status.value("measurementRecordingAvailable").toBool();
    result.captureAvailable = status.value("captureAvailable").toBool();
    result.inputBridgeAvailable = status.value("inputBridgeAvailable").toBool();
    result.exclusiveCheckPlayback = status.value("exclusiveCheckPlayback").toBool();
    result.measurementIds = stringListFrom(status.value("measurementIds"));
    result.activeSourceIds = stringListFrom(status.value("activeSourceIds"));
    result.activeCheckIds = stringListFrom(status.value("activeCheckIds"));
    return result;
}

RecordingCommand RecordingCommand::fromVariantMap(const QString &measurementId, const QVariantMap &command)
{
    RecordingCommand result;
    result.measurementId = measurementId;
    result.id = command.value("id").toString();
    result.operation = command.value("operation").toString();
    result.state = command.value("state").toString();
    result.busy = command.value("busy").toBool();
    result.reviewable = command.value("reviewable").toBool();
    result.message = command.value("message").toString();
    return result;
}

RecordingCommands RecordingCommands::fromVariantMap(const QVariantMap &commands)
{
    RecordingCommands result;
    result.count = static_cast<int>(commands.size());
    result.entries.reserve(commands.size());
    for (auto it = commands.cbegin(); it != commands.cend(); ++it)
        result.entries.append(RecordingCommand::fromVariantMap(it.key(), it.value().toMap()));
    return result;
}

RecordingCommand RecordingCommands::forMeasurement(const QString &measurementId) const
{
    for (const auto &command : entries)
        if (command.measurementId == measurementId)
            return command;
    return {};
}

} // namespace workspace
