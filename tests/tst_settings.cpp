#include <QtTest>

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include "common/settings.h"
#include "common/workingfolder.h"

namespace {

class SettingsTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // The Settings singleton persists to the real settings.sosm. Back it
        // up and restore it afterwards so the test never touches the user's
        // configuration.
        const auto path = workingfolder::settingsFilePath();
        if (QFileInfo::exists(path))
            m_backup = QFile::copy(path, path + ".settings-test-backup");
    }

    void cleanupTestCase()
    {
        const auto path = workingfolder::settingsFilePath();
        if (m_backup) {
            QFile::remove(path);
            QFile::rename(path + ".settings-test-backup", path);
        } else {
            QFile::remove(path);
        }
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

private:
    bool m_backup = false;
};

} // namespace

QTEST_MAIN(SettingsTest)
#include "tst_settings.moc"
