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
#include "shortcutregistry.h"
#include "settings.h"

#include <QCoreApplication>
#include <QJSEngine>
#include <QQmlEngine>

ShortcutRegistry* ShortcutRegistry::s_instance = nullptr;

namespace
{

const QString overridesKey = QStringLiteral("overrides");

QList<QKeySequence> keys(QKeySequence::StandardKey key)
{
    return QKeySequence::keyBindings(key);
}

QList<QKeySequence> keys(const char* portable)
{
    return {QKeySequence(QString::fromLatin1(portable), QKeySequence::PortableText)};
}

QList<QKeySequence> reservedSequences()
{
    QList<QKeySequence> reserved;
    for (auto key : {QKeySequence::Copy, QKeySequence::Cut, QKeySequence::Paste, QKeySequence::SelectAll,
                     QKeySequence::Undo, QKeySequence::Redo, QKeySequence::Close, QKeySequence::Quit,
                     QKeySequence::Back, QKeySequence::Forward, QKeySequence::NextChild, QKeySequence::PreviousChild}) {
        reserved += QKeySequence::keyBindings(key);
    }
    // Window-manager and system bindings that are not expressed as QKeySequence::StandardKey.
#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
    for (auto sequence : {"Ctrl+M", "Ctrl+H", "Ctrl+Alt+H", "Ctrl+Alt+M", "Ctrl+`", "Ctrl+Shift+`", "Ctrl+Space",
                          "Ctrl+Tab", "Ctrl+Shift+Tab", "Ctrl+Shift+3", "Ctrl+Shift+4", "Ctrl+Shift+5"}) {
#else
    for (auto sequence : {"Alt+F4", "Ctrl+F4", "Alt+Tab", "Ctrl+Esc", "Ctrl+Alt+Del", "Alt+Space", "Ctrl+Tab",
                          "Ctrl+Shift+Tab", "Ctrl+Shift+Esc"}) {
#endif
        reserved.append(QKeySequence(QString::fromLatin1(sequence), QKeySequence::PortableText));
    }
    return reserved;
}

QStringList portable(const QList<QKeySequence>& sequences)
{
    QStringList result;
    for (const auto& sequence : sequences)
        result.append(sequence.toString(QKeySequence::PortableText));
    return result;
}

QString translated(const char* text)
{
    return QCoreApplication::translate("ShortcutRegistry", text);
}

}

ShortcutRegistry::ShortcutRegistry(Settings* settings, QObject* parent) : QObject(parent), m_settings(settings)
{
    // Order matters: when platform defaults collide, the earlier entry keeps the binding.
    m_entries = {
        {"file.new",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "New project"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Project"),
         Global,
         keys(QKeySequence::New),
         {}},
        {"file.open",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Open project"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Project"),
         Global,
         keys(QKeySequence::Open),
         {}},
        {"file.save",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Save project"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Project"),
         Global,
         keys(QKeySequence::Save),
         {}},
        {"file.import",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Import data"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Project"),
         Global,
         keys("Ctrl+I"),
         {}},
        {"app.settings",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Settings"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Application"),
         Global,
         keys(QKeySequence::Preferences),
         {}},
        {"help.shortcuts",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Keyboard shortcuts"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Application"),
         Global,
         keys(QKeySequence::HelpContents),
         {}},
        {"view.toggleMode",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Switch between Analysis and Measurements"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "View"),
         Global,
         keys("Ctrl+Shift+M"),
         {}},
        {"view.toggleAppearance",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Switch between dark and light mode"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "View"),
         Global,
         keys("Ctrl+D"),
         {}},
        {"view.resetLayout",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Reset the layout of the current view"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "View"),
         Global,
         keys("Ctrl+Alt+R"),
         {}},
        {"view.fullScreen",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Enter or exit full screen"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "View"),
         Global,
         keys(QKeySequence::FullScreen),
         {}},

        {"analysis.addInput",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Add input"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis sources"),
         Analysis,
         keys("Ctrl+Shift+A"),
         {}},
        {"analysis.addMath",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Add math source"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis sources"),
         Analysis,
         keys("Ctrl+Shift+U"),
         {}},
        {"analysis.addStandardLine",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Add standard line"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis sources"),
         Analysis,
         keys("Ctrl+L"),
         {}},
        {"analysis.addFilter",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Add filter"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis sources"),
         Analysis,
         keys("Ctrl+Shift+F"),
         {}},
        {"analysis.addEqualizer",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Add equalizer"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis sources"),
         Analysis,
         keys("Ctrl+Shift+E"),
         {}},
        {"analysis.addWindowing",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Add windowing"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis sources"),
         Analysis,
         keys("Ctrl+Shift+W"),
         {}},
        {"analysis.addGroup",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Add group"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis sources"),
         Analysis,
         keys("Ctrl+0"),
         {}},
        {"analysis.storeCurrent",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Store selected measurement"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis measurements"),
         Analysis,
         keys("Ctrl+Shift+C"),
         {}},
        {"analysis.storeAll",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Store all active measurements"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis measurements"),
         Analysis,
         keys("Ctrl+Shift+X"),
         {}},
        {"analysis.resetAverages",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Reset averages"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis measurements"),
         Analysis,
         keys("Ctrl+R"),
         {}},
        {"analysis.applyDelay",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Apply estimated delay to selected measurement"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis measurements"),
         Analysis,
         keys("Ctrl+9"),
         {}},
        {"analysis.toggleGenerator",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Start or stop generator"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis measurements"),
         Analysis,
         keys("Ctrl+G"),
         {}},
        {"analysis.toggleTarget",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Show or hide target trace"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis charts"),
         Analysis,
         keys("Ctrl+T"),
         {}},
        {"analysis.layout1",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Show one chart"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis charts"),
         Analysis,
         keys("Ctrl+1"),
         {}},
        {"analysis.layout2",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Show two charts"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis charts"),
         Analysis,
         keys("Ctrl+2"),
         {}},
        {"analysis.layout3",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Show three charts"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis charts"),
         Analysis,
         keys("Ctrl+3"),
         {}},
        {"analysis.equalHeights",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Equal chart heights"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis charts"),
         Analysis,
         keys("Ctrl+4"),
         {}},
        {"analysis.refreshTraces",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Refresh trace list"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis charts"),
         Analysis,
         keys("Ctrl+5"),
         {}},
        {"analysis.calculator",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Wavelength calculator"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis charts"),
         Analysis,
         keys("Ctrl+K"),
         {}},

        {"analysis.newWindow",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "New analysis window"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Analysis charts"),
         Analysis,
         keys("Ctrl+Shift+N"),
         {}},

        {"measurements.recording",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Set up or stop recording of the selected measurement"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Measurements"),
         Measurements,
         keys("Ctrl+Shift+R"),
         {}},
        {"measurements.newWindow",
         QT_TRANSLATE_NOOP("ShortcutRegistry", "New measurement window"),
         QT_TRANSLATE_NOOP("ShortcutRegistry", "Measurements"),
         Measurements,
         keys("Ctrl+Shift+N"),
         {}},
    };

    const auto reserved = reservedSequences();
    for (int i = 0; i < m_entries.size(); ++i) {
        auto& entry = m_entries[i];
        QList<QKeySequence> usable;
        for (const auto& sequence : entry.defaults) {
            bool taken = sequence.isEmpty() || usable.contains(sequence);
            for (int j = 0; j < i && !taken; ++j) {
                taken = overlaps(entry.scope, m_entries[j].scope) && m_entries[j].defaults.contains(sequence);
            }
            if (!taken)
                usable.append(sequence);
        }
        entry.defaults = usable;
        entry.current = usable;
    }
    load();
}

