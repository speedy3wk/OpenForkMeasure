/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "appearance.h"
#ifdef Q_OS_IOS
#include "ioswindowinsets.h"
#endif
#include <QEvent>
#include <QGuiApplication>
#include <QPalette>

Appearance::Appearance(Settings* settings) : QObject(settings)
{
    if (auto app = qobject_cast<QGuiApplication*>(QGuiApplication::instance()))
        app->installEventFilter(this);

    if ((!settings->value("darkMode").isValid()) || (darkModeFromSystem() && !darkMode())) {
        setDarkModeFromSystem();
    }
}

bool Appearance::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::ApplicationPaletteChange) {
        setDarkModeFromSystem();
    }
    return QObject::eventFilter(watched, event);
}

bool Appearance::darkMode() const
{
    auto store = settings();
    Q_ASSERT(store);

    auto value = store->value("darkMode");
    return value.toBool();
}

void Appearance::setDarkMode(const bool& setDark)
{
    if (setDark == darkMode()) {
        return;
    }
    auto store = settings();
    Q_ASSERT(store);

    store->setValue("darkMode", setDark);
    emit darkModeChanged(setDark);
}

bool Appearance::experimentFunctions() const
{
    auto store = settings();
    Q_ASSERT(store);

    auto value = store->value("experimentFunctions");
    return value.toBool();
}

void Appearance::setExperimentFunctions(bool value)
{
    if (value == experimentFunctions()) {
        return;
    }
    auto store = settings();
    Q_ASSERT(store);

    store->setValue("experimentFunctions", value);
    emit experimentFunctionsChanged(value);
}

bool Appearance::showMenuBar() const
{
#if defined(Q_OS_IOS) || defined(Q_OS_ANDROID)
    return false;
#endif
    return true;
}

bool Appearance::showAboutOnStartup() const
{
#if defined(Q_OS_IOS) || defined(Q_OS_ANDROID)
    return false;
#endif
    return true;
}

QWindow::Visibility Appearance::visibility() const
{
#ifdef Q_OS_IOS
    return QWindow::Visibility::FullScreen;
#endif
    return QWindow::Visibility::AutomaticVisibility;
}

int Appearance::cursorOffset() const
{
#if defined(Q_OS_IOS) || defined(Q_OS_ANDROID)
    return 40;
#endif
    return 0;
}

double Appearance::headerLeftInset(QWindow* window, double headerHeight) const
{
#ifdef Q_OS_IOS
    return ioswindowinsets::headerInsets(window, headerHeight).left;
#else
    Q_UNUSED(window);
    Q_UNUSED(headerHeight);
    return 0.0;
#endif
}

double Appearance::headerRightInset(QWindow* window, double headerHeight) const
{
#ifdef Q_OS_IOS
    return ioswindowinsets::headerInsets(window, headerHeight).right;
#else
    Q_UNUSED(window);
    Q_UNUSED(headerHeight);
    return 0.0;
#endif
}

bool Appearance::setDarkModeFromSystem()
{
    bool darkMode = darkModeFromSystem();

    setDarkMode(darkMode);
    return darkMode;
}

Settings* Appearance::settings() const
{
    return qobject_cast<Settings*>(parent());
}

bool Appearance::darkModeFromSystem() const
{
    QColor middleGrey(127, 127, 127);
    auto app = qobject_cast<QGuiApplication*>(QGuiApplication::instance());
    if (!app)
        return false;
    return middleGrey.lightnessF() > app->palette().color(QPalette::Window).lightnessF();
}
