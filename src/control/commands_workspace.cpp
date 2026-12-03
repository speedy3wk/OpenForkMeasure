#include "control/commands.h"

#include "audio/client.h"
#include "generator.h"
#include "remote/item.h"
#include "source/equalizer.h"
#include "source/filtersource.h"
#include "source/group.h"
#include "source/inputsource.h"
#include "source/sourcelist.h"
#include "source/sourcewindowing.h"
#include "source/standardline.h"
#include "source/stored.h"
#include "source/union.h"
#include "worker/workerclient.h"
#include "workspace/workspace.h"

#include <QRegularExpression>

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <utility>

namespace control
{
namespace
{

QString argString(const QJsonObject& arguments, const char* key)
{
    return arguments.value(QLatin1String(key)).toString();
}

} // namespace

CommandResult Commands::commandCreateJob(const QJsonObject& arguments)
{
    QSet<QString> existing;
    for (const auto& job : m_workspace->jobEntries())
        existing.insert(job.id);
    if (!m_workspace->createJob(argString(arguments, "name"), argString(arguments, "profileId"),
                                arguments.value("assessmentRules").toArray(),
                                argString(arguments, "rationale")))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    for (const auto& job : m_workspace->jobEntries()) {
        if (!existing.contains(job.id))
            return commandCompleted(QJsonObject{{"jobId", job.id}});
    }
    return commandCompleted();
}

CommandResult Commands::commandSaveProfile(const QJsonObject& arguments)
{
    if (!arguments.value("assessmentRules").isArray() || !arguments.value("name").isString() ||
        !arguments.value("rationale").isString() ||
        (arguments.contains("profileId") && !arguments.value("profileId").isString()))
        return commandFailed(tr("Invalid saved profile settings."));
    return m_workspace->saveProfile(argString(arguments, "name"),
                                    arguments.value("assessmentRules").toArray(),
                                    argString(arguments, "rationale"), argString(arguments, "profileId"))
               ? commandCompleted()
               : commandFailed(commandError(tr("The measurement action could not be completed.")));
}

CommandResult Commands::commandAddPoint(const QJsonObject& arguments, Origin origin)
{
    const auto sourceId = QUuid(argString(arguments, "sourceId"));
    const auto selected = m_sources ? m_sources->getByUUid(sourceId) : Shared::Source();
    const Shared::Source source =
        origin == Origin::Remote && !std::dynamic_pointer_cast<InputSource>(selected) ? Shared::Source() : selected;
    if (!source)
        return commandFailed(tr("Select an existing server input source."));
    const auto name = argString(arguments, "name").trimmed();
    const auto sourceIdText = sourceId.toString(QUuid::WithoutBraces);
    static const QRegularExpression defaultInputName(QStringLiteral("^Input( \\d+)?$"));
    bool renameUnusedInput = origin == Origin::Local && std::dynamic_pointer_cast<InputSource>(source) &&
                             defaultInputName.match(source->name()).hasMatch();
    if (renameUnusedInput)
        for (const auto& job : m_workspace->jobEntries())
            for (const auto& point : job.points)
                if (point.sourceId == sourceIdText)
                    renameUnusedInput = false;

    auto chain = arguments.value("chain").toObject();
    auto snapshot = source->toJSON();
    if (renameUnusedInput)
        snapshot.insert("name", name);
    chain.insert("sourceSnapshot", snapshot);
    if (!m_workspace->addPoint(argString(arguments, "jobId"), name, sourceIdText, chain))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    if (renameUnusedInput)
        source->setName(name);
    return commandCompleted();
}

CommandResult Commands::commandPrepareMeasurement(const QJsonObject& arguments)
{
    QSet<QString> existing;
    for (const auto* measurement : m_workspace->measurements())
        existing.insert(measurement->id());
    if (!m_workspace->prepareMeasurement(argString(arguments, "jobId"), argString(arguments, "name"),
                                         argString(arguments, "operatorName")))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    for (const auto* measurement : m_workspace->measurements()) {
        const auto id = measurement->id();
        if (!existing.contains(id))
            return commandCompleted(QJsonObject{{"measurementId", id}});
    }
    return commandCompleted();
}


} // namespace control
