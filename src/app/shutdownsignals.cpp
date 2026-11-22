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
#include "app/shutdownsignals.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QSocketNotifier>
#include <atomic>
#include <csignal>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace app {

namespace {

std::atomic<ShutdownSignals *> activeInstance{nullptr};

#ifdef Q_OS_WIN

BOOL WINAPI consoleHandler(DWORD type)
{
    // Runs on its own thread, so queueing into the GUI thread is safe.
    auto *instance = activeInstance.load();
    if (!instance)
        return FALSE;
    const int signal = type == CTRL_C_EVENT ? SIGINT : SIGTERM;
    QMetaObject::invokeMethod(instance, [instance, signal]() { instance->raise(signal); },
                              Qt::QueuedConnection);
    return TRUE;
}

#else

int pipeDescriptors[2] = {-1, -1};

void posixHandler(int signal)
{
    // Only async-signal-safe calls: forward the number to the event loop.
    const auto value = static_cast<char>(signal);
    const auto written = ::write(pipeDescriptors[1], &value, sizeof(value));
    Q_UNUSED(written);
}

#endif

}

ShutdownSignals::ShutdownSignals(QObject *parent) : QObject(parent)
{
    Q_ASSERT(!activeInstance.load());
    activeInstance = this;
#ifdef Q_OS_WIN
    SetConsoleCtrlHandler(consoleHandler, TRUE);
#else
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, pipeDescriptors) != 0)
        return;
    m_notifier = new QSocketNotifier(pipeDescriptors[0], QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &ShutdownSignals::handlePipe);

    struct sigaction action {};
    action.sa_handler = posixHandler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);
#endif
}

ShutdownSignals::~ShutdownSignals()
{
#ifdef Q_OS_WIN
    SetConsoleCtrlHandler(consoleHandler, FALSE);
#else
    signal(SIGINT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    if (pipeDescriptors[0] >= 0) {
        ::close(pipeDescriptors[0]);
        ::close(pipeDescriptors[1]);
        pipeDescriptors[0] = pipeDescriptors[1] = -1;
    }
#endif
    activeInstance = nullptr;
}

void ShutdownSignals::raise(int signal)
{
    handleReceived(signal);
}

void ShutdownSignals::handlePipe()
{
#ifndef Q_OS_WIN
    m_notifier->setEnabled(false);
    char value = 0;
    const auto read = ::read(pipeDescriptors[0], &value, sizeof(value));
    m_notifier->setEnabled(true);
    if (read == sizeof(value))
        handleReceived(value);
#endif
}

void ShutdownSignals::handleReceived(int signal)
{
    if (m_received == 0)
        m_received = signal;
    QCoreApplication::quit();
}

} // namespace app
