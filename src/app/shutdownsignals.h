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
#ifndef APP_SHUTDOWNSIGNALS_H
#define APP_SHUTDOWNSIGNALS_H

#include <QObject>

class QSocketNotifier;

namespace app
{

//! Turns SIGINT/SIGTERM (console Ctrl+C, Ctrl+Break and close on Windows) into
//! QCoreApplication::quit(), so the event loop returns and every service is
//! destroyed normally. Only one instance may exist.
class ShutdownSignals : public QObject
{
    Q_OBJECT

public:
    explicit ShutdownSignals(QObject* parent = nullptr);
    ~ShutdownSignals() override;

    //! Signal that ended the run, or 0 when none was received.
    int receivedSignal() const { return m_received; }

    //! Delivers `signal` as if the OS had sent it. Used by tests.
    void raise(int signal);

private slots:
    void handlePipe();

private:
    void handleReceived(int signal);

    QSocketNotifier* m_notifier = nullptr;
    int m_received = 0;
};

} // namespace app

#endif // APP_SHUTDOWNSIGNALS_H
