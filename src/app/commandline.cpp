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
#include "app/commandline.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QList>
#include <utility>

namespace app
{

namespace
{

constexpr auto workerArgument = "--measurement-worker";

QString usageText()
{
    return QCoreApplication::translate(
        "app::commandLine", "OpenForkMeasure - sound system measurement\n"
                            "\n"
                            "Usage: OpenForkMeasure [options]\n"
                            "\n"
                            "Without --headless the windowed application starts and the remote server\n"
                            "can be started from the Remote settings.\n"
                            "\n"
                            "Options:\n"
                            "  --headless                 Run without a window; only the remote server runs.\n"
                            "  --remote-port <port>       TCP port for the remote server (1-65535).\n"
                            "  --remote-control           Grant paired peers control of measurements.\n"
                            "  --remote-generator         Additionally grant generator control.\n"
                            "  --print-pairing-code       Print the pairing code to standard output.\n"
                            "  --data-dir <path>          Use this directory for settings, workspace and identity.\n"
                            "  -h, --help                 Show this help.\n"
                            "  -v, --version              Show the application version.\n");
}

//! Names of the options in `arguments` without dashes or a value, in either dash form.
//! The value of an option that takes one is skipped, so it is never read as an option.
QList<std::pair<QString, bool>> optionNames(const QStringList& arguments)
{
    QList<std::pair<QString, bool>> names;
    for (int i = 1; i < arguments.size(); ++i) {
        const auto& argument = arguments.at(i);
        if (argument == QLatin1String("--"))
            break;
        if (!argument.startsWith(QLatin1Char('-')) || argument.size() < 2)
            continue;
        const bool longForm = argument.startsWith(QLatin1String("--"));
        const auto name = argument.mid(longForm ? 2 : 1).section(QLatin1Char('='), 0, 0);
        names.append({name, longForm});
        const bool takesValue = name == QLatin1String("remote-port") || name == QLatin1String("data-dir");
        if (takesValue && !argument.contains(QLatin1Char('=')))
            ++i;
    }
    return names;
}

}

bool isHeadlessInvocation(const QStringList& arguments)
{
    for (const auto& [name, longForm] : optionNames(arguments))
        if (name == QLatin1String("headless"))
            return true;
    return false;
}

bool isWindowlessInvocation(const QStringList& arguments)
{
    for (const auto& [name, longForm] : optionNames(arguments)) {
        if (name == QLatin1String("headless") || name == QLatin1String("help") || name == QLatin1String("version") ||
            (!longForm && (name == QLatin1String("h") || name == QLatin1String("v"))))
            return true;
    }
    return false;
}

bool isMeasurementWorkerInvocation(const QStringList& arguments)
{
    return arguments.size() > 1 && arguments.at(1) == QLatin1String(workerArgument);
}

ParseResult parseCommandLine(const QStringList& arguments, Options& options, QString& error, QString& help)
{
    QCommandLineParser parser;
    parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);

    const QCommandLineOption headlessOption(
        "headless",
        QCoreApplication::translate("app::commandLine", "Run without a window; only the remote server runs."));
    const QCommandLineOption portOption(
        "remote-port", QCoreApplication::translate("app::commandLine", "TCP port for the remote server."), "port");
    const QCommandLineOption controlOption(
        "remote-control",
        QCoreApplication::translate("app::commandLine", "Grant paired peers control of measurements."));
    const QCommandLineOption generatorOption(
        "remote-generator", QCoreApplication::translate("app::commandLine", "Additionally grant generator control."));
    const QCommandLineOption pairingOption(
        "print-pairing-code",
        QCoreApplication::translate("app::commandLine", "Print the pairing code to standard output."));
    const QCommandLineOption dataOption(
        "data-dir", QCoreApplication::translate("app::commandLine", "Directory for settings, workspace and identity."),
        "path");

    parser.addOption(headlessOption);
    parser.addOption(portOption);
    parser.addOption(controlOption);
    parser.addOption(generatorOption);
    parser.addOption(pairingOption);
    parser.addOption(dataOption);
    parser.addHelpOption();
    parser.addVersionOption();

    if (!parser.parse(arguments)) {
        error = parser.errorText();
        help = usageText();
        return ParseResult::Error;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        help = usageText();
        return ParseResult::Help;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        help = QCoreApplication::applicationVersion();
        return ParseResult::Help;
    }

    options.headless = parser.isSet(headlessOption);
    options.remoteControl = parser.isSet(controlOption);
    options.remoteGenerator = parser.isSet(generatorOption);
    options.printPairingCode = parser.isSet(pairingOption);
    options.dataDirectory = parser.value(dataOption);

    if (parser.isSet(portOption)) {
        bool ok = false;
        const auto port = parser.value(portOption).toInt(&ok);
        if (!ok || port < 1 || port > 65535) {
            error = QCoreApplication::translate("app::commandLine",
                                                "The remote port must be a number between 1 and 65535.");
            help = usageText();
            return ParseResult::Error;
        }
        options.remotePort = port;
    }

    if (options.remoteGenerator && !options.remoteControl) {
        error = QCoreApplication::translate("app::commandLine", "--remote-generator requires --remote-control.");
        help = usageText();
        return ParseResult::Error;
    }

    // The windowed application starts the server from Remote settings, so these
    // options would be ignored silently.
    if (!options.headless && (options.remoteControl || options.printPairingCode)) {
        error = QCoreApplication::translate(
            "app::commandLine", "--remote-control, --remote-generator and --print-pairing-code require --headless.");
        help = usageText();
        return ParseResult::Error;
    }

    if (!options.dataDirectory.isEmpty() && !QDir(options.dataDirectory).isAbsolute()) {
        error = QCoreApplication::translate("app::commandLine", "--data-dir must be an absolute path.");
        help = usageText();
        return ParseResult::Error;
    }

    return ParseResult::Run;
}

} // namespace app
