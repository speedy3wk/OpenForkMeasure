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
