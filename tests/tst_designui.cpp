#include <QAccessible>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QtTest>

class DesignUiTest : public QObject
{
    Q_OBJECT

private slots:
    void interactiveControlsHaveFocusAndAccessibility_data();
    void interactiveControlsHaveFocusAndAccessibility();
};

void DesignUiTest::interactiveControlsHaveFocusAndAccessibility_data()
{
    QTest::addColumn<QString>("type");
    QTest::addColumn<QAccessible::Role>("role");

    QTest::newRow("button") << QStringLiteral("Button") << QAccessible::Button;
    QTest::newRow("tool-button") << QStringLiteral("ToolButton") << QAccessible::Button;
    QTest::newRow("check-box") << QStringLiteral("CheckBox") << QAccessible::CheckBox;
    QTest::newRow("switch") << QStringLiteral("Switch") << QAccessible::CheckBox;
    QTest::newRow("combo-box") << QStringLiteral("ComboBox") << QAccessible::ComboBox;
    QTest::newRow("spin-box") << QStringLiteral("SpinBox") << QAccessible::SpinBox;
    QTest::newRow("double-spin-box") << QStringLiteral("DoubleSpinBox") << QAccessible::SpinBox;
    QTest::newRow("text-field") << QStringLiteral("TextField") << QAccessible::EditableText;
    QTest::newRow("text-area") << QStringLiteral("TextArea") << QAccessible::EditableText;
    QTest::newRow("search-field") << QStringLiteral("SearchField") << QAccessible::EditableText;
    QTest::newRow("menu-item") << QStringLiteral("MenuItem") << QAccessible::MenuItem;
}

void DesignUiTest::interactiveControlsHaveFocusAndAccessibility()
{
    QFETCH(QString, type);
    QFETCH(QAccessible::Role, role);

    QQmlEngine engine;
    QQmlComponent component(&engine, "OpenForkMeasure.Design", type);
    std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));

    QVERIFY(object->property("activeFocusOnTab").toBool());
    auto *item = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(item);
    QVERIFY(item->implicitHeight() >= 0);

    auto *accessible = QAccessible::queryAccessibleInterface(object.get());
    QVERIFY(accessible);
    QCOMPARE(accessible->role(), role);
}

QTEST_MAIN(DesignUiTest)

#include "tst_designui.moc"
