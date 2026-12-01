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

ProfileRule ProfileRule::fromVariantMap(const QVariantMap &rule)
{
    ProfileRule result;
    result.id = rule.value("id").toString();
    result.metric = rule.value("metric").toString();
    result.label = rule.value("label").toString();
    result.unit = rule.value("unit").toString();
    result.comparison = rule.value("comparison").toString();
    result.limitDb = rule.value("limitDb").toDouble();
    result.warningDb = rule.value("warningDb").toDouble();
    result.correction = rule.value("correction").toString();
    result.windowMinutes = rule.value("windowMinutes").toInt();
    return result;
}

bool ProfileRule::operator==(const ProfileRule &other) const
{
    return id == other.id &&
           metric == other.metric &&
           label == other.label &&
           unit == other.unit &&
           comparison == other.comparison &&
           limitDb == other.limitDb &&
           warningDb == other.warningDb &&
           correction == other.correction &&
           windowMinutes == other.windowMinutes;
}

Profile Profile::fromVariantMap(const QVariantMap &profile)
{
    Profile result;
    result.rawMap = profile;
    result.id = profile.value("id").toString();
    result.name = profile.value("name").toString();
    result.kind = profile.value("kind").toString();
    result.scope = profile.value("scope").toString();
    result.source = profile.value("source").toString();
    result.revision = profile.value("revision").toInt();
    result.saved = profile.value("saved").toBool();
    result.templateId = profile.value("templateId").toString();
    result.templateRevision = profile.value("templateRevision").toInt();
    result.instructions = stringListFrom(profile.value("instructions"));
    const auto rules = profile.value("assessmentRules").toList();
    result.assessmentRules.reserve(rules.size());
    for (const auto &entry : rules)
        result.assessmentRules.append(ProfileRule::fromVariantMap(entry.toMap()));
    return result;
}

bool Profile::operator==(const Profile &other) const
{
    return id == other.id &&
           name == other.name &&
           kind == other.kind &&
           scope == other.scope &&
           source == other.source &&
           revision == other.revision &&
           saved == other.saved &&
           templateId == other.templateId &&
           templateRevision == other.templateRevision &&
           instructions == other.instructions &&
           assessmentRules == other.assessmentRules;
}

MeasurementChain MeasurementChain::fromVariantMap(const QVariantMap &chain)
{
    MeasurementChain result;
    result.microphone = chain.value("microphone").toString();
    result.interfaceName = chain.value("interface").toString();
    result.calibrator = chain.value("calibrator").toString();
    result.sourceSnapshot.name = chain.value("sourceSnapshot").toMap().value("name").toString();
    return result;
}

bool MeasurementChain::operator==(const MeasurementChain &other) const
{
    return microphone == other.microphone &&
           interfaceName == other.interfaceName &&
           calibrator == other.calibrator &&
           sourceSnapshot == other.sourceSnapshot;
}

JobPoint JobPoint::fromVariantMap(const QVariantMap &point)
{
    JobPoint result;
    result.id = point.value("id").toString();
    result.name = point.value("name").toString();
    result.sourceId = point.value("sourceId").toString();
    result.chain = MeasurementChain::fromVariantMap(point.value("chain").toMap());
    return result;
}

bool JobPoint::operator==(const JobPoint &other) const
{
    return id == other.id &&
           name == other.name &&
           sourceId == other.sourceId &&
           chain == other.chain;
}

Job Job::fromVariantMap(const QVariantMap &job)
{
    Job result;
    result.id = job.value("id").toString();
    result.name = job.value("name").toString();
    result.profile = Profile::fromVariantMap(job.value("profile").toMap());
    result.createdUtc = job.value("createdUtc").toString();
    result.state = job.value("state").toString();
    result.venue = job.value("venue").toString();
    result.client = job.value("client").toString();
    const auto pointsList = job.value("points").toList();
    result.points.reserve(pointsList.size());
    for (const auto &entry : pointsList)
        result.points.append(JobPoint::fromVariantMap(entry.toMap()));
    return result;
}

bool Job::operator==(const Job &other) const
{
    return id == other.id &&
           name == other.name &&
           profile == other.profile &&
           createdUtc == other.createdUtc &&
           state == other.state &&
           venue == other.venue &&
           client == other.client &&
           points == other.points;
}

} // namespace workspace
