#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>
#include <QString>
#include <QUuid>

namespace testisolation
{

inline QString& isolatedPath()
{
    static QString path;
    return path;
}

inline void removeIsolatedPath()
{
    // Only ever delete below Qt's test-mode location, never real user data.
    const auto& path = isolatedPath();
    if (path.contains(QStringLiteral("qttest"), Qt::CaseInsensitive))
        QDir(path).removeRecursively();
}

// Redirects the application data folder (settings, autosave, remote state) to
// Qt's test location under a unique name, so tests never touch the real
// folders. Call before the first use of workingfolder. The folder is removed
// when the process exits unless removeAtExit is false.
inline QString isolateAppData(const QString& name, bool removeAtExit = true)
{
    QCoreApplication::setOrganizationName(QStringLiteral("OpenForkMeasureTests"));
    QCoreApplication::setApplicationName(name);
    QStandardPaths::setTestModeEnabled(true);
    isolatedPath() = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (removeAtExit)
        qAddPostRoutine(removeIsolatedPath);
    return isolatedPath();
}

inline QString uniqueName(const QString& prefix)
{
    return prefix + QLatin1Char('-') + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

} // namespace testisolation
