/**
 *  OpenForkMeasure
 *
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
#ifndef SHORTCUTREGISTRY_H
#define SHORTCUTREGISTRY_H

#include <QKeySequence>
#include <QObject>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;
class Settings;

// Single source of truth for all keyboard shortcuts: menus, in-place Shortcut items and the
// shortcut editor read their bindings from here. User overrides are persisted in Settings.
class ShortcutRegistry : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantMap sequences READ sequences NOTIFY changed)
    Q_PROPERTY(QVariantList actions READ actions NOTIFY changed)

public:
    enum Scope {
        Global,
        Analysis,
        Measurements
    };
    Q_ENUM(Scope)

    explicit ShortcutRegistry(Settings *settings, QObject *parent = nullptr);

    static ShortcutRegistry *create(QQmlEngine *qmlEngine, QJSEngine *jsEngine);
    static void setInstance(ShortcutRegistry *instance);

    QVariantMap sequences() const;
    QVariantList actions() const;

    Q_INVOKABLE QString sequenceFromKey(int key, int modifiers) const;
    Q_INVOKABLE QString displayText(const QString &sequence) const;
    Q_INVOKABLE QString validate(const QString &sequence) const;
    Q_INVOKABLE QString conflict(const QString &id, const QString &sequence) const;
    Q_INVOKABLE QString title(const QString &id) const;
    Q_INVOKABLE bool assign(const QString &id, const QString &sequence);
    Q_INVOKABLE bool clear(const QString &id);
    Q_INVOKABLE bool reset(const QString &id);
    Q_INVOKABLE void resetAll();

signals:
    void changed();

private:
    struct Entry {
        QString id;
        const char *title;
        const char *group;
        Scope scope;
        QList<QKeySequence> defaults;
        QList<QKeySequence> current;
        bool overridden = false;
    };

    const Entry *find(const QString &id) const;
    Entry *find(const QString &id);
    void load();
    void store();
    static bool overlaps(Scope a, Scope b);

    Settings *m_settings;
    QList<Entry> m_entries;
    static ShortcutRegistry *s_instance;
};

#endif // SHORTCUTREGISTRY_H
