#include <QtTest>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickStyle>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QUuid>

#include "measurement/workspace.h"
#include "measurement/worker/workerclient.h"
#include "measurement/worker/workerserver.h"

namespace {

QObject *findVisual(QQuickItem *item, const QString &name)
{
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems()) {
        if (auto *found = findVisual(child, name))
            return found;
    }
    return nullptr;
}

} // namespace

class SessionUiTest : public QObject
{
    Q_OBJECT

private slots:
    void sharedCompanionControls_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::newRow("light") << QString("Light");
        QTest::newRow("dark") << QString("Dark");
    }

    void sharedCompanionControls()
    {
        QFETCH(QString, theme);
        QTemporaryDir directory;
        soundlevel::WorkerServer server(directory.path());
        QCOMPARE(server.start(), soundlevel::WorkerServer::StartResult::Started);
        soundlevel::WorkerClient worker(directory.path(), "must-not-be-launched", {});
        QSignalSpy launches(&worker, &soundlevel::WorkerClient::workerLaunched);
        QSignalSpy stopped(&server, &soundlevel::WorkerServer::shutdownRequested);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("measurementWorker", &worker);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        const auto componentUrl = QUrl::fromLocalFile(QStringLiteral(SOUNDLEVEL_QML_DIRECTORY)).toString();
        const auto qml = QString(
            "import QtQuick\n"
            "import QtQuick.Controls\n"
            "import QtQuick.Controls.Material\n"
            "import \"%1\" as SoundLevel\n"
            "ApplicationWindow { width: 760; height: 540; visible: true; Material.theme: Material.%2\n"
            " Column { width: parent.width\n"
            "  SoundLevel.Companion { objectName: \"first\"; width: parent.width; worker: measurementWorker }\n"
            "  SoundLevel.Companion { objectName: \"second\"; width: parent.width; worker: measurementWorker }\n"
            " }\n"
            "}\n").arg(componentUrl, theme);
        engine.loadData(qml.toUtf8(), QUrl::fromLocalFile(directory.filePath("companion-harness.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *root = engine.rootObjects().first();
        auto *first = root->findChild<QObject *>("first");
        auto *second = root->findChild<QObject *>("second");
        QVERIFY(first);
        QVERIFY(second);
        auto *start = first->findChild<QObject *>("connectCompanion");
        auto *disconnect = first->findChild<QObject *>("disconnectCompanion");
        auto *stop = second->findChild<QObject *>("stopCompanion");
        QVERIFY(start);
        QVERIFY(disconnect);
        QVERIFY(stop);
        QVERIFY(start->property("enabled").toBool());
        QVERIFY(!stop->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
        QTRY_COMPARE(worker.connectionState(), "ready");
        QTRY_VERIFY(stop->property("enabled").toBool());
        QTRY_VERIFY(first->findChild<QObject *>("companionStatus")->property("text").toString().contains("idle"));
        QTRY_VERIFY(second->findChild<QObject *>("companionStatus")->property("text").toString().contains("idle"));
        QCOMPARE(launches.count(), 0);
        const auto instance = worker.status().value("instanceId");
        QVERIFY(QMetaObject::invokeMethod(disconnect, "clicked"));
        QCOMPARE(worker.connectionState(), "disconnected");
        QTRY_VERIFY(!stop->property("enabled").toBool());
        QVERIFY(worker.status().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
        QTRY_COMPARE(worker.connectionState(), "ready");
        QCOMPARE(worker.status().value("instanceId"), instance);
        QVERIFY(QMetaObject::invokeMethod(stop, "clicked"));
        auto *dialog = second->findChild<QObject *>("stopCompanionDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("visible").toBool());
        QCOMPARE(stopped.count(), 0);
        auto *confirmStop = second->findChild<QObject *>("confirmStopCompanion");
        QVERIFY(confirmStop);
        QVERIFY(QMetaObject::invokeMethod(confirmStop, "clicked"));
        QTRY_COMPARE(worker.connectionState(), "disconnected");
        QCOMPARE(stopped.count(), 1);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void preparingAndDocumentingAnExternalCheck()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Test job", "custom"));
        const auto job = workspace.jobs().first().toMap();
        const auto jobId = job.value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "FOH", QUuid::createUuid().toString(),
                                   {{"microphone", "Mic / 123"}, {"interface", "Interface / 456"},
                                    {"calibrator", "Calibrator / 789"}}));

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("measurementWorkspace", &workspace);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        const auto componentUrl = QUrl::fromLocalFile(QStringLiteral(SOUNDLEVEL_QML_DIRECTORY)).toString();
        const auto qml = QString(
            "import QtQuick\n"
            "import QtQuick.Controls\n"
            "import \"%1\" as SoundLevel\n"
            "ApplicationWindow { width: 760; height: 540; visible: true\n"
            "  ScrollView { anchors.fill: parent\n"
            "    SoundLevel.Sessions { width: parent.width; job: measurementWorkspace.jobs[0] }\n"
            "  }\n"
            "}\n").arg(componentUrl);
        engine.loadData(qml.toUtf8(), QUrl::fromLocalFile(directory.filePath("harness.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *root = engine.rootObjects().first();
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(window);
        const auto find = [&](const char *name) {
            const auto objectName = QString::fromLatin1(name);
            if (auto *object = root->findChild<QObject *>(objectName))
                return object;
            return findVisual(window->contentItem(), objectName);
        };
        auto *prepare = find("prepareMeasurement");
        QVERIFY(prepare);
        QVERIFY(prepare->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(prepare, "clicked"));
        QTRY_VERIFY(find("prepareDialog")->property("visible").toBool());
        QVERIFY(find("measurementName")->setProperty("text", "Individual measurement"));
        QVERIFY(find("operatorName")->setProperty("text", "Operator"));
        QVERIFY(QMetaObject::invokeMethod(find("confirmPreparation"), "clicked"));
        QTRY_COMPARE(workspace.sessions().size(), 1);
        QTRY_VERIFY(!find("prepareDialog")->property("visible").toBool());
        QTRY_VERIFY(find("externalPreCheck"));
        QVERIFY(QMetaObject::invokeMethod(find("externalPreCheck"), "clicked"));
        QTRY_VERIFY(find("checkDialog")->property("visible").toBool());
        QVERIFY(find("checkOperator")->setProperty("text", "Operator"));
        QVERIFY(find("measuredDb")->setProperty("text", "94.2"));
        QVERIFY(find("durationSeconds")->setProperty("text", "0.001"));
        QVERIFY(find("stabilityDb")->setProperty("text", "0.05"));
        QVERIFY(find("evidenceReference")->setProperty("text", "External protocol 123"));
        QTRY_VERIFY(find("saveExternalCheck")->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(find("saveExternalCheck"), "clicked"));
        QTRY_VERIFY(!find("checkDialog")->property("visible").toBool());
        const auto point = workspace.sessions().first().toMap().value("points").toList().first().toMap();
        QCOMPARE(point.value("checks").toList().size(), 1);
        QCOMPARE(point.value("preCheckStatus").toString(), "unassessed");
        QCOMPARE(workspace.sessions().first().toMap().value("recording").toBool(), false);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Material");
    SessionUiTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_sessionui.moc"
