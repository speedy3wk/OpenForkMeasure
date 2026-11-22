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
#ifndef APP_COMMANDLINE_H
#define APP_COMMANDLINE_H

#include <QString>
#include <QStringList>

#include "app/application.h"

namespace app {

enum class ParseResult {
    Run,
    Help,
    Error
};

//! Parses the application arguments into startup options. `error` is set for
//! ParseResult::Error and `help` holds the usage text for ParseResult::Help.
ParseResult parseCommandLine(const QStringList &arguments, Options &options,
                             QString &error, QString &help);

//! True when the arguments start the headless server. Qt parses `-headless` like
//! `--headless`, so both spellings count.
bool isHeadlessInvocation(const QStringList &arguments);

//! True when no window is needed: headless, help or version. Evaluated before the
//! application object exists, so the platform and graphics backend can be chosen.
bool isWindowlessInvocation(const QStringList &arguments);

//! True when the arguments select the internal measurement worker entry point.
bool isMeasurementWorkerInvocation(const QStringList &arguments);

} // namespace app

#endif // APP_COMMANDLINE_H
