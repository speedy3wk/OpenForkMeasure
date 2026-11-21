#include <QtTest>
#include <QStandardPaths>

#include "common/settings.h"
#include "common/shortcutregistry.h"
#include "testisolation.h"

class ShortcutRegistryTest : public QObject
{
    Q_OBJECT

private:
    static QStringList sequences(const ShortcutRegistry &registry, const QString &id)
    {
        return registry.sequences().value(id).toStringList();
    }

private slots:
    void initTestCase()
    {
        testisolation::isolateAppData(testisolation::uniqueName("ShortcutRegistryTests"));
    }

    void defaultsDoNotCollideWithinOverlappingScopes()
    {
        ShortcutRegistry registry(nullptr);
        const auto actions = registry.actions();
        for (int i = 0; i < actions.size(); ++i) {
            const auto a = actions[i].toMap();
            for (int j = i + 1; j < actions.size(); ++j) {
                const auto b = actions[j].toMap();
                const auto scopeA = a["scope"].toInt();
                const auto scopeB = b["scope"].toInt();
                if (scopeA != scopeB && scopeA != ShortcutRegistry::Global && scopeB != ShortcutRegistry::Global)
                    continue;
                for (const auto &sequence : a["sequences"].toStringList())
                    QVERIFY2(!b["sequences"].toStringList().contains(sequence),
                             qPrintable(a["id"].toString() + " and " + b["id"].toString() + " share " + sequence));
            }
        }
    }

    void validateRejectsReservedAndUnmodifiedKeys()
    {
        ShortcutRegistry registry(nullptr);
        QVERIFY(!registry.validate(QKeySequence(QKeySequence::Copy).toString(QKeySequence::PortableText)).isEmpty());
        QVERIFY(!registry.validate("Alt+X").isEmpty());
        QVERIFY(!registry.validate("Shift+A").isEmpty());
        QVERIFY(!registry.validate("Ctrl+A, Ctrl+B").isEmpty());
        QVERIFY(registry.validate("F5").isEmpty());
        QVERIFY(registry.validate("Ctrl+Shift+J").isEmpty());
        QVERIFY(!registry.assign("view.toggleMode", "Alt+X"));
        QCOMPARE(sequences(registry, "view.toggleMode"), QStringList{"Ctrl+Shift+M"});
    }

    void assignMovesSequenceOnlyWithinOverlappingScopes()
    {
        ShortcutRegistry registry(nullptr);
        QCOMPARE(registry.conflict("analysis.layout1", "Ctrl+Shift+M"), QString("view.toggleMode"));
        QVERIFY(registry.assign("analysis.layout1", "Ctrl+Shift+M"));
        QCOMPARE(sequences(registry, "analysis.layout1"), QStringList{"Ctrl+Shift+M"});
        QVERIFY(sequences(registry, "view.toggleMode").isEmpty());

        QVERIFY(registry.conflict("measurements.newWindow", "Ctrl+L").isEmpty());
        QVERIFY(registry.assign("measurements.newWindow", "Ctrl+L"));
        QCOMPARE(sequences(registry, "measurements.newWindow"), QStringList{"Ctrl+L"});
        QCOMPARE(sequences(registry, "analysis.addStandardLine"), QStringList{"Ctrl+L"});
    }

    void resetReclaimsDefaultAndResetAllRestores()
    {
        ShortcutRegistry registry(nullptr);
        QVERIFY(registry.assign("analysis.layout1", "Ctrl+2"));
        QVERIFY(sequences(registry, "analysis.layout2").isEmpty());
        QVERIFY(registry.reset("analysis.layout2"));
        QCOMPARE(sequences(registry, "analysis.layout2"), QStringList{"Ctrl+2"});
        QVERIFY(sequences(registry, "analysis.layout1").isEmpty());

        QVERIFY(registry.clear("view.toggleAppearance"));
        registry.resetAll();
        QCOMPARE(sequences(registry, "analysis.layout1"), QStringList{"Ctrl+1"});
        QCOMPARE(sequences(registry, "view.toggleAppearance"), QStringList{"Ctrl+D"});
        for (const auto &action : registry.actions())
            QVERIFY(!action.toMap()["overridden"].toBool());
    }

    void overridesPersistAcrossInstances()
    {
        Settings root;
        auto *settings = root.getGroup("shortcutRegistryTest");
        settings->setValue("overrides", QVariantMap());
        {
            ShortcutRegistry registry(settings);
            QVERIFY(registry.assign("view.toggleAppearance", "Ctrl+Shift+M"));
            QVERIFY(registry.clear("analysis.calculator"));
        }
        ShortcutRegistry restored(settings);
        QCOMPARE(sequences(restored, "view.toggleAppearance"), QStringList{"Ctrl+Shift+M"});
        QVERIFY(sequences(restored, "view.toggleMode").isEmpty());
        QVERIFY(sequences(restored, "analysis.calculator").isEmpty());
        QCOMPARE(sequences(restored, "analysis.layout1"), QStringList{"Ctrl+1"});
        restored.resetAll();
        QVERIFY(settings->value("overrides").toMap().isEmpty());
    }
};

QTEST_MAIN(ShortcutRegistryTest)
#include "tst_shortcutregistry.moc"
