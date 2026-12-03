#pragma once

#include "workspace/workspace.h"

namespace testsupport
{

// Keep serialized-shape assertions at the same boundary used by remote clients.
inline QVariantList jobJson(const workspace::Workspace& workspace)
{
    QJsonArray rows;
    for (const auto& job : workspace.jobEntries())
        rows.append(job.toJson());
    return rows.toVariantList();
}

inline QVariantList profileJson(const workspace::Workspace& workspace)
{
    QJsonArray rows;
    for (const auto& profile : workspace.profileEntries())
        rows.append(profile.toJson());
    return rows.toVariantList();
}

inline QVariantList measurementJson(const workspace::Workspace& workspace)
{
    QJsonArray rows;
    for (const auto* measurement : workspace.measurements())
        rows.append(measurement->data().toJson());
    return rows.toVariantList();
}

} // namespace testsupport