ShortcutRegistry* ShortcutRegistry::create(QQmlEngine*, QJSEngine*)
{
    Q_ASSERT(s_instance);
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

void ShortcutRegistry::setInstance(ShortcutRegistry* instance)
{
    s_instance = instance;
}

bool ShortcutRegistry::overlaps(Scope a, Scope b)
{
    return a == b || a == Global || b == Global;
}

const ShortcutRegistry::Entry* ShortcutRegistry::find(const QString& id) const
{
    for (const auto& entry : m_entries) {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

ShortcutRegistry::Entry* ShortcutRegistry::find(const QString& id)
{
    return const_cast<Entry*>(std::as_const(*this).find(id));
}

QVariantMap ShortcutRegistry::sequences() const
{
    QVariantMap result;
    for (const auto& entry : m_entries)
        result.insert(entry.id, portable(entry.current));
    return result;
}

QString ShortcutSequences::primary(const QString& actionId) const
{
    const auto sequences = entries.value(actionId);
    return sequences.isEmpty() ? QString() : sequences.first();
}

ShortcutSequences ShortcutRegistry::sequenceEntries() const
{
    ShortcutSequences result;
    for (const auto& entry : m_entries)
        result.entries.insert(entry.id, portable(entry.current));
    return result;
}

QVariantList ShortcutRegistry::actions() const
{
    QVariantList result;
    for (const auto& entry : m_entries) {
        result.append(QVariantMap{
            {"id", entry.id},
            {"title", translated(entry.title)},
            {"group", translated(entry.group)},
            {"scope", entry.scope},
            {"sequences", portable(entry.current)},
            {"text", entry.current.isEmpty() ? QString() : entry.current.first().toString(QKeySequence::NativeText)},
            {"defaultText",
             entry.defaults.isEmpty() ? QString() : entry.defaults.first().toString(QKeySequence::NativeText)},
            {"overridden", entry.overridden},
        });
    }
    return result;
}

QList<ShortcutAction> ShortcutRegistry::actionEntries() const
{
    QList<ShortcutAction> result;
    result.reserve(m_entries.size());
    for (const auto& entry : m_entries) {
        ShortcutAction action;
        action.id = entry.id;
        action.title = translated(entry.title);
        action.group = translated(entry.group);
        action.scope = int(entry.scope);
        action.sequences = portable(entry.current);
        action.text = entry.current.isEmpty() ? QString() : entry.current.first().toString(QKeySequence::NativeText);
        action.defaultText =
            entry.defaults.isEmpty() ? QString() : entry.defaults.first().toString(QKeySequence::NativeText);
        action.overridden = entry.overridden;
        result.append(action);
    }
    return result;
}

QString ShortcutRegistry::sequenceFromKey(int key, int modifiers) const
{
    switch (key) {
    case Qt::Key_unknown:
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Meta:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_CapsLock:
        return {};
    default:
        break;
    }
    const auto mask = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
    auto keyModifiers = Qt::KeyboardModifiers(modifiers) & mask;
    // Shifted punctuation reports the produced symbol, which already includes Shift.
    if (key == Qt::Key_Backtab) {
        key = Qt::Key_Tab;
        keyModifiers |= Qt::ShiftModifier;
    }
    return QKeySequence(QKeyCombination(keyModifiers, Qt::Key(key))).toString(QKeySequence::PortableText);
}

QString ShortcutRegistry::displayText(const QString& sequence) const
{
    return QKeySequence(sequence, QKeySequence::PortableText).toString(QKeySequence::NativeText);
}

QString ShortcutRegistry::validate(const QString& sequence) const
{
    const QKeySequence parsed(sequence, QKeySequence::PortableText);
    if (parsed.isEmpty() || parsed.count() != 1)
        return tr("Press a single key combination.");

    const auto combination = parsed[0];
    const auto key = combination.key();
    const bool functionKey = key >= Qt::Key_F1 && key <= Qt::Key_F35;
    // Alt/Option alone selects menu mnemonics on Windows/Linux and types characters on macOS.
    if (!functionKey && !(combination.keyboardModifiers() & (Qt::ControlModifier | Qt::MetaModifier)))
        return tr("Use Ctrl, Cmd or Control together with the key, or a function key.");
    if (reservedSequences().contains(parsed))
        return tr("%1 is reserved by the system.").arg(parsed.toString(QKeySequence::NativeText));
    return {};
}

QString ShortcutRegistry::conflict(const QString& id, const QString& sequence) const
{
    const auto* target = find(id);
    const QKeySequence parsed(sequence, QKeySequence::PortableText);
    if (!target || parsed.isEmpty())
        return {};
    for (const auto& entry : m_entries) {
        if (entry.id != id && overlaps(entry.scope, target->scope) && entry.current.contains(parsed))
            return entry.id;
    }
    return {};
}

QString ShortcutRegistry::title(const QString& id) const
{
    const auto* entry = find(id);
    return entry ? translated(entry->title) : QString();
}

bool ShortcutRegistry::assign(const QString& id, const QString& sequence)
{
    auto* entry = find(id);
    if (!entry || !validate(sequence).isEmpty())
        return false;

    const QKeySequence parsed(sequence, QKeySequence::PortableText);
    for (auto& other : m_entries) {
        if (other.id != id && overlaps(other.scope, entry->scope) && other.current.removeAll(parsed) > 0)
            other.overridden = other.current != other.defaults;
    }
    entry->current = {parsed};
    entry->overridden = entry->current != entry->defaults;
    store();
    return true;
}

bool ShortcutRegistry::clear(const QString& id)
{
    auto* entry = find(id);
    if (!entry)
        return false;
    entry->current.clear();
    entry->overridden = !entry->defaults.isEmpty();
    store();
    return true;
}

bool ShortcutRegistry::reset(const QString& id)
{
    auto* entry = find(id);
    if (!entry)
        return false;
    for (auto& other : m_entries) {
        if (other.id == id || !overlaps(other.scope, entry->scope))
            continue;
        for (const auto& sequence : entry->defaults) {
            if (other.current.removeAll(sequence) > 0)
                other.overridden = other.current != other.defaults;
        }
    }
    entry->current = entry->defaults;
    entry->overridden = false;
    store();
    return true;
}

void ShortcutRegistry::resetAll()
{
    for (auto& entry : m_entries) {
        entry.current = entry.defaults;
        entry.overridden = false;
    }
    store();
}

void ShortcutRegistry::load()
{
    if (!m_settings)
        return;
    const auto overrides = m_settings->value(overridesKey).toMap();
    for (auto it = overrides.cbegin(); it != overrides.cend(); ++it) {
        auto* entry = find(it.key());
        if (!entry)
            continue;
        const auto value = it.value().toString();
        if (value.isEmpty()) {
            entry->current.clear();
        } else if (validate(value).isEmpty()) {
            entry->current = {QKeySequence(value, QKeySequence::PortableText)};
        } else {
            continue;
        }
        entry->overridden = entry->current != entry->defaults;
    }
    // An override may take a sequence that another action still uses by default.
    for (auto& entry : m_entries) {
        if (!entry.overridden || entry.current.isEmpty())
            continue;
        for (auto& other : m_entries) {
            if (&other != &entry && !other.overridden && overlaps(entry.scope, other.scope))
                other.current.removeAll(entry.current.first());
        }
    }
    for (auto& entry : m_entries)
        entry.overridden = entry.current != entry.defaults;
}

void ShortcutRegistry::store()
{
    if (m_settings) {
        QVariantMap overrides;
        for (const auto& entry : m_entries) {
            if (entry.overridden)
                overrides.insert(entry.id, entry.current.isEmpty()
                                               ? QString()
                                               : entry.current.first().toString(QKeySequence::PortableText));
        }
        m_settings->setValue(overridesKey, overrides);
    }
    emit changed();
}
