#ifndef REPORT_REPORTFILES_H
#define REPORT_REPORTFILES_H

#include <QString>
#include <functional>

namespace report
{

// Makes one name component usable on every platform: keeps Unicode letters,
// digits, '-', '_' and inner dots, turns whitespace runs and anything else into
// a single '-', avoids Windows device names and limits the UTF-8 size. An empty
// result becomes `fallback`.
QString sanitizeFileName(const QString& name, const QString& fallback, int maxBytes = 80);

// True when `name` is already a single safe file name component.
bool isSafeFileName(const QString& name);

// "<job>_<measurement>_<yyyyMMdd-HHmm>Z[_<suffix>]" from the export's ISO creation time in UTC.
QString reportBaseName(const QString& jobName, const QString& measurementName, const QString& createdUtc,
                       const QString& suffix = {});

// Tries `base`, then `base-2`, `base-3` ... below `parent` until `claim` takes the
// path. `claim` must fail without side effects when the path exists. Returns the
// claimed path or an empty string.
QString claimUniqueDirectory(const QString& parent, const QString& base,
                             const std::function<bool(const QString& path)>& claim);

// POSIX: directories 0755 and files 0644 for the whole tree; `failedPath` names the
// entry that could not be changed. No-op on Windows.
bool applyPublishPermissions(const QString& root, QString& failedPath);

} // namespace report

#endif
