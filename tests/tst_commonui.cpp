/**
 *  OpenForkMeasure
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include <QtTest>
#include <QApplication>
#include <QColor>
#include <QDir>
#include <QFontMetricsF>
#include <QJSValue>
#include <QLocale>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStringListModel>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

#include "common/notifier.h"
#include "common/appfonts.h"
#include "common/qmlservices.h"
#include "common/settings.h"
#include "common/shortcutregistry.h"
#include "common/workingfolder.h"
#include "source/group.h"
#include "source/inputsource.h"
#include "source/sourcelist.h"
#include "testisolation.h"
#include "testqmlhelpers.h"
#include "testqmlservices.h"

using namespace TestQmlHelpers;

// Shared UI components: the properties bar, dropdowns, numeric tiles, the
// floating point editors, the color picker and the source group indicators.
class CommonUiTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        qrcPrefix() = QStringLiteral("tst_commonui");
        testisolation::isolateAppData("tst_commonui");
        static ShortcutRegistry shortcutRegistry(nullptr);
        ShortcutRegistry::setInstance(&shortcutRegistry);
        qmlRegisterAnonymousType<NumericMeterFixture>("TestFixtures", 1);
    }

    // Settings are shared by the whole process; a chart layout saved by one
    // test must not decide the factory defaults of the next.
    void init()
    {
        QSettings settings(workingfolder::settingsFilePath(), QSettings::IniFormat);
        settings.remove("qmlTest/services/measurement");
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
    }

    void menuWidthFollowsTextAndDynamicEntries()
    {
        QQmlEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic as Controls
            import OpenForkMeasure.Design as Design
            Window {
                width: 1200; height: 800
                property Design.MenuItem addedItem
                function appendEntry(): void {
                    addedItem = extraEntry.createObject(menu.contentItem);
                    menu.addItem(addedItem);
                }
                function removeEntry(): void {
                    menu.removeItem(addedItem);
                    addedItem.destroy();
                    addedItem = null;
                }
                Component {
                    id: extraEntry
                    Design.MenuItem { text: "A dynamically inserted menu entry with a much longer title" }
                }
                Design.Menu {
                    id: menu
                    objectName: "menu"
                    popupType: Controls.Popup.Item
                    Design.MenuItem { objectName: "entry"; text: "Update Selected Layout..." }
                }
            }
        )",
                          inlineUrl("MenuSizing.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        auto* menu = root->findChild<QObject*>("menu");
        auto* entry = root->findChild<QQuickItem*>("entry");
        QVERIFY(window && menu && entry);
        window->show();
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("availableWidth").toReal() >= entry->implicitWidth());
        const auto initialWidth = menu->property("width").toReal();

        QVERIFY(entry->setProperty("text", QStringLiteral("A substantially longer translated menu entry")));
        QTRY_VERIFY(menu->property("width").toReal() > initialWidth);
        QTRY_VERIFY(menu->property("availableWidth").toReal() >= entry->implicitWidth());
        QVERIFY(entry->setProperty("text", QStringLiteral("Update Selected Layout...")));
        QTRY_COMPARE(menu->property("width").toReal(), initialWidth);

        QVERIFY(QMetaObject::invokeMethod(root.get(), "appendEntry"));
        QTRY_VERIFY(menu->property("width").toReal() > initialWidth);
        auto* added = root->property("addedItem").value<QQuickItem*>();
        QVERIFY(added);
        QTRY_VERIFY(menu->property("availableWidth").toReal() >= added->implicitWidth());
        QVERIFY(QMetaObject::invokeMethod(root.get(), "removeEntry"));
        QTRY_COMPARE(menu->property("width").toReal(), initialWidth);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void menuWidthIncludesShortcutsAndSubmenuArrow()
    {
        QQmlEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic as Controls
            import OpenForkMeasure.App as App
            import OpenForkMeasure.Design as Design
            Window {
                width: 1200; height: 800
                Design.Menu {
                    objectName: "menu"
                    popupType: Controls.Popup.Item
                    App.ActionMenuItem {
                        objectName: "entry"
                        action: Controls.Action { text: "Add Standard Line"; shortcut: "Ctrl+Shift+L" }
                    }
                    Design.Menu {
                        title: "Recent Projects With A Longer Translated Title"
                        Design.MenuItem { text: "Clear Menu" }
                    }
                }
            }
        )",
                          inlineUrl("ActionMenuSizing.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        auto* menu = root->findChild<QObject*>("menu");
        auto* entry = root->findChild<QQuickItem*>("entry");
        QVERIFY(window && menu && entry);
        QVERIFY(!entry->property("shortcutText").toString().isEmpty());
        window->show();
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        auto* content = entry->property("contentItem").value<QQuickItem*>();
        QVERIFY(content);
        QTRY_VERIFY(content->width() >= content->implicitWidth());

        QQuickItem* submenuEntry = nullptr;
        QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, submenuEntry), Q_ARG(int, 1)));
        QVERIFY(submenuEntry);
        auto* submenuContent = submenuEntry->property("contentItem").value<QQuickItem*>();
        auto* arrow = submenuEntry->property("arrow").value<QQuickItem*>();
        QVERIFY(submenuContent && arrow);
        QTRY_VERIFY(submenuContent->width() >= submenuContent->implicitWidth());
        QTRY_VERIFY(submenuContent->x() + submenuContent->width() - submenuContent->property("rightPadding").toReal() <=
                    arrow->x());

        const auto initialWidth = menu->property("width").toReal();
        auto font = entry->property("font").value<QFont>();
        font.setPointSize(30);
        QVERIFY(entry->setProperty("font", font));
        QTRY_VERIFY(menu->property("width").toReal() > initialWidth);
        QTRY_VERIFY(content->width() >= content->implicitWidth());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void collapsedPropertiesKeepPanelAndRestoreHeight()
    {
        QObject plot;
        plot.setObjectName("plot");
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent panel(&engine);
        panel.setData(R"(
            import QtQuick
            Item {
                property var dataObject
                objectName: "plotProperties"
            }
        )",
                      inlineUrl("Properties.qml"));
        QVERIFY2(panel.isReady(), qPrintable(panel.errorString()));
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Elements as Elements
            ApplicationWindow {
                width: 900; height: 600
                SplitView {
                    anchors.fill: parent
                    orientation: Qt.Vertical
                    Item { SplitView.fillHeight: true }
                    Elements.PropertiesBar {
                        objectName: "propertiesBar"
                        SplitView.minimumHeight: collapsed ? collapsedHeight : 140
                        SplitView.preferredHeight: 220
                        SplitView.maximumHeight: collapsed ? collapsedHeight : 400
                    }
                }
            }
        )",
                          inlineUrl("CollapsiblePropertiesTest.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* bar = qobject_cast<QQuickItem*>(root->findChild<QObject*>("propertiesBar"));
        QVERIFY(bar);
        QTRY_COMPARE(bar->height(), 220.0);
        QVERIFY(QMetaObject::invokeMethod(bar, "open", Q_ARG(QVariant, QVariant::fromValue<QObject*>(&plot)),
                                          Q_ARG(QVariant, QVariant::fromValue<QObject*>(&panel))));
        QPointer<QQuickItem> plotPanel =
            qobject_cast<QQuickItem*>(findVisual(window->contentItem(), "plotProperties", true));
        QTRY_VERIFY(plotPanel);

        auto* toggle = qobject_cast<QQuickItem*>(findVisual(bar, "propertiesCollapseToggle", true));
        QVERIFY(toggle);
        const auto clickToggle = [&] {
            QTest::mouseClick(window, Qt::LeftButton, {},
                              toggle->mapToScene(QPointF(toggle->width() / 2, toggle->height() / 2)).toPoint());
        };
        clickToggle();
        QTRY_VERIFY(bar->property("collapsed").toBool());
        QTRY_COMPARE(bar->height(), bar->property("collapsedHeight").toReal());
        QVERIFY(plotPanel);
        QVERIFY(!plotPanel->isVisible());
        QCOMPARE(bar->property("currentObject").value<QObject*>(), &plot);

        clickToggle();
        QTRY_VERIFY(!bar->property("collapsed").toBool());
        QTRY_COMPARE(bar->height(), 220.0);
        QTRY_VERIFY(plotPanel && plotPanel->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }


    void switchingPropertiesReplacesPlaceholder()
    {
        QObject plot;
        plot.setObjectName("plot");
        QObject measurement;
        measurement.setObjectName("measurement");
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent panel(&engine);
        panel.setData(R"(
            import QtQuick
            Item {
                property var dataObject
                objectName: (dataObject ? dataObject.objectName : "calculator") + "Properties"
            }
        )",
                      inlineUrl("Properties.qml"));
        QVERIFY2(panel.isReady(), qPrintable(panel.errorString()));
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Elements as Elements
            ApplicationWindow {
                width: 900; height: 200
                Elements.PropertiesBar {
                    objectName: "propertiesBar"
                    anchors.fill: parent
                }
            }
        )",
                          inlineUrl("PropertiesBarTest.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->show();
        auto* bar = root->findChild<QObject*>("propertiesBar");
        QVERIFY(bar);
        QPointer<QQuickItem> placeholder =
            qobject_cast<QQuickItem*>(findVisual(window->contentItem(), "propertiesPlaceholder", true));
        QVERIFY(placeholder);
        QTRY_VERIFY(placeholder->isVisible());
        const auto open = [&](QObject* source) {
            return QMetaObject::invokeMethod(bar, "open", Q_ARG(QVariant, QVariant::fromValue(source)),
                                             Q_ARG(QVariant, QVariant::fromValue<QObject*>(&panel)));
        };
        QVERIFY(open(&plot));
        QTRY_VERIFY(findVisual(window->contentItem(), "plotProperties", true));
        QTRY_VERIFY(!placeholder->isVisible());
        QPointer<QQuickItem> plotPanel =
            qobject_cast<QQuickItem*>(findVisual(window->contentItem(), "plotProperties", true));
        QVERIFY(open(&measurement));
        QTRY_VERIFY(findVisual(window->contentItem(), "measurementProperties", true));
        QTRY_VERIFY(plotPanel.isNull());
        QVERIFY(!findVisual(window->contentItem(), "propertiesPlaceholder", true));
        QPointer<QQuickItem> measurementPanel =
            qobject_cast<QQuickItem*>(findVisual(window->contentItem(), "measurementProperties", true));
        QVERIFY(open(&plot));
        QTRY_VERIFY(findVisual(window->contentItem(), "plotProperties", true));
        QTRY_VERIFY(measurementPanel.isNull());
        for (int attempt = 0; attempt < 3; ++attempt) {
            QVERIFY(QMetaObject::invokeMethod(bar, "reset"));
            QVERIFY(open(&measurement));
            QVERIFY(open(&plot));
            QTRY_VERIFY(findVisual(window->contentItem(), "plotProperties", true));
            QTRY_VERIFY(!findVisual(window->contentItem(), "propertiesPlaceholder", true));
            QTRY_VERIFY(!findVisual(window->contentItem(), "measurementProperties", true));
        }
        QVERIFY(QMetaObject::invokeMethod(bar, "reset"));
        QTRY_VERIFY(!findVisual(window->contentItem(), "plotProperties", true));
        QTRY_VERIFY(placeholder->isVisible());
        QVERIFY(open(nullptr));
        QTRY_VERIFY(findVisual(window->contentItem(), "calculatorProperties", true));
        QVERIFY(!placeholder->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }


    void dropdownSelectionRemainsReadable_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("roleModel");
        for (const bool dark : {false, true})
            for (const bool roleModel : {false, true})
                QTest::newRow(
                    qPrintable(QString("%1-%2").arg(dark ? "dark" : "light", roleModel ? "roles" : "strings")))
                    << dark << roleModel;
    }

    void dropdownSelectionRemainsReadable()
    {
        QFETCH(bool, dark);
        QFETCH(bool, roleModel);
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(dark);
        provideTestTheme(engine, dark);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Design as Design
            ApplicationWindow {
                id: testWindow
                width: 400; height: 300
                property var options
                property string optionRole
                Design.ComboBox {
                    objectName: "dropdown"
                    anchors.centerIn: parent
                    width: 180
                    model: testWindow.options
                    textRole: testWindow.optionRole
                    currentIndex: 1
                }
            }
        )",
                          inlineUrl("DropdownTest.qml"));
        QVariant options = QStringList{"5 min", "30 min", "Full archive"};
        if (roleModel)
            options = QVariantList{QVariantMap{{"title", "5 min"}}, QVariantMap{{"title", "30 min"}},
                                   QVariantMap{{"title", "Full archive"}}};
        std::unique_ptr<QObject> root(
            component.createWithInitialProperties({{"options", options}, {"optionRole", roleModel ? "title" : ""}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->show();
        auto* dropdown = root->findChild<QObject*>("dropdown");
        QVERIFY(dropdown);
        auto* popup = dropdown->property("popup").value<QObject*>();
        QVERIFY(popup);
        QSignalSpy frames(window, &QQuickWindow::frameSwapped);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_VERIFY(frames.count() > 0);
        QTRY_VERIFY(findVisual(window->contentItem(), "comboBoxOption-1", true));
        auto* selected = findVisual(window->contentItem(), "comboBoxOption-1", true);
        QVERIFY(selected->property("highlighted").toBool());
        auto* text = selected->findChild<QObject*>("comboBoxOptionText");
        auto* background = selected->findChild<QObject*>("comboBoxOptionBackground");
        QVERIFY(text && background);
        QCOMPARE(text->property("text").toString(), QString("30 min"));
        QCOMPARE(text->property("font").value<QFont>().pointSizeF(),
                 dropdown->property("font").value<QFont>().pointSizeF());
        const auto luminance = [](const QColor& color) {
            const auto channel = [](double value) {
                return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
            };
            return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) + 0.0722 * channel(color.blueF());
        };
        const auto foregroundLuminance = luminance(text->property("color").value<QColor>());
        const auto backgroundLuminance = luminance(background->property("color").value<QColor>());
        QVERIFY((std::max(foregroundLuminance, backgroundLuminance) + 0.05) /
                    (std::min(foregroundLuminance, backgroundLuminance) + 0.05) >=
                4.5);
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QTest::qWait(150);
            QVERIFY(window->grabWindow().save(
                QDir(screenshots)
                    .filePath(
                        QString("dropdown-%1-%2.png").arg(dark ? "dark" : "light", roleModel ? "roles" : "strings"))));
        }
        auto* third = qobject_cast<QQuickItem*>(findVisual(window->contentItem(), "comboBoxOption-2", true));
        QVERIFY(third);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          third->mapToScene(QPointF(third->width() / 2, third->height() / 2)).toPoint());
        QTRY_COMPARE(dropdown->property("currentIndex").toInt(), 2);
        QCOMPARE(dropdown->property("currentText").toString(), QString("Full archive"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }


    void dropdownEntryFollowsAModelRename()
    {
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Elements as Elements
            ApplicationWindow {
                id: testWindow
                width: 400; height: 300
                property var options
                Elements.DropDown {
                    objectName: "dropdown"
                    anchors.right: parent.right
                    width: 140
                    model: testWindow.options
                    textRole: "display"
                }
            }
        )",
                          inlineUrl("DropdownRenameTest.qml"));
        QStringListModel model(QStringList{"Input", "Long named microphone input, channel 2"});
        std::unique_ptr<QObject> root(
            component.createWithInitialProperties({{"options", QVariant::fromValue(static_cast<QObject*>(&model))}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->show();
        auto* popup = root->findChild<QObject*>("dropdown")->property("popup").value<QObject*>();
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_VERIFY(findVisual(window->contentItem(), "comboBoxOption-0", true));
        auto* option = findVisual(window->contentItem(), "comboBoxOption-0", true);
        QCOMPARE(option->property("text").toString(), QString("Input"));
        auto* longOption = qobject_cast<QQuickItem*>(findVisual(window->contentItem(), "comboBoxOption-1", true));
        QVERIFY(longOption);
        auto* longText = longOption->findChild<QQuickItem*>("comboBoxOptionText");
        QVERIFY(longText);
        QTRY_VERIFY(longText->property("contentWidth").toDouble() <= longText->width() + 1);
        const auto longOptionLeft = longOption->mapToScene({0, 0}).x();
        QVERIFY(longOptionLeft >= -1);
        QVERIFY(longOptionLeft + longOption->width() <= window->width() + 1);
        QVERIFY(model.setData(model.index(0), "Renamed"));
        QTRY_COMPARE(option->property("text").toString(), QString("Renamed"));
    }


    void numericLeqFitsTile_data()
    {
        QTest::addColumn<QString>("state");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<int>("tileWidth");
        for (const auto& state : {"unknown", "green", "yellow", "red", "unavailable", "rolling", "silence"})
            for (const bool dark : {false, true})
                for (const int width : {200, 320})
                    QTest::newRow(qPrintable(QString("%1-%2-%3").arg(state).arg(dark).arg(width)))
                        << QString(state) << dark << width;
    }

    void numericLeqFitsTile()
    {
        QFETCH(QString, state);
        QFETCH(bool, dark);
        QFETCH(int, tileWidth);
        NumericMeterFixture model;
        model.value = state == "unavailable" ? "unavailable" : state == "silence" ? "-inf" : "98.7";
        model.indication = state == "unavailable" ? "unknown" : state;
        model.statusText = state == "unavailable" ? "Waiting for audio" : "Provisional: 42 s / 30 min";
        const auto advice = state == "red"      ? "Energy budget exhausted"
                            : state == "green"  ? "Below forecast limit"
                            : state == "yellow" ? "Reduce level"
                                                : "Earlier exposure unknown";
        model.previewText = state == "unavailable"
                                ? "Half-hour forecast: waiting for audio"
                                : QString("09:00-09:30 forecast: %1 dB(A) (limit 99.0 dB)")
                                      .arg(state == "green" || state == "unknown" ? "98.7" : "100.2");
        model.previewVerdict = state == "unavailable" ? QString() : advice;
        model.budget = state == "red"      ? "exhausted"
                       : state == "green"  ? "safe"
                       : state == "yellow" ? "reduce"
                                           : "unknown";
        if (state == "rolling") {
            model.title = "LAeq 30 min [rolling]";
            model.indication.clear();
            model.previewText.clear();
            model.previewVerdict.clear();
            model.budget.clear();
        } else if (state != "unavailable") {
            model.statusText = "Observed: 42 s / 30 min";
        }
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(dark);
        provideTestTheme(engine, dark);
        engine.rootContext()->setContextProperty("testMeter", &model);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Window
            import OpenForkMeasure.Meters as SPL
            Window {
                SPL.MeterTile {
                    objectName: "testTile"
                    anchors.fill: parent
                    title: testMeter.title
                    value: testMeter.value
                    statusText: testMeter.statusText
                    previewText: testMeter.previewText
                    previewVerdict: testMeter.previewVerdict
                    budget: testMeter.budget
                    indication: testMeter.indication
                    sourceName: testMeter.sourceName
                    threshold: testMeter.threshold
                }
            }
        )",
                          inlineUrl("NumericMeterTest.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto* tile = object->findChild<QQuickItem*>("testTile");
        QVERIFY(tile);
        auto* window = qobject_cast<QQuickWindow*>(object.get());
        QVERIFY(window);
        window->resize(tileWidth, 130);
        window->show();
        QTest::qWait(100);
        auto* readout = object->findChild<QQuickItem*>("numericMeterValue");
        QVERIFY(readout);
        if (state == "silence")
            QCOMPARE(readout->property("text").toString(), QStringLiteral("\u2212\u221E"));
        else if (state == "unavailable")
            QCOMPARE(readout->property("text").toString(), QStringLiteral("unavailable"));
        for (const auto& name : {"numericMeterValue", "numericMeterStatus", "numericMeterPreview"}) {
            auto* label = object->findChild<QQuickItem*>(name);
            QVERIFY(label);
            if (!label->isVisible())
                continue;
            QVERIFY(label->width() <= tileWidth);
            QVERIFY(label->mapToItem(tile, QPointF()).y() >= 0);
            QVERIFY(label->mapToItem(tile, QPointF(0, label->height())).y() <= tile->height() + 1);
            QVERIFY2(label->property("contentWidth").toDouble() <= label->width() + 1, name);
            QVERIFY2(label->property("contentHeight").toDouble() <= label->height() + 1, name);
        }
        const auto screenshotDirectory = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshotDirectory.isEmpty())
            QVERIFY(window->grabWindow().save(
                QDir(screenshotDirectory)
                    .filePath(QString("leq-%1-%2-%3.png").arg(state, dark ? "dark" : "light").arg(tileWidth))));
        const auto textColor = object->findChild<QObject*>("numericMeterStatus")->property("color").value<QColor>();
        QCOMPARE(textColor.lightness() > 128, dark);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }


    void floatingPointControlsHonorLocale()
    {
        QTest::failOnWarning(QRegularExpression("should be coerced to void"));
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        QQmlComponent component(&engine, "OpenForkMeasure.Design", "DoubleSpinBox");
        std::unique_ptr<QObject> editor(
            component.createWithInitialProperties({{"from", -90.0}, {"to", 90.0}, {"value", 6.5}, {"decimals", 1}}));
        QVERIFY2(editor, qPrintable(component.errorString()));
        QObject* spinBox = nullptr;
        for (auto* child : editor->findChildren<QObject*>()) {
            if (child->inherits("QQuickDoubleSpinBox")) {
                spinBox = child;
                break;
            }
        }
        QVERIFY(spinBox);
        auto* input = spinBox->property("contentItem").value<QQuickItem*>();
        QVERIFY(input);
        for (const QLocale& locale : {QLocale("de_DE"), QLocale("en_US")}) {
            QVERIFY(spinBox->setProperty("locale", QVariant::fromValue(locale)));
            QCOMPARE(spinBox->property("displayText").toString(), locale.toString(6.5, 'f', 1));
            QJSValue parse = spinBox->property("valueFromText").value<QJSValue>();
            QVERIFY(parse.isCallable());
            const auto result = parse.call({QJSValue(locale.toString(-12.5, 'f', 1)), engine.toScriptValue(locale)});
            QVERIFY2(!result.isError(), qPrintable(result.toString()));
            QCOMPARE(result.toNumber(), -12.5);
            QSignalSpy modified(editor.get(), SIGNAL(valueModified(double)));
            QVERIFY(editor->setProperty("units", QStringLiteral("dB")));
            QCOMPARE(input->property("text").toString(), locale.toString(6.5, 'f', 1) + " dB");
            QVERIFY(editor->setProperty("units", QString{}));
            QCOMPARE(input->property("text").toString(), locale.toString(6.5, 'f', 1));
            QCOMPARE(editor->property("value").toDouble(), 6.5);
            QVERIFY(modified.isEmpty());
        }
        QVERIFY(editor->setProperty("trimTrailingZeros", true));
        QVERIFY(editor->setProperty("units", QStringLiteral("Hz")));
        QVERIFY(editor->setProperty("decimals", 2));
        QCOMPARE(input->property("text").toString(), QString("6.5 Hz"));
        QVERIFY(editor->setProperty("value", 6.05));
        QCOMPARE(input->property("text").toString(), QString("6.05 Hz"));
        QVERIFY(editor->setProperty("value", 20.0));
        QCOMPARE(input->property("text").toString(), QString("20 Hz"));
    }


    void displayingGainDoesNotRoundAcousticAdjustment()
    {
        QTemporaryDir directory;
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        provideTestAppearance(false);
        const auto qml = QString(
            "import QtQuick\nimport QtQuick.Controls\nimport OpenForkMeasure.Design as Design\n"
            "ApplicationWindow { id: root; visible: true; width: 400; height: 300; property real gain: 6.041199826\n"
            " Design.DoubleSpinBox { objectName: \"gain\"; from: -90; to: 90; decimals: 1;"
            " anchors.centerIn: parent; width: 160; height: 44;"
            " value: root.gain; onValueModified: function(newValue: real) { root.gain = newValue; } }\n}");
        engine.loadData(qml.toUtf8(), QUrl::fromLocalFile(directory.filePath("gain.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* spinBox = window->findChild<QQuickItem*>("gain");
        QVERIFY(spinBox);
        QCOMPARE(window->property("gain").toDouble(), 6.041199826);
        QVERIFY(window->setProperty("gain", -33.958800174));
        QCOMPARE(window->property("gain").toDouble(), -33.958800174);
        QCOMPARE(spinBox->property("value").toDouble(), -33.958800174);

        // A user edit must not detach the field from the model it is bound to.
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          spinBox->mapToScene(QPointF(spinBox->width() - 16, spinBox->height() / 2)).toPoint());
        QTRY_VERIFY(std::abs(window->property("gain").toDouble() + 33.9) < 1e-9);
        QVERIFY(window->setProperty("gain", 12.25));
        QCOMPARE(spinBox->property("value").toDouble(), 12.25);
    }


    void colorPickerKeepsItsModelBinding()
    {
        QTemporaryDir directory;
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlApplicationEngine engine;
        const auto qml =
            QString("import QtQuick\nimport QtQuick.Controls\nimport OpenForkMeasure.Elements as Elements\n"
                    "ApplicationWindow { id: root; visible: true; width: 400; height: 300;"
                    " property color modelColor: \"#123456\";"
                    " Elements.ColorPicker { objectName: \"colorPicker\"; anchors.centerIn: parent;"
                    " color: root.modelColor;"
                    " onColorEdited: function(selectedColor: color) { root.modelColor = selectedColor; } } }\n");
        engine.loadData(qml.toUtf8(), QUrl::fromLocalFile(directory.filePath("color-picker.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* picker = window->findChild<QObject*>("colorPicker");
        QVERIFY(picker);

        QCOMPARE(picker->property("color").value<QColor>(), QColor("#123456"));
        QVERIFY(window->setProperty("modelColor", QColor("#345678")));
        QTRY_COMPARE(picker->property("color").value<QColor>(), QColor("#345678"));

        const QColor editedColor("#abcdef");
        QVERIFY(QMetaObject::invokeMethod(picker, "colorEdited", Qt::DirectConnection, Q_ARG(QColor, editedColor)));
        QCOMPARE(window->property("modelColor").value<QColor>(), editedColor);
        QVERIFY(window->setProperty("modelColor", QColor("#456789")));
        QTRY_COMPARE(picker->property("color").value<QColor>(), QColor("#456789"));
    }


    void busyIndicatorSpinsWithThemeColour()
    {
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(true);
        provideTestTheme(engine, true);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Design as Design
            ApplicationWindow {
                id: testWindow
                width: 200; height: 200
                visible: true
                property bool spinning: false
                Design.BusyIndicator {
                    objectName: "ring"
                    anchors.centerIn: parent
                    diameter: 24
                    running: testWindow.spinning
                }
            }
        )",
                          inlineUrl("BusyIndicatorTest.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> root(component.createWithInitialProperties({{"spinning", false}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* ring = root->findChild<QQuickItem*>("ring");
        QVERIFY(ring);

        // A stopped ring is out of the way and does not animate.
        QVERIFY(!ring->isVisible());
        QCOMPARE(ring->rotation(), 0.0);

        QVERIFY(root->setProperty("spinning", true));
        QTRY_VERIFY(ring->isVisible());
        QTRY_VERIFY(ring->rotation() > 0.0);

        // The moving arc uses the theme accent, not the Basic palette the
        // replaced indicators fell back to.
        auto* theme = engine.singletonInstance<QObject*>("OpenForkMeasure.Design", "Theme");
        QVERIFY(theme);
        const auto accent = theme->property("accent").value<QColor>();
        QVERIFY(accent.isValid());
        QList<QColor> strokeColors;
        for (auto* child : ring->findChildren<QObject*>()) {
            const auto color = child->property("strokeColor");
            if (color.isValid())
                strokeColors.append(color.value<QColor>());
        }
        QCOMPARE(strokeColors.size(), 2);
        QCOMPARE(strokeColors.at(1), accent);

        QVERIFY(root->setProperty("spinning", false));
        QTRY_VERIFY(!ring->isVisible());
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(root->setProperty("spinning", true));
            QTest::qWait(300);
            QVERIFY(window->grabWindow().save(QDir(screenshots).filePath("busy-indicator.png")));
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void dialogsUseTheSharedHeaderAndActionBar()
    {
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import OpenForkMeasure.Design as Design
            ApplicationWindow {
                id: testWindow
                width: 600; height: 400
                visible: true
                property int acceptedCount: 0
                property int rejectedCount: 0
                Design.Dialog {
                    id: dialog
                    objectName: "probeDialog"
                    title: "Delete this?"
                    standardButtons: Dialog.Ok | Dialog.Cancel
                    destructive: true
                    Design.Label { text: "Body text" }
                    onAccepted: testWindow.acceptedCount++
                    onRejected: testWindow.rejectedCount++
                }
                Design.ConfirmationDialog {
                    id: confirmation
                    objectName: "probeConfirmation"
                    title: "Delete that?"
                    message: "Body text"
                    confirmText: "Delete"
                    destructive: true
                    onAccepted: testWindow.acceptedCount++
                }
            }
        )",
                          inlineUrl("DialogTest.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->show();
        auto* dialog = root->findChild<QObject*>("probeDialog");
        auto* confirmation = root->findChild<QObject*>("probeConfirmation");
        QVERIFY(dialog && confirmation);

        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("visible").toBool());
        const auto buttons = dialog->findChildren<QQuickItem*>();
        QList<QQuickItem*> visibleButtons;
        for (auto* button : buttons)
            if (button->objectName().startsWith("standardDialogButton") && button->isVisible())
                visibleButtons.append(button);
        QCOMPARE(visibleButtons.size(), 2);
        const auto cancel = root->findChild<QQuickItem*>("standardDialogButtonCancel");
        const auto confirm = root->findChild<QQuickItem*>("standardDialogButtonOk");
        QVERIFY(cancel && confirm);
        QVERIFY(cancel->isVisible());
        QVERIFY(!cancel->property("highlighted").toBool());
        QVERIFY(confirm->property("highlighted").toBool());
        QVERIFY(confirm->property("destructive").toBool());
        QVERIFY(QMetaObject::invokeMethod(cancel, "clicked"));
        QTRY_COMPARE(root->property("rejectedCount").toInt(), 1);
        QVERIFY(!dialog->property("visible").toBool());

        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
        QTRY_COMPARE(root->property("acceptedCount").toInt(), 1);
        QVERIFY(!dialog->property("visible").toBool());

        QVERIFY(QMetaObject::invokeMethod(confirmation, "open"));
        QTRY_VERIFY(confirmation->property("visible").toBool());
        auto* confirmationAction = confirmation->findChild<QObject*>("confirmAction");
        QVERIFY(confirmationAction);
        QCOMPARE(confirmationAction->property("text").toString(), QString("Delete"));
        QVERIFY(confirmationAction->property("destructive").toBool());
        QVERIFY(QMetaObject::invokeMethod(confirmationAction, "clicked"));
        QTRY_COMPARE(root->property("acceptedCount").toInt(), 2);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void fontTokensAreDeviceIndependentPoints()
    {
        QQmlEngine engine;
        auto* theme = engine.singletonInstance<QObject*>("OpenForkMeasure.Design", "Theme");
        QVERIFY(theme);
        const auto pixelsPerPoint = theme->property("pixelsPerPoint").toDouble();
        QVERIFY(pixelsPerPoint > 0.5 && pixelsPerPoint < 4.0);
        QCOMPARE(theme->property("fontSizeBody").toDouble(), 12.0);
        double pixels = 0;
        QVERIFY(QMetaObject::invokeMethod(theme, "pixelsForPoints", Q_RETURN_ARG(double, pixels), Q_ARG(double, 12.0)));
        double points = 0;
        QVERIFY(
            QMetaObject::invokeMethod(theme, "pointsForPixels", Q_RETURN_ARG(double, points), Q_ARG(double, pixels)));
        QVERIFY(qAbs(points - 12.0) < 1e-9);
    }

    void inputErrorNotificationUsesBoolean()
    {
        provideTestQmlServices();
        SourceList sources(nullptr, false);
        auto source = std::make_shared<InputSource>(nullptr, false);
        qmlservices::provide(&sources);
        provideTestAppearance(false);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, "OpenForkMeasure.Source", "Input");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> item(component.createWithInitialProperties(
            {{"dataModel", QVariantMap{{"data", QVariant::fromValue(source.get())}}}}));
        QVERIFY2(item, qPrintable(component.errorString()));

        QSignalSpy errors(Notifier::getInstance(), &Notifier::errorReported);
        emit source->errorChanged(false);
        QCOMPARE(errors.size(), 0);
        emit source->errorChanged(true);
        QCOMPARE(errors.size(), 1);
        QVERIFY(errors.first().first().toString().contains("Device is not supported or busy"));
        QVERIFY(warnings.isEmpty());
    }


    void groupColorIndicatorsFollowChildOrder()
    {
        SourceList list(nullptr, false);
        const auto groupSource = list.addGroup();
        auto* group = qobject_cast<Source::Group*>(groupSource.get());
        QVERIFY(group);
        auto* children = group->sourceList();
        const QList<QColor> colors{QColor("#ff0000"), QColor("#00ff00"), QColor("#0000ff")};
        for (const auto& color : colors)
            children->addStandardLine()->setColor(color);
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent component(&engine, "OpenForkMeasure.Source", "Group");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(
            component.createWithInitialProperties({{"dataModel", QVariant::fromValue(groupSource)}, {"width", 300}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        QQuickWindow window;
        auto* item = qobject_cast<QQuickItem*>(object.get());
        QVERIFY(item);
        item->setParentItem(window.contentItem());
        const std::function<QQuickItem*(QQuickItem*)> findRepeater = [&](QQuickItem* parent) -> QQuickItem* {
            if (parent->inherits("QQuickRepeater"))
                return parent;
            for (auto* child : parent->childItems()) {
                if (auto* found = findRepeater(child))
                    return found;
            }
            return nullptr;
        };
        auto* repeater = findRepeater(item);
        QVERIFY(repeater);
        const auto indicatorColors = [&] {
            QList<QColor> result;
            const int count = repeater->property("count").toInt();
            for (int i = 0; i < count; ++i) {
                QQuickItem* indicator = nullptr;
                if (!QMetaObject::invokeMethod(repeater, "itemAt", Q_RETURN_ARG(QQuickItem*, indicator),
                                               Q_ARG(int, i)) ||
                    !indicator)
                    return QList<QColor>{};
                result.append(indicator->property("color").value<QColor>());
            }
            return result;
        };
        const auto childColors = [&] {
            QList<QColor> result;
            for (const auto& child : children->items())
                result.append(child->color());
            return result;
        };
        QCOMPARE(indicatorColors(), colors);

        QVERIFY(children->move(0, 2));
        QCOMPARE(childColors(), (QList<QColor>{colors[1], colors[2], colors[0]}));
        QTRY_COMPARE(indicatorColors(), childColors());

        children->get(1)->setColor(QColor("#ffff00"));
        QTRY_COMPARE(indicatorColors(), childColors());

        group->remove(children->get(0).uuid());
        QCOMPARE(children->count(), 2);
        QTRY_COMPARE(indicatorColors(), childColors());

        children->addStandardLine()->setColor(QColor("#00ffff"));
        QVERIFY(children->move(2, 0));
        QTRY_COMPARE(indicatorColors(), childColors());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }
};

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    if (!appfonts::install())
        return 1;
    // Each run starts with fresh, isolated settings instead of reusing earlier layouts.
    testisolation::isolateAppData(testisolation::uniqueName("CommonUiTests"));
    CommonUiTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_commonui.moc"
