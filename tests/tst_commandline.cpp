#include <QtTest>
#include <csignal>

#include <QDir>
#include <QLockFile>
#include <QTemporaryDir>

#include "app/commandline.h"
#include "app/instanceguard.h"
#include "app/shutdownsignals.h"
#include "common/workingfolder.h"
#include "testisolation.h"

namespace {

class CommandLineTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        testisolation::isolateAppData(testisolation::uniqueName("CommandLineTests"));
        QCoreApplication::setApplicationVersion("1.2.3");
    }

    void defaultsToWindowedRun()
    {
        app::Options options;
        QString error, help;
        QCOMPARE(app::parseCommandLine({"OpenForkMeasure"}, options, error, help), app::ParseResult::Run);
        QVERIFY(error.isEmpty());
        QVERIFY(!options.headless);
        QVERIFY(!options.remoteControl);
        QVERIFY(!options.remoteGenerator);
        QVERIFY(!options.printPairingCode);
        QCOMPARE(options.remotePort, 0);
        QVERIFY(options.dataDirectory.isEmpty());
    }

    void parsesHeadlessServerOptions()
    {
        app::Options options;
        QString error, help;
        const QStringList arguments{"OpenForkMeasure", "--headless", "--remote-port", "49010",
                                    "--remote-control", "--remote-generator", "--print-pairing-code",
                                    "--data-dir", "/tmp/ofm-data"};
        QCOMPARE(app::parseCommandLine(arguments, options, error, help), app::ParseResult::Run);
        QVERIFY(error.isEmpty());
        QVERIFY(options.headless);
        QVERIFY(options.remoteControl);
        QVERIFY(options.remoteGenerator);
        QVERIFY(options.printPairingCode);
        QCOMPARE(options.remotePort, 49010);
        QCOMPARE(options.dataDirectory, QStringLiteral("/tmp/ofm-data"));
    }

    void rejectsOutOfRangePort()
    {
        for (const auto &port : {QStringLiteral("0"), QStringLiteral("65536"), QStringLiteral("abc")}) {
            app::Options options;
            QString error, help;
            QCOMPARE(app::parseCommandLine({"OpenForkMeasure", "--remote-port", port}, options, error, help),
                     app::ParseResult::Error);
            QVERIFY(!error.isEmpty());
        }
    }

    void rejectsGeneratorGrantWithoutControl()
    {
        app::Options options;
        QString error, help;
        QCOMPARE(app::parseCommandLine({"OpenForkMeasure", "--remote-generator"}, options, error, help),
                 app::ParseResult::Error);
        QVERIFY(error.contains("--remote-control"));
    }

    void rejectsRelativeDataDirectory()
    {
        app::Options options;
        QString error, help;
        QCOMPARE(app::parseCommandLine({"OpenForkMeasure", "--data-dir", "relative/path"}, options, error, help),
                 app::ParseResult::Error);
        QVERIFY(!error.isEmpty());
    }

    void reportsHelpAndVersion()
    {
        app::Options options;
        QString error, help;
        QCOMPARE(app::parseCommandLine({"OpenForkMeasure", "--help"}, options, error, help),
                 app::ParseResult::Help);
        QVERIFY(help.contains("--headless"));

        QCOMPARE(app::parseCommandLine({"OpenForkMeasure", "--version"}, options, error, help),
                 app::ParseResult::Help);
        QCOMPARE(help, QStringLiteral("1.2.3"));
    }

    void recognisesWorkerInvocation()
    {
        QVERIFY(app::isMeasurementWorkerInvocation({"OpenForkMeasure", "--measurement-worker"}));
        QVERIFY(!app::isMeasurementWorkerInvocation({"OpenForkMeasure"}));
        QVERIFY(!app::isMeasurementWorkerInvocation({"OpenForkMeasure", "--headless"}));
    }

    void rejectsServerOptionsWithoutHeadless()
    {
        for (const auto &option : {QStringLiteral("--remote-control"), QStringLiteral("--print-pairing-code")}) {
            app::Options options;
            QString error, help;
            QCOMPARE(app::parseCommandLine({"OpenForkMeasure", option}, options, error, help),
                     app::ParseResult::Error);
            QVERIFY2(error.contains("--headless"), qPrintable(error));
        }
        // The port and data directory also configure the windowed application.
        app::Options options;
        QString error, help;
        QCOMPARE(app::parseCommandLine({"OpenForkMeasure", "--remote-port", "49010"}, options, error, help),
                 app::ParseResult::Run);
    }

    void windowlessInvocationAcceptsBothDashForms()
    {
        // Qt parses -headless like --headless, so the display and graphics decision must too.
        for (const auto &argument : {"--headless", "-headless", "--help", "-help", "-h", "--version", "-version", "-v"})
            QVERIFY2(app::isWindowlessInvocation({"OpenForkMeasure", argument}), argument);
        QVERIFY(app::isHeadlessInvocation({"OpenForkMeasure", "-headless"}));
        QVERIFY(app::isHeadlessInvocation({"OpenForkMeasure", "--remote-port", "49010", "--headless"}));
        QVERIFY(!app::isHeadlessInvocation({"OpenForkMeasure", "--help"}));
        QVERIFY(!app::isWindowlessInvocation({"OpenForkMeasure"}));
        QVERIFY(!app::isWindowlessInvocation({"OpenForkMeasure", "--remote-port", "49010"}));
        // A value that looks like an option is not one, and "--" ends the options.
        QVERIFY(!app::isWindowlessInvocation({"OpenForkMeasure", "--data-dir", "-h"}));
        QVERIFY(!app::isWindowlessInvocation({"OpenForkMeasure", "--", "--headless"}));
        QVERIFY(app::isWindowlessInvocation({"OpenForkMeasure", "--data-dir=/tmp/x", "--headless"}));
    }

    void instanceGuardRejectsSecondOwner()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        workingfolder::setDataDirectory(QDir(directory.path()).filePath("guard"));

        app::InstanceGuard first;
        QString error;
        QVERIFY2(first.acquire(error), qPrintable(error));

        app::InstanceGuard second;
        QVERIFY(!second.acquire(error));
        QVERIFY(error.contains("already running"));

        first.release();
        QVERIFY2(second.acquire(error), qPrintable(error));
        second.release();

        workingfolder::setDataDirectory(QString());
    }

    void shutdownSignalEndsEventLoop()
    {
        app::ShutdownSignals shutdown;
#ifdef Q_OS_WIN
        QTimer::singleShot(0, [&shutdown]() { shutdown.raise(SIGTERM); });
#else
        // The real signal goes through the handler and the self-pipe.
        QTimer::singleShot(0, []() { ::raise(SIGTERM); });
#endif
        QTimer::singleShot(5000, []() { QCoreApplication::exit(-1); });
        QCOMPARE(QCoreApplication::exec(), 0);
        QCOMPARE(shutdown.receivedSignal(), int(SIGTERM));
    }
};

} // namespace

QTEST_GUILESS_MAIN(CommandLineTest)
#include "tst_commandline.moc"
