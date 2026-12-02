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

bool confirmed(const QJsonObject& arguments)
{
    return arguments.value("confirmed") == QJsonValue(true);
}

bool integerIn(const QJsonValue& value, qsizetype low, qsizetype high)
{
    return value.isDouble() && value.toDouble() == double(value.toInt()) && value.toInt() >= low &&
           value.toInt() <= high;
}

bool realIn(const QJsonValue& value, double low, double high)
{
    return value.isDouble() && std::isfinite(value.toDouble()) && value.toDouble() >= low && value.toDouble() <= high;
}


} // namespace

CommandResult Commands::commandCreateJob(const QJsonObject& arguments)
{
    QSet<QString> existing;
    for (const auto& job : m_workspace->jobs())
        existing.insert(job.toMap().value("id").toString());
    if (!m_workspace->createJob(argString(arguments, "name"), argString(arguments, "profileId"),
                                arguments.value("assessmentRules").toArray().toVariantList(),
                                argString(arguments, "rationale")))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    for (const auto& job : m_workspace->jobs()) {
        const auto id = job.toMap().value("id").toString();
        if (!existing.contains(id))
            return commandCompleted(QJsonObject{{"jobId", id}});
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
                                    arguments.value("assessmentRules").toArray().toVariantList(),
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
    auto chain = arguments.value("chain").toObject().toVariantMap();
    chain.remove("sourceSnapshot");
    chain.insert("sourceSnapshot", source->toJSON().toVariantMap());
    return m_workspace->addPoint(argString(arguments, "jobId"), argString(arguments, "name"),
                                 sourceId.toString(QUuid::WithoutBraces), chain)
               ? commandCompleted()
               : commandFailed(commandError(tr("The measurement action could not be completed.")));
}

CommandResult Commands::commandPrepareMeasurement(const QJsonObject& arguments)
{
    QSet<QString> existing;
    for (const auto& measurement : m_workspace->measurements())
        existing.insert(measurement.toMap().value("id").toString());
    if (!m_workspace->prepareMeasurement(argString(arguments, "jobId"), argString(arguments, "name"),
                                         argString(arguments, "operatorName")))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    for (const auto& measurement : m_workspace->measurements()) {
        const auto id = measurement.toMap().value("id").toString();
        if (!existing.contains(id))
            return commandCompleted(QJsonObject{{"measurementId", id}});
    }
    return commandCompleted();
}


} // namespace control
