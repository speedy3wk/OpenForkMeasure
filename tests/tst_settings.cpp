#include <QtTest>

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include "common/settings.h"
#include "common/workingfolder.h"
#include "testisolation.h"

namespace {

class SettingsTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        testisolation::isolateAppData(testisolation::uniqueName("SettingsTests"));
    }

    void unchangedValueDoesNotRewriteSettingsFile()
    {
        const auto path = workingfolder::settingsFilePath();
        QFile::remove(path);

        Settings settings("settings-test-group");
        QVERIFY(settings.setPersistentValue("key", QVariant(42)));
        const auto firstSize = QFileInfo(path).size();
        QVERIFY(firstSize > 0);
        const auto firstModified = QFileInfo(path).lastModified();

        // Writing the same value again must not touch the file.
        QTest::qWait(1100); // mtime resolution on macOS is 1 second
        QVERIFY(settings.setPersistentValue("key", QVariant(42)));
        QCOMPARE(QFileInfo(path).size(), firstSize);
        QCOMPARE(QFileInfo(path).lastModified(), firstModified);

        // A different value must still be persisted.
        QTest::qWait(1100);
        QVERIFY(settings.setPersistentValue("key", QVariant(43)));
        QVERIFY(QFileInfo(path).size() != firstSize ||
                QFileInfo(path).lastModified() != firstModified);
        QCOMPARE(settings.value("key").toInt(), 43);
        const auto secondModified = QFileInfo(path).lastModified();

        // Writing the same value (43) again must not rewrite.
        QTest::qWait(1100);
        QVERIFY(settings.setPersistentValue("key", QVariant(43)));
        QCOMPARE(QFileInfo(path).lastModified(), secondModified);

        // Writing back the original value (42) is a real change again.
        QTest::qWait(1100);
        QVERIFY(settings.setPersistentValue("key", QVariant(42)));
        QVERIFY(QFileInfo(path).lastModified() != secondModified);
        QCOMPARE(settings.value("key").toInt(), 42);
    }

    void repeatedIdenticalWritesDoNotAccumulateDiskTraffic()
    {
        const auto path = workingfolder::settingsFilePath();
        QFile::remove(path);

        Settings settings("settings-test-group");
        QVERIFY(settings.setPersistentValue("key", QVariant(42)));
        const auto baseSize = QFileInfo(path).size();

        // 1000 identical writes must not grow the file at all.
        for (int i = 0; i < 1000; ++i)
            QVERIFY(settings.setPersistentValue("key", QVariant(42)));

        QCOMPARE(QFileInfo(path).size(), baseSize);
        QCOMPARE(settings.value("key").toInt(), 42);
    }

    void dataDirectoryOverrideRedirectsEveryPath()
    {
        const auto original = workingfolder::dataDirectory();
        QVERIFY(!original.isEmpty());

        QTemporaryDir override;
        QVERIFY(override.isValid());
        const auto target = QDir(override.path()).filePath("custom-data");
        workingfolder::setDataDirectory(target);

        QCOMPARE(workingfolder::dataDirectory(), QDir::cleanPath(target));
        QVERIFY(workingfolder::settingsFilePath().startsWith(QDir::cleanPath(target)));
        QVERIFY(workingfolder::autosaveFilePath().startsWith(QDir::cleanPath(target)));
        QVERIFY(workingfolder::logFilePath().startsWith(QDir::cleanPath(target)));
        QVERIFY(workingfolder::instanceLockFilePath().startsWith(QDir::cleanPath(target)));
        QVERIFY(QDir(target).exists());

        workingfolder::setDataDirectory(QString());
        QCOMPARE(workingfolder::dataDirectory(), original);
    }
};

} // namespace

QTEST_MAIN(SettingsTest)
#include "tst_settings.moc"
