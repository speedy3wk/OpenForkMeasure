/**
 *  OpenForkMeasure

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
#include "app/instanceguard.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>

#include "common/workingfolder.h"

namespace app
{

InstanceGuard::InstanceGuard() = default;
InstanceGuard::~InstanceGuard() = default;

bool InstanceGuard::acquire(QString& error)
{
    const auto path = workingfolder::instanceLockFilePath();
    if (path.isEmpty()) {
        error =
            QCoreApplication::translate("app::InstanceGuard", "The private application data directory is unavailable.");
        return false;
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        error = QCoreApplication::translate("app::InstanceGuard", "Cannot create the application data directory.");
        return false;
    }

    m_lock = std::make_unique<QLockFile>(path);
    // A stale lock from a crashed process is reclaimed; a live owner is not.
    m_lock->setStaleLockTime(0);
    if (m_lock->tryLock(0))
        return true;

    if (m_lock->error() == QLockFile::LockFailedError) {
        qint64 pid = 0;
        QString hostname, applicationName;
        if (m_lock->getLockInfo(&pid, &hostname, &applicationName)) {
            error =
                QCoreApplication::translate(
                    "app::InstanceGuard", "OpenForkMeasure is already running for this data directory (process %1), "
                                          "possibly as the headless server. Stop it before starting another instance.")
                    .arg(pid);
        } else {
            error = QCoreApplication::translate("app::InstanceGuard",
                                                "OpenForkMeasure is already running for this data directory.");
        }
    } else {
        error = QCoreApplication::translate("app::InstanceGuard", "Cannot create the instance lock: %1")
                    .arg(m_lock->error() == QLockFile::PermissionError
                             ? QCoreApplication::translate("app::InstanceGuard", "permission denied")
                             : QCoreApplication::translate("app::InstanceGuard", "unknown error"));
    }
    m_lock.reset();
    return false;
}

void InstanceGuard::release()
{
    if (!m_lock)
        return;
    m_lock->unlock();
    m_lock.reset();
}

} // namespace app
