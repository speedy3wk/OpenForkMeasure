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
#ifndef APP_INSTANCEGUARD_H
#define APP_INSTANCEGUARD_H

#include <QString>
#include <memory>

class QLockFile;

namespace app {

//! Keeps one application instance per data directory. The windowed application
//! and the headless server share the same workspace, worker and remote identity,
//! so a second instance would corrupt or lock them.
class InstanceGuard
{
public:
    InstanceGuard();
    ~InstanceGuard();

    InstanceGuard(const InstanceGuard &) = delete;
    InstanceGuard &operator=(const InstanceGuard &) = delete;

    //! Acquires the lock. On failure `error` names the owning instance.
    bool acquire(QString &error);
    void release();

private:
    std::unique_ptr<QLockFile> m_lock;
};

} // namespace app

#endif // APP_INSTANCEGUARD_H
