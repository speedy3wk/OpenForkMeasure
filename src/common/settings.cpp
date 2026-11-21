/**
 *  OSM
 *  Copyright (C) 2019  Pavel Smokotnin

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
#include "settings.h"
#include "workingfolder.h"

#include <QDebug>

QSettings *Settings::m_settings = nullptr;

namespace {

bool validSettingsPath(const QString &path)
{
    return !path.isEmpty() && !path.startsWith('/') && !path.endsWith('/') &&
           !path.split('/').contains(QStringLiteral("..")) &&
           !path.split('/').contains(QString());
}

}

Settings::Settings(const QString &group, QObject *parent) : QObject(parent), m_group(group)
{
    if (!m_settings) {
        Settings::m_settings = new QSettings(
            workingfolder::settingsFilePath(),
            QSettings::IniFormat
        );
    }
}
void Settings::setValue(const QString &key, const QVariant &value)
{
    group_guard guard(m_group);
    m_settings->setValue(key, value);
}
QVariant Settings::value(const QString &key, const QVariant &defaultValue)
{
    group_guard guard(m_group);
    QVariant value = m_settings->value(key);
    if (!value.isValid() && defaultValue.isValid()) {
        m_settings->setValue(key, defaultValue);
        value = m_settings->value(key);
    }
    return value;
}
Settings *Settings::getGroup(const QString &groupName)
{
    return new Settings(groupName, this);
}

Settings *Settings::getSubGroup(const QString &groupName)
{
    return getGroup(m_group + groupName);
}

QString Settings::scopedGroup(const QString &groupName) const
{
    return m_group.isEmpty() ? groupName : m_group + '/' + groupName;
}

Settings *Settings::getScopedGroup(const QString &groupName, QObject *owner)
{
    if (!validSettingsPath(groupName) || !owner) {
        qWarning() << "Invalid settings group or owner:" << groupName;
        return nullptr;
    }
    return new Settings(scopedGroup(groupName), owner);
}

QVariantMap Settings::groupValues(const QString &groupName) const
{
    QVariantMap values;
    if (!validSettingsPath(groupName)) {
        qWarning() << "Invalid settings group:" << groupName;
        return values;
    }
    group_guard guard(scopedGroup(groupName));
    for (const auto &key : m_settings->allKeys())
        values.insert(key, m_settings->value(key));
    return values;
}

bool Settings::replaceGroups(const QMap<QString, QVariantMap> &groups)
{
    for (auto group = groups.cbegin(); group != groups.cend(); ++group) {
        if (!validSettingsPath(group.key())) {
            qWarning() << "Invalid settings group:" << group.key();
            return false;
        }
        for (auto value = group->cbegin(); value != group->cend(); ++value) {
            if (!validSettingsPath(value.key())) {
                qWarning() << "Invalid settings key:" << value.key();
                return false;
            }
        }
    }

    QMap<QString, QVariantMap> previous;
    for (auto group = groups.cbegin(); group != groups.cend(); ++group)
        previous.insert(group.key(), groupValues(group.key()));

    const auto writeGroups = [this](const QMap<QString, QVariantMap> &data) {
        for (auto group = data.cbegin(); group != data.cend(); ++group) {
            group_guard guard(scopedGroup(group.key()));
            m_settings->remove(QString());
            for (auto value = group->cbegin(); value != group->cend(); ++value)
                m_settings->setValue(value.key(), value.value());
        }
        m_settings->sync();
    };
    writeGroups(groups);
    if (m_settings->status() == QSettings::NoError)
        return true;

    qWarning() << "Could not persist settings groups:" << m_settings->status();
    writeGroups(previous);
    return false;
}

bool Settings::setPersistentValue(const QString &key, const QVariant &value)
{
    if (!validSettingsPath(key)) {
        qWarning() << "Invalid settings key:" << key;
        return false;
    }
    group_guard guard(m_group);
    // Never rewrite the whole settings file when the persisted value is
    // unchanged. QSettings::sync() rewrites the entire INI, so repeated
    // identical writes (e.g. from UI polling) would otherwise accumulate
    // gigabytes of disk traffic for no change.
    if (m_settings->contains(key) && m_settings->value(key) == value)
        return true;
    const bool existed = m_settings->contains(key);
    const auto previous = m_settings->value(key);
    m_settings->setValue(key, value);
    m_settings->sync();
    if (m_settings->status() == QSettings::NoError)
        return true;

    qWarning() << "Could not persist setting:" << key << m_settings->status();
    if (existed)
        m_settings->setValue(key, previous);
    else
        m_settings->remove(key);
    m_settings->sync();
    return false;
}

bool Settings::removeTree(const QString &groupName)
{
    if (!validSettingsPath(groupName)) {
        qWarning() << "Invalid settings group:" << groupName;
        return false;
    }
    {
        group_guard guard(m_group);
        m_settings->remove(groupName);
    }
    return flush();
}

bool Settings::flush()
{
    m_settings->sync();
    if (m_settings->status() != QSettings::NoError) {
        qWarning() << "Could not sync settings:" << m_settings->status();
        return false;
    }
    return true;
}
