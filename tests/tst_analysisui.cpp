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
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <memory>

#include "common/qmlservices.h"
#include "common/appfonts.h"
#include "common/settings.h"
#include "common/shortcutregistry.h"
#include "common/workingfolder.h"
#include "source/group.h"
#include "source/stored.h"
#include "testisolation.h"
#include "testqmlhelpers.h"
#include "testqmlservices.h"

using namespace TestQmlHelpers;

// The analysis view: the panel layout the main window and the secondary
// analysis windows share.
class AnalysisUiTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        qrcPrefix() = QStringLiteral("tst_analysisui");
        testisolation::isolateAppData("tst_analysisui");
        static ShortcutRegistry shortcutRegistry(nullptr);
        ShortcutRegistry::setInstance(&shortcutRegistry);
    }

    void init()
    {
        QSettings settings(workingfolder::settingsFilePath(), QSettings::IniFormat);
        settings.remove("qmlTest/services/measurement");
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
    }

    void analysisViewShowsItsPanels()
    {
        std::unique_ptr<QObject> root(createView());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        auto* view = window->findChild<QQuickItem*>("analysisView");
        QVERIFY(view);

        auto* charts = view->property("charts").value<QQuickItem*>();
        auto* propertiesBar = view->property("propertiesBar").value<QQuickItem*>();
        auto* sidebar = view->property("sidebar").value<QQuickItem*>();
        QVERIFY(charts);
        QVERIFY(propertiesBar);
        QVERIFY(sidebar);
        QCOMPARE(sidebar->objectName(), QString("analysisSidebar"));
        QTRY_VERIFY(sidebar->isVisible());
        QTRY_VERIFY(propertiesBar->isVisible());
    }

    void analysisViewHidesTheSidebarOnRequest()
    {
        std::unique_ptr<QObject> root(createView());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        auto* view = window->findChild<QQuickItem*>("analysisView");
        QVERIFY(view);
        auto* sidebar = view->property("sidebar").value<QQuickItem*>();
        QVERIFY(sidebar);
        QTRY_VERIFY(sidebar->isVisible());

        QVERIFY(view->setProperty("showSidebar", false));
        QTRY_VERIFY(!sidebar->isVisible());
        QVERIFY(view->setProperty("showSidebar", true));
        QTRY_VERIFY(sidebar->isVisible());
    }

    void analysisGroupsSelectedTracesAndKeepsNavigationInTheSidebar()
    {
        SourceList sources(nullptr, false);
        const auto first = Shared::Source(std::make_shared<Stored>());
        const auto second = Shared::Source(std::make_shared<Stored>());
        sources.appendItem(first);
        sources.appendItem(second);
        std::unique_ptr<QObject> root(createView());
        QVERIFY(root);
        auto* traceList = root->findChild<QQuickItem*>("analysisTraceList");
        auto* stack = root->findChild<QQuickItem*>("analysisSourceStack");
        auto* selectAll = root->findChild<QObject*>("selectAllAnalysisTraces");
        auto* newGroup = root->findChild<QObject*>("newAnalysisGroup");
        QVERIFY(traceList && stack && selectAll && newGroup);
        QVERIFY(traceList->setProperty("sources", QVariant::fromValue(&sources)));
        QVERIFY(QMetaObject::invokeMethod(selectAll, "triggered"));
        QCOMPARE(traceList->property("selectedTraceIds").toStringList().size(), 2);
        QVERIFY(newGroup->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(newGroup, "triggered"));
        QCOMPARE(sources.count(), 1);
        const auto item = sources.get(0);
        const auto group = std::dynamic_pointer_cast<Source::Group>(item);
        QVERIFY(group);
        QCOMPARE(group->sourceList()->get(0).uuid(), first.uuid());
        QCOMPARE(group->sourceList()->get(1).uuid(), second.uuid());
        QVERIFY(traceList->property("selectedTraceIds").toStringList().isEmpty());

        QVERIFY(QMetaObject::invokeMethod(stack, "openGroup", Q_ARG(QVariant, QVariant::fromValue(item))));
        QCOMPARE(stack->property("depth").toInt(), 2);
        QVERIFY(stack->clip());
        QTRY_VERIFY(!stack->property("busy").toBool());
        auto* groupPage = stack->property("currentItem").value<QQuickItem*>();
        QVERIFY(groupPage);
        QCOMPARE(groupPage->mapToItem(stack, QPointF()).x(), 0.0);
        QVERIFY(groupPage->width() <= stack->width());
    }

    void collapsedPropertiesBarExpandsOnlyForSidebarOpens()
    {
        std::unique_ptr<QObject> root(createView());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        auto* view = window->findChild<QQuickItem*>("analysisView");
        QVERIFY(view);
        auto* propertiesBar = view->property("propertiesBar").value<QQuickItem*>();
        QVERIFY(propertiesBar);

        QVERIFY(propertiesBar->setProperty("collapsed", true));
        QVERIFY(
            QMetaObject::invokeMethod(propertiesBar, "open", Q_ARG(QVariant, QVariant()), Q_ARG(QVariant, QVariant())));
        QVERIFY(propertiesBar->property("collapsed").toBool());
        QVERIFY(QMetaObject::invokeMethod(propertiesBar, "openExpanded", Q_ARG(QVariant, QVariant()),
                                          Q_ARG(QVariant, QVariant())));
        QVERIFY(!propertiesBar->property("collapsed").toBool());
    }

    void analysisViewHidesThePropertiesBarOnRequest()
    {
        std::unique_ptr<QObject> root(createView());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        auto* view = window->findChild<QQuickItem*>("analysisView");
        QVERIFY(view);
        auto* propertiesBar = view->property("propertiesBar").value<QQuickItem*>();
        QVERIFY(propertiesBar);
        QTRY_VERIFY(propertiesBar->isVisible());

        QVERIFY(view->setProperty("showPropertiesBar", false));
        QTRY_VERIFY(!propertiesBar->isVisible());
        QVERIFY(view->setProperty("showPropertiesBar", true));
        QTRY_VERIFY(propertiesBar->isVisible());
    }

    // The host persists the layout, so the view has to report what the user
    // changed and accept what the host restored.
    void analysisViewReportsLayoutChanges()
    {
        std::unique_ptr<QObject> root(createView());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        auto* view = window->findChild<QQuickItem*>("analysisView");
        QVERIFY(view);
        auto* sidebar = view->property("sidebar").value<QQuickItem*>();
        auto* propertiesBar = view->property("propertiesBar").value<QQuickItem*>();
        QVERIFY(sidebar);
        QVERIFY(propertiesBar);

        QSignalSpy sidebarWidthSpy(view, SIGNAL(sidebarWidthChanged()));
        QVERIFY(sidebar->setProperty("width", 300));
        QTRY_COMPARE(view->property("sidebarWidth").toInt(), 300);
        QVERIFY(sidebarWidthSpy.count() > 0);

        QSignalSpy sidebarCollapsedSpy(view, SIGNAL(sidebarCollapsedChanged()));
        QVERIFY(sidebar->setProperty("collapsed", true));
        QTRY_VERIFY(view->property("sidebarCollapsed").toBool());
        QVERIFY(sidebarCollapsedSpy.count() > 0);

        QSignalSpy propertiesHeightSpy(view, SIGNAL(propertiesHeightChanged()));
        QVERIFY(propertiesBar->setProperty("height", 250));
        QTRY_COMPARE(view->property("propertiesHeight").toInt(), 250);
        QVERIFY(propertiesHeightSpy.count() > 0);

        QSignalSpy propertiesCollapsedSpy(view, SIGNAL(propertiesCollapsedChanged()));
        QVERIFY(propertiesBar->setProperty("collapsed", true));
        QTRY_VERIFY(view->property("propertiesCollapsed").toBool());
        QVERIFY(propertiesCollapsedSpy.count() > 0);
    }

    // A restored layout has to reach the panels, which own the collapse state.
    void analysisViewAppliesARestoredLayout()
    {
        std::unique_ptr<QObject> root(createView());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        auto* view = window->findChild<QQuickItem*>("analysisView");
        QVERIFY(view);
        auto* sidebar = view->property("sidebar").value<QQuickItem*>();
        auto* propertiesBar = view->property("propertiesBar").value<QQuickItem*>();
        QVERIFY(sidebar);
        QVERIFY(propertiesBar);

        QVERIFY(view->setProperty("sidebarCollapsed", true));
        QTRY_VERIFY(sidebar->property("collapsed").toBool());
        QVERIFY(view->setProperty("propertiesCollapsed", true));
        QTRY_VERIFY(propertiesBar->property("collapsed").toBool());

        QVERIFY(view->setProperty("sidebarCollapsed", false));
        QTRY_VERIFY(!sidebar->property("collapsed").toBool());
        QVERIFY(view->setProperty("propertiesCollapsed", false));
        QTRY_VERIFY(!propertiesBar->property("collapsed").toBool());
    }

    // A secondary window keeps its own chart layout.
    void analysisViewPassesItsSettingsScope()
    {
        std::unique_ptr<QObject> root(createView(QStringLiteral("analysisWindows/w1")));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        auto* view = window->findChild<QQuickItem*>("analysisView");
        QVERIFY(view);
        auto* charts = view->property("charts").value<QQuickItem*>();
        QVERIFY(charts);
        QCOMPARE(charts->property("settingsPrefix").toString(), QString("analysisWindows/w1"));
    }

