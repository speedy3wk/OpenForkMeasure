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
#include <QHash>
#include <QObject>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;
class Settings;

struct ShortcutAction
{
    Q_GADGET
    QML_VALUE_TYPE(shortcutAction)
    QML_UNCREATABLE("Shortcut actions are provided by ShortcutRegistry")
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString title MEMBER title FINAL)
    Q_PROPERTY(QString group MEMBER group FINAL)
    Q_PROPERTY(int scope MEMBER scope FINAL)
    Q_PROPERTY(QStringList sequences MEMBER sequences FINAL)
    Q_PROPERTY(QString text MEMBER text FINAL)
    Q_PROPERTY(QString defaultText MEMBER defaultText FINAL)
    Q_PROPERTY(bool overridden MEMBER overridden FINAL)

public:
    QString id;
    QString title;
    QString group;
    int scope = 0;
    QStringList sequences;
    QString text;
    QString defaultText;
    bool overridden = false;
};

struct ShortcutSequences
{
    Q_GADGET
    QML_VALUE_TYPE(shortcutSequences)
    QML_UNCREATABLE("Shortcut sequences are provided by ShortcutRegistry")

public:
    Q_INVOKABLE QString primary(const QString &actionId) const;
    QHash<QString, QStringList> entries;
};

// Single source of truth for all keyboard shortcuts: menus, in-place Shortcut items and the
// shortcut editor read their bindings from here. User overrides are persisted in Settings.
class ShortcutRegistry : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(ShortcutSequences sequences READ sequenceEntries NOTIFY changed)
    Q_PROPERTY(QList<ShortcutAction> actions READ actionEntries NOTIFY changed)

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
    ShortcutSequences sequenceEntries() const;
    QList<ShortcutAction> actionEntries() const;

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
