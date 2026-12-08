#include <QAccessible>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QtTest>
#include "common/appfonts.h"

class DesignUiTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(appfonts::install()); }
    void interactiveControlsHaveFocusAndAccessibility_data();
    void interactiveControlsHaveFocusAndAccessibility();
    void compactControlsAlignAndGrowWithText();
    void checkboxIndicatorFollowsThemeOutsideAppWindow();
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
    auto* item = qobject_cast<QQuickItem*>(object.get());
    QVERIFY(item);
    QVERIFY(item->implicitHeight() >= 0);

    auto* accessible = QAccessible::queryAccessibleInterface(object.get());
    QVERIFY(accessible);
    QCOMPARE(accessible->role(), role);
}

void DesignUiTest::compactControlsAlignAndGrowWithText()
{
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import OpenForkMeasure.Design as Design
        Design.AppWindow {
            Design.Button { objectName: "compactButton"; compact: true; text: "Normalize" }
            Design.ComboBox { objectName: "compactCombo"; compact: true; model: ["Linear"] }
            Design.DoubleSpinBox { objectName: "compactSpin"; value: 0.05 }
            Design.Button { objectName: "standardButton"; text: "Normalize" }
        }
    )",
                      QUrl());
    std::unique_ptr<QObject> window(component.create());
    QVERIFY2(window, qPrintable(component.errorString()));
    auto* button = window->findChild<QQuickItem*>("compactButton");
    auto* combo = window->findChild<QQuickItem*>("compactCombo");
    auto* spin = window->findChild<QQuickItem*>("compactSpin");
    auto* standard = window->findChild<QQuickItem*>("standardButton");
    QVERIFY(button && combo && spin && standard);
    QTRY_COMPARE(button->implicitHeight(), combo->implicitHeight());
    QTRY_COMPARE(button->implicitHeight(), spin->implicitHeight());
    const auto compactHeight = button->implicitHeight();
    QVERIFY(standard->implicitHeight() > compactHeight);

    auto font = window->property("font").value<QFont>();
    font.setPointSize(30);
    QVERIFY(window->setProperty("font", font));
    for (auto* item : {button, combo, spin})
        QTRY_VERIFY(item->implicitHeight() > compactHeight);
}

void DesignUiTest::checkboxIndicatorFollowsThemeOutsideAppWindow()
{
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import OpenForkMeasure.Design as Design
        Item {
            id: fixture
            property bool dark: false
            Binding { target: Design.Theme; property: "dark"; value: fixture.dark }
            Design.CheckBox { objectName: "check"; checked: true }
        }
    )",
                      QUrl());
    std::unique_ptr<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    auto* check = root->findChild<QQuickItem*>("check");
    QVERIFY(check);
    auto* indicator = check->property("indicator").value<QQuickItem*>();
    QVERIFY(indicator);
    QVERIFY(indicator->property("color").value<QColor>().lightnessF() > 0.75);
    QVERIFY(root->setProperty("dark", true));
    QTRY_VERIFY(indicator->property("color").value<QColor>().lightnessF() < 0.25);
}

QTEST_MAIN(DesignUiTest)

#include "tst_designui.moc"
