/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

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

#include "workingfolder.h"
#include <QDir>
#include <QStandardPaths>
#include <QDebug>
#include <QCoreApplication>

namespace {

QString &overrideDirectory()
{
    static QString path;
    return path;
}

}

QString workingfolder::dataDirectory()
{
    return commonPath();
}

void workingfolder::setDataDirectory(const QString &path)
{
    overrideDirectory() = QDir::cleanPath(path);
}

QString workingfolder::instanceLockFilePath()
{
    const auto common = commonPath();
    return common.isEmpty() ? QString() : common + "/instance.lock";
}

QString workingfolder::logFilePath()
{
    auto common = commonPath() ;
    return common.isEmpty() ? "" : common + "/log.txt";
}

QString workingfolder::autosaveFilePath()
{
    auto common = commonPath() ;
    return common.isEmpty() ? "" : common + "/autosave.ofm";
}

QString workingfolder::settingsFilePath()
{
    auto common = commonPath() ;
    return common.isEmpty() ? "" : common + "/settings.sofm";
}

QString workingfolder::commonPath()
{
    // Resolved on every call: the first call can happen before the application
    // and organization names are set, and caching that would freeze a path that
    // differs from the one the rest of the app uses.
    if (!overrideDirectory().isEmpty()) {
        if (!QDir(overrideDirectory()).exists())
            QDir("/").mkpath(overrideDirectory());
        return overrideDirectory();
    }

    auto path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);

    if (path.indexOf(QCoreApplication::applicationName()) == -1) {
        path += "/" + QCoreApplication::applicationName();
    }
    if (!QDir(path).exists()) {
        QDir("/").mkpath(path);
    }

    return path;
}