private:
    QObject* createView(const QString& settingsPrefix = QStringLiteral("analysis"))
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        m_engine = std::make_unique<QQmlEngine>();
        QQmlComponent component(m_engine.get());
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Analysis as Analysis
            ApplicationWindow {
                width: 900; height: 700
                visible: true
                property string viewSettingsPrefix: "analysis"
                Drawer { id: menu }
                Popup { id: about }
                Analysis.AnalysisView {
                    id: analysisView
                    objectName: "analysisView"
                    anchors.fill: parent
                    settingsPrefix: viewSettingsPrefix
                    navigationMenu: menu
                    aboutPopup: about
                    analysisActive: true
                }
            }
        )",
                          inlineUrl("AnalysisViewTest.qml"));
        if (!component.isReady()) {
            qWarning("%s", qPrintable(component.errorString()));
            return nullptr;
        }
        auto* root = component.createWithInitialProperties({{"viewSettingsPrefix", settingsPrefix}});
        if (!root)
            qWarning("%s", qPrintable(component.errorString()));
        return root;
    }

    std::unique_ptr<QQmlEngine> m_engine;
};

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    if (!appfonts::install())
        return 1;
    // Each run starts with fresh, isolated settings instead of reusing earlier layouts.
    testisolation::isolateAppData(testisolation::uniqueName("AnalysisUiTests"));
    AnalysisUiTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_analysisui.moc"
