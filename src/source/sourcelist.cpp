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
#include <algorithm>
#include <qmath.h>
#include <QUrl>
#include <QJsonDocument>
#include <QJsonArray>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

#include "common/wavfile.h"
#include "filtersource.h"
#include "inputsource.h"
#include "source/sourcelist.h"
#include "model/sourcemodel.h"
#include "source/equalizer.h"
#include "source/group.h"
#include "source/sourcewindowing.h"
#include "standardline.h"
#include "remote/items/groupitem.h"
#include "union.h"

namespace {

bool locallyStorable(const Shared::Source &source)
{
    return std::dynamic_pointer_cast<InputSource>(source) ||
           std::dynamic_pointer_cast<Union>(source) ||
           std::dynamic_pointer_cast<FilterSource>(source) ||
           std::dynamic_pointer_cast<Windowing>(source);
}

bool safeForBulkRemoval(const Shared::Source &source)
{
    if (std::dynamic_pointer_cast<InputSource>(source) ||
        (source && source->objectName().startsWith("Remote")))
        return false;
    if (auto group = std::dynamic_pointer_cast<Source::Group>(source)) {
        for (const auto &child : group->sourceList()->items())
            if (!safeForBulkRemoval(child))
                return false;
    }
    return bool(source);
}

QJsonDocument readSourceJsonDocument(const QUrl &fileName) noexcept
{
    QFile loadFile(fileName.toLocalFile());
    if (!loadFile.open(QIODevice::ReadOnly)) {
        qWarning("Couldn't open file");
        return {};
    }
    const QByteArray saveData = loadFile.readAll();
    QJsonDocument loadedDocument(QJsonDocument::fromJson(saveData));
    if (loadedDocument.isNull() || loadedDocument.isEmpty())
        return {};
    return loadedDocument;
}

// Maps upstream Open Sound Meter (.osm) source-list JSON to OpenForkMeasure's schema before
// passing it to SourceList::fromJSON, so the core deserializer keeps only current OFM type keys:
// - "Measurement" (upstream live audio source) -> "Input"
// - Nested "Group" source lists are mapped recursively
// - StandardLine without "transformMode" keeps StandardLine::fromJSON's FFT14 default
// - Fork-only InputSource keys (locationCorrection, levelResponse, lastCalibration) and
//   "analysis" trace flags are optional and take their defaults when absent.
QJsonArray mapOsmSourceList(const QJsonArray &list) noexcept
{
    QJsonArray mapped;
    for (const auto &entry : list) {
        if (!entry.isObject()) {
            mapped.append(entry);
            continue;
        }
        QJsonObject object = entry.toObject();
        const QString type = object.value(QLatin1String("type")).toString();
        if (type == QLatin1String("Measurement")) {
            object[QLatin1String("type")] = QLatin1String("Input");
        } else if (type == QLatin1String("Group")) {
            QJsonObject data = object.value(QLatin1String("data")).toObject();
            if (data.value(QLatin1String("list")).isArray()) {
                data[QLatin1String("list")] = mapOsmSourceList(data.value(QLatin1String("list")).toArray());
                object[QLatin1String("data")] = data;
            }
        }
        mapped.append(object);
    }
    return mapped;
}

QJsonDocument mapOsmDocument(const QJsonDocument &document, const QUrl &fileName) noexcept
{
    if (QFileInfo(fileName.toLocalFile()).suffix().compare(QLatin1String("osm"), Qt::CaseInsensitive) != 0)
        return document;

    QJsonObject root = document.object();
    if (root.value(QLatin1String("type")).toString() == QLatin1String("sourcelsist") &&
        root.value(QLatin1String("list")).isArray()) {
        root[QLatin1String("list")] = mapOsmSourceList(root.value(QLatin1String("list")).toArray());
        return QJsonDocument(root);
    }
    return document;
}

}

SourceList::SourceList(QObject *parent, bool appendInput) :
    QObject(parent),
    m_items(0), m_checked(),
    m_colorIndex(3),
    m_selected(-1),
    m_appendInput(appendInput),
    m_mutex()
{
    qRegisterMetaType<SourceList *>("SourceList*");
    m_items.reserve(64);

    if (appendInput) {
        add<InputSource>();
    }
}
SourceList *SourceList::clone(QObject *parent, QUuid filter, bool unrollGroups) const
{
    SourceList *list = new SourceList(parent, false);
    list->appendItemsFrom(this, filter, unrollGroups);

    return list;
}

namespace {
SourceList *groupSources(const Shared::Source &item)
{
    if (const auto group = std::dynamic_pointer_cast<Source::Group>(item))
        return group->sourceList();
    if (const auto group = std::dynamic_pointer_cast<remote::GroupItem>(item))
        return group->sourceList();
    return nullptr;
}
}

void SourceList::appendClonedItem(const SourceList *list, const Shared::Source &item, QUuid filter, bool unrollGroups)
{
    if (!item || item.uuid() == filter)
        return;
    if (unrollGroups) {
        if (const auto *children = groupSources(item)) {
            appendItemsFrom(children, filter, true);
            return;
        }
    }
    appendItem(item, false);
    setTraceFlags(item.uuid(), list->traceFlags(item.uuid()));
}

void SourceList::removeClonedItem(const Shared::Source &item, QUuid filter, bool unrollGroups)
{
    if (!item || item.uuid() == filter)
        return;
    if (unrollGroups) {
        if (const auto *children = groupSources(item)) {
            disconnect(children, nullptr, this, nullptr);
            for (const auto &child : children->items())
                removeClonedItem(child, filter, true);
            return;
        }
    }
    removeItem(item, false);
}

void SourceList::appendItemsFrom(const SourceList *list, QUuid filter, bool unrollGroups)
{
    for (const auto &item : list->items())
        appendClonedItem(list, item, filter, unrollGroups);

    connect(list, &SourceList::preItemRemoved, this, [this, list, filter, unrollGroups](QUuid uuid) {
        removeClonedItem(list->getByUUid(uuid), filter, unrollGroups);
    });
    connect(list, &SourceList::postItemAppended, this, [this, list, filter, unrollGroups](const Shared::Source &item) {
        appendClonedItem(list, item, filter, unrollGroups);
    });
    connect(list, &SourceList::traceMetadataChanged, this, [this, list](QUuid id) {
        if (getIndexByUUid(id) >= 0)
            setTraceFlags(id, list->traceFlags(id));
    });
    if (!unrollGroups) {
        connect(list, &SourceList::preItemMoved, this, [this, list](int from, int to) {
            const auto moving = list->get(from);
            const int current = moving ? getIndexByUUid(moving.uuid()) : -1;
            if (current < 0)
                return;
            int destination = count() - 1;
            for (int i = to + (from < to ? 1 : 0); i < list->count(); ++i) {
                if (i == from)
                    continue;
                const auto following = list->get(i);
                const int index = following ? getIndexByUUid(following.uuid()) : -1;
                if (index >= 0) {
                    destination = index - (current < index ? 1 : 0);
                    break;
                }
            }
            if (current != destination)
                move(current, destination);
        });
    }
}

QUuid SourceList::firstSource() const noexcept
{
    if (m_items.count() == 0) {
        return {};
    }
    auto first = m_items.at(0);
    return first ? first->uuid() : QUuid();
}

const QVector<Shared::Source> &SourceList::items() const
{
    return m_items;
}

SourceList::iterator SourceList::begin() noexcept
{
    return m_items.begin();
}
SourceList::iterator SourceList::end() noexcept
{
    return m_items.end();
}
SourceList::const_iterator SourceList::cbegin() const noexcept
{
    return m_items.cbegin();
}
SourceList::const_iterator SourceList::cend() const noexcept
{
    return m_items.cend();
}
int SourceList::count() const noexcept
{
    return static_cast<int>(m_items.size());
}
const Shared::Source &SourceList::get_ref(int i) const noexcept
{
    if (i < 0 || i >= m_items.size()) {
        static Shared::Source s;
        return s;
    }

    return m_items.at(i);
}

unsigned int SourceList::size() const
{
    return static_cast<unsigned int>(m_items.size());
}

Shared::Source SourceList::get(int i) const noexcept
{
    return get_ref(i);
}

std::lock_guard<std::mutex> SourceList::lock() const
{
    return std::lock_guard<std::mutex> {m_mutex};
}
Shared::Source SourceList::getByUUid(QUuid id) const noexcept
{
    for (auto &item : m_items) {
        if (item && item->uuid() == id) {
            return item;
        }

        if (auto group = std::dynamic_pointer_cast<Source::Group>(item)) {
            auto found = group->sourceList()->getByUUid(id);
            if (found) {
                return found;
            }
        }
        if (auto group = std::dynamic_pointer_cast<remote::GroupItem>(item)) {
            auto found = group->sourceList()->getByUUid(id);
            if (found) {
                return found;
            }
        }
    }

    return {};
}

int SourceList::getIndexByUUid(QUuid id) const noexcept
{
    int index = 0;
    for (auto &item : m_items) {
        if (item && item->uuid() == id) {
            return index;
        }
        index++;
    }

    return -1;
}

QUuid SourceList::getUUid(int i) const noexcept
{
    if (i < 0 || i >= m_items.size())
        return QUuid{};

    return m_items.at(i)->uuid();
}

bool SourceList::appendInput() const noexcept
{
    return m_appendInput;
}

void SourceList::setAppendInput(bool append)
{
    if (m_appendInput == append)
        return;
    m_appendInput = append;
    emit appendInputChanged();
}

void SourceList::clean() noexcept
{
    const bool hadItems = !m_items.isEmpty();
    {
        auto guard = lock();
        m_selected = -1;
        m_checked.clear();
        emit selectedChanged();
        while (m_items.size() > 0) {
            auto item = get_ref(0);
            emit preItemRemoved(item.uuid());
            m_items.removeAt(0);
            unwatchItem(item);
            emit postItemRemoved();
            if (item)
                item->destroy();
        }
        std::lock_guard traceGuard(m_traceMutex);
        m_traceFlags.clear();
        m_colorIndex = 3;
    }
    if (hadItems)
        emit countChanged();
}
void SourceList::reset() noexcept
{
    clean();
    m_checked.clear();
    add<InputSource>();
}
bool SourceList::move(int from, int to) noexcept
{
    if (from < 0 || from >= m_items.size() || to < 0 || to >= m_items.size()) {
        qWarning() << "Cannot move a source outside the list:" << from << to;
        return false;
    }
    if (from == to)
        return false;

    const int oldSelected = m_selected;
    int nextSelected = oldSelected;
    if (oldSelected == from)
        nextSelected = to;
    else if (from < to && oldSelected > from && oldSelected <= to)
        --nextSelected;
    else if (from > to && oldSelected >= to && oldSelected < from)
        ++nextSelected;
    emit preItemMoved(from, to);
    m_items.move(from, to);
    emit postItemMoved();
    if (m_selected != nextSelected || oldSelected != nextSelected) {
        m_selected = nextSelected;
        emit selectedChanged();
    }

    return true;
}

bool SourceList::moveToGroup(QUuid targetId, QUuid groupId)
{
    Shared::Source sharedTarget = getByUUid(targetId);
    Shared::Source sharedGroup  = getByUUid(groupId);

    if (sharedTarget && sharedTarget != sharedGroup)
        if (auto group = std::dynamic_pointer_cast<Source::Group>(sharedGroup))
            return moveItemTo(targetId, group->sourceList());
    clearTraceError();
    return failTrace(tr("The source or destination group is unavailable."));
}

bool SourceList::moveItemTo(QUuid id, SourceList *destination)
{
    clearTraceError();
    const int index = getIndexByUUid(id);
    if (index < 0 || !destination || destination == this)
        return failTrace(tr("The source or destination group is unavailable."));
    const auto item = get(index);
    if (!item)
        return failTrace(tr("The source is unavailable."));
    if (isRemote() || item->objectName().startsWith("Remote"))
        return failTrace(tr("Remote sources cannot be moved locally."));
    if (!destination->acceptsTraces())
        return failTrace(tr("Sources can only be moved into a local analysis group."));
    if (auto group = std::dynamic_pointer_cast<Source::Group>(item))
        if (group->sourceList()->containsList(destination))
            return failTrace(tr("A group cannot be moved into itself."));
    const auto existing = destination->getByUUid(id);
    if (existing && existing != item)
        return failTrace(tr("The destination already contains this source."));
    const auto flags = traceFlags(id);
    removeItem(item, false);
    destination->appendItem(item);
    destination->setTraceFlags(id, flags);
    return true;
}

SourceList *SourceList::groupList(int index) const
{
    const auto group = std::dynamic_pointer_cast<Source::Group>(get(index));
    return group ? group->sourceList() : nullptr;
}

bool SourceList::acceptsTraces() const
{
    return !qobject_cast<Source::Equalizer *>(parent()) && !isRemote();
}

bool SourceList::isRemote() const
{
    return qobject_cast<remote::GroupItem *>(parent());
}

bool SourceList::containsList(const SourceList *list) const
{
    if (this == list)
        return true;
    for (const auto &item : m_items) {
        if (auto group = std::dynamic_pointer_cast<Source::Group>(item)) {
            if (group->sourceList()->containsList(list))
                return true;
        } else if (auto group = std::dynamic_pointer_cast<remote::GroupItem>(item)) {
            if (group->sourceList()->containsList(list))
                return true;
        } else if (auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(item)) {
            if (equalizer->sourceList()->containsList(list))
                return true;
        }
    }
    return false;
}

QString SourceList::traceError() const
{
    return m_traceError;
}

bool SourceList::failTrace(const QString &message)
{
    qWarning().noquote() << "Analysis traces:" << message;
    if (m_traceError != message) {
        m_traceError = message;
        emit traceErrorChanged();
    }
    return false;
}

void SourceList::clearTraceError()
{
    if (!m_traceError.isEmpty()) {
        m_traceError.clear();
        emit traceErrorChanged();
    }
}

unsigned SourceList::traceFlags(QUuid id) const
{
    std::lock_guard guard(m_traceMutex);
    return m_traceFlags.value(id);
}

void SourceList::setTraceFlags(QUuid id, unsigned flags)
{
    {
        std::lock_guard guard(m_traceMutex);
        if (m_traceFlags.value(id) == flags)
            return;
        if (flags)
            m_traceFlags.insert(id, flags);
        else
            m_traceFlags.remove(id);
    }
    emit traceMetadataChanged(id);
}

bool SourceList::traceProtected(QUuid id) const
{
    return traceFlags(id) & ProtectedTrace;
}

bool SourceList::traceFavorite(QUuid id) const
{
    return traceFlags(id) & FavoriteTrace;
}

bool SourceList::containsProtectedTrace() const
{
    for (const auto &item : m_items)
        if (item && !canRemoveTrace(item.uuid()))
            return true;
    return false;
}

bool SourceList::canRemoveTrace(QUuid id) const
{
    const int index = getIndexByUUid(id);
    if (index < 0 || traceProtected(id))
        return false;
    const auto item = get(index);
    if (auto group = std::dynamic_pointer_cast<Source::Group>(item))
        return !group->sourceList()->containsProtectedTrace();
    if (auto group = std::dynamic_pointer_cast<remote::GroupItem>(item))
        return !group->sourceList()->containsProtectedTrace();
    if (auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(item))
        return !equalizer->sourceList()->containsProtectedTrace();
    return bool(item);
}

bool SourceList::selectedAnalysisTraces(const QStringList &ids, QVector<Shared::Source> &selected)
{
    if (ids.isEmpty())
        return failTrace(tr("Select at least one trace."));
    QSet<QUuid> seen;
    for (const auto &value : ids) {
        const QUuid id(value);
        const int index = getIndexByUUid(id);
        if (id.isNull() || index < 0 || seen.contains(id) || !get(index))
            return failTrace(tr("A selected trace is no longer available."));
        seen.insert(id);
        selected.append(get(index));
    }
    return true;
}

bool SourceList::setAnalysisTraceFlag(const QStringList &ids, unsigned flag, bool enabled)
{
    clearTraceError();
    QVector<Shared::Source> selected;
    if (!selectedAnalysisTraces(ids, selected))
        return false;
    if (qobject_cast<remote::GroupItem *>(parent()))
        return failTrace(tr("Remote trace flags cannot be saved in the local project."));
    for (const auto &item : selected)
        if (item->objectName().startsWith("Remote"))
            return failTrace(tr("Remote trace flags cannot be saved in the local project."));
    for (const auto &item : selected) {
        const auto flags = traceFlags(item.uuid());
        setTraceFlags(item.uuid(), enabled ? flags | flag : flags & ~flag);
    }
    return true;
}

bool SourceList::setTraceProtected(const QStringList &ids, bool enabled)
{
    return setAnalysisTraceFlag(ids, ProtectedTrace, enabled);
}

bool SourceList::setTraceFavorite(const QStringList &ids, bool enabled)
{
    return setAnalysisTraceFlag(ids, FavoriteTrace, enabled);
}

bool SourceList::removeAnalysisTraces(const QStringList &ids)
{
    clearTraceError();
    QVector<Shared::Source> selected;
    if (!selectedAnalysisTraces(ids, selected))
        return false;
    for (const auto &item : selected) {
        if (!canRemoveTrace(item.uuid()))
            return failTrace(tr("A selected trace or a trace in its group is protected."));
        if (!safeForBulkRemoval(item))
            return failTrace(tr("Live and remote measurements cannot be deleted with a bulk action."));
    }
    for (const auto &item : selected)
        removeItem(item);
    return true;
}

SourceList *SourceList::originFor(QUuid id)
{
    if (getIndexByUUid(id) >= 0)
        return this;
    for (const auto &item : m_items) {
        if (auto group = std::dynamic_pointer_cast<Source::Group>(item)) {
            if (auto *origin = group->sourceList()->originFor(id))
                return origin;
        } else if (auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(item)) {
            if (equalizer->sourceList()->getIndexByUUid(id) >= 0)
                return this;
        }
    }
    return nullptr;
}

bool SourceList::storeInOrigin(const Shared::Source &item)
{
    clearTraceError();
    if (!item || !locallyStorable(item))
        return failTrace(tr("This source cannot be stored as a local trace."));
    auto *origin = originFor(item.uuid());
    if (!origin)
        return failTrace(tr("The source's analysis group is no longer available."));
    const auto stored = item->store();
    if (!stored)
        return failTrace(tr("The source could not be stored."));
    stored->setActive(true);
    origin->appendItem(stored, true);
    return true;
}

bool SourceList::storeAnalysisTraces(const QStringList &ids)
{
    clearTraceError();
    QVector<Shared::Source> selected;
    if (!selectedAnalysisTraces(ids, selected))
        return false;
    if (qobject_cast<Source::Equalizer *>(parent()) || qobject_cast<remote::GroupItem *>(parent()))
        return failTrace(tr("Store these sources individually from their properties."));
    for (const auto &item : selected)
        if (!locallyStorable(item))
            return failTrace(tr("A selected source cannot be stored as a local trace."));
    QVector<Shared::Source> stored;
    for (const auto &item : selected) {
        auto copy = item->store();
        if (!copy)
            return failTrace(tr("A selected source could not be stored."));
        stored.append(copy);
    }
    for (const auto &copy : stored) {
        copy->setActive(true);
        appendItem(copy, true);
    }
    return true;
}

bool SourceList::groupAnalysisTraces(const QStringList &ids)
{
    clearTraceError();
    QVector<Shared::Source> selected;
    if (!ids.isEmpty() && !selectedAnalysisTraces(ids, selected))
        return false;
    if (!acceptsTraces())
        return failTrace(tr("Groups can only be added to a local analysis group."));
    for (const auto &item : selected)
        if (item->objectName().startsWith("Remote"))
            return failTrace(tr("Remote sources cannot be moved locally."));
    std::sort(selected.begin(), selected.end(), [this](const auto &a, const auto &b) {
        return indexOf(a) < indexOf(b);
    });
    const int position = selected.isEmpty() ? -1 : indexOf(selected.first());
    auto group = std::dynamic_pointer_cast<Source::Group>(add<Source::Group>());
    if (!group)
        return failTrace(tr("The group could not be created."));
    for (const auto &item : selected)
        if (!moveItemTo(item.uuid(), group->sourceList()))
            return false;
    const int groupIndex = indexOf(group->uuid());
    if (position >= 0 && groupIndex != position)
        move(groupIndex, position);
    return true;
}

bool SourceList::averageAnalysisTraces(const QStringList &ids, int type)
{
    clearTraceError();
    QVector<Shared::Source> selected;
    if (!selectedAnalysisTraces(ids, selected))
        return false;
    if (qobject_cast<Source::Equalizer *>(parent()) || qobject_cast<remote::GroupItem *>(parent()))
        return failTrace(tr("An average can only be added to a local analysis group."));
    if (type < Union::Vector || type > Union::Power)
        return failTrace(tr("Choose a valid averaging method."));
    QString error;
    const auto averageType = static_cast<Union::Type>(type);
    if (!Union::validateAverageSources(selected, averageType, &error))
        return failTrace(error);
    auto average = std::make_shared<Union>();
    average->setCount(static_cast<int>(selected.size()));
    average->setType(averageType);
    average->setOperation(Union::Avg);
    for (int i = 0; i < selected.size(); ++i)
        if (!average->setSource(i, selected.at(i)))
            return failTrace(tr("The average could not connect a selected source."));
    average->setActive(true);
    appendItem(Shared::Source(average), true);
    return true;
}

int SourceList::indexOf(const Shared::Source &item) const noexcept
{
    return static_cast<int>(m_items.indexOf(item));
}

int SourceList::indexOf(const QUuid &id) const noexcept
{
    for (auto &e : m_items) {
        if (e) {
            if (e->uuid() == id) {
                return static_cast<int>(m_items.indexOf(e));
            }
        }
    }

    return -1;
}

QJsonArray SourceList::toJSON() const noexcept
{
    QJsonArray data;
    for (int i = 0; i < m_items.size(); ++i) {
        auto &item = m_items.at(i);
        if (!item) {
            continue;
        }
        QJsonObject itemJson;
        itemJson["type"] = item->objectName();
        itemJson["data"] = item->toJSON();
        const auto flags = traceFlags(item.uuid());
        if (flags)
            itemJson["analysis"] = QJsonObject{{"protected", bool(flags & ProtectedTrace)},
                                               {"favorite", bool(flags & FavoriteTrace)}};
        data.append(itemJson);
    }
    return data;
}

void SourceList::fromJSON(const QJsonArray &list, const SourceList *topList) noexcept
{
    enum LoadType {InputType, StoredType, UnionType, StandardLineType, FilterType, WindowingType, GroupType, EqualizerType};
    static std::map<QString, LoadType> typeMap = {
        {"Input",        InputType},
        {"Stored",       StoredType},
        {"Union",        UnionType},
        {"StandardLine", StandardLineType},
        {"Filter",       FilterType},
        {"Windowing",    WindowingType},
        {"Group",        GroupType},
        {"Equalizer",    EqualizerType}
    };

    clean();

    for (const auto &item : list) {
        auto object = item.toObject();

        if (typeMap.find(object["type"].toString()) == typeMap.end())
            continue;

        const int previousCount = count();
        switch (typeMap.at(object["type"].toString())) {
        case InputType:
            loadObject<InputSource>(object["data"].toObject(), topList);
            break;

        case StoredType:
            loadObject<Stored>(object["data"].toObject(), topList);
            break;

        case UnionType:
            loadObject<Union>(object["data"].toObject(), topList);
            break;

        case StandardLineType:
            loadObject<StandardLine>(object["data"].toObject(), topList);
            break;

        case FilterType:
            loadObject<FilterSource>(object["data"].toObject(), topList);
            break;

        case WindowingType:
            loadObject<Windowing>(object["data"].toObject(), topList);
            break;

        case GroupType:
            loadObject<Source::Group>(object["data"].toObject(), topList);
            break;

        case EqualizerType:
            loadObject<Source::Equalizer>(object["data"].toObject(), topList);
            break;
        }
        if (count() > previousCount && object.contains("analysis")) {
            const auto metadata = object.value("analysis");
            if (!metadata.isObject()) {
                qWarning() << "Invalid analysis trace metadata";
                continue;
            }
            const auto properties = metadata.toObject();
            const auto protectedValue = properties.value("protected");
            const auto favoriteValue = properties.value("favorite");
            if ((!protectedValue.isUndefined() && !protectedValue.isBool()) ||
                (!favoriteValue.isUndefined() && !favoriteValue.isBool())) {
                qWarning() << "Invalid analysis trace protection or favorite flag";
                continue;
            }
            unsigned flags = 0;
            if (protectedValue.toBool())
                flags |= ProtectedTrace;
            if (favoriteValue.toBool())
                flags |= FavoriteTrace;
            setTraceFlags(get(previousCount).uuid(), flags);
        }
    }
}

bool SourceList::save(const QUrl &fileName) const noexcept
{
    QString addSuffix = "";

    QFileInfo fileInfo(fileName.toLocalFile());
    if (fileInfo.completeSuffix().size() == 0) {
        addSuffix = ".ofm";
    }

    // QSaveFile writes to a temporary file and replaces the target on commit, so a failed
    // write cannot truncate an existing analysis file.
    QSaveFile saveFile(fileName.toLocalFile() + addSuffix);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        qWarning("Couldn't open file");
        return false;
    }
    auto guard = lock();

    QJsonObject object;
    object["type"] = "sourcelsist";

    auto data = toJSON();
    object["list"] = data;
    object["selected"] = m_selected;

    QJsonDocument document(object);
    if (saveFile.write(document.toJson(QJsonDocument::JsonFormat::Compact)) != -1 && saveFile.commit()) {
        return true;
    }

    return false;
}
bool SourceList::load(const QUrl &fileName) noexcept
{
    QJsonDocument loadedDocument = readSourceJsonDocument(fileName);
    if (loadedDocument.isNull())
        return false;
    loadedDocument = mapOsmDocument(loadedDocument, fileName);

    enum LoadType {ListType, StoredType, EqualizerType};
    static std::map<QString, LoadType> typeMap = {
        {"sourcelsist", ListType},
        {"stored",      StoredType},
        {"Equalizer",   EqualizerType}
    };

    const QString rootType = loadedDocument["type"].toString();
    if (typeMap.find(rootType) != typeMap.end()) {
        switch (typeMap.at(rootType)) {
        case ListType:
            return loadList(loadedDocument, fileName);

        case StoredType:
            return loadObject<Stored>(loadedDocument["data"].toObject(), this);

        case EqualizerType:
            return loadObject<Source::Equalizer>(loadedDocument["data"].toObject(), this);
        }
    }

    return false;
}

bool SourceList::importSourceFile(const QUrl &fileName) noexcept
{
    QJsonDocument loadedDocument = readSourceJsonDocument(fileName);
    if (loadedDocument.isNull())
        return false;
    loadedDocument = mapOsmDocument(loadedDocument, fileName);

    const QString rootType = loadedDocument["type"].toString();
    if (rootType == QLatin1String("stored"))
        return loadObject<Stored>(loadedDocument["data"].toObject(), this);
    if (rootType == QLatin1String("Equalizer"))
        return loadObject<Source::Equalizer>(loadedDocument["data"].toObject(), this);
    if (rootType == QLatin1String("sourcelsist")) {
        if (!loadedDocument.object().value("list").isArray())
            return false;
        // Load into a temporary SourceList so Union/Windowing UUID references resolve within
        // the imported project before transferring items into the active list.
        SourceList imported(nullptr, false);
        if (!imported.loadList(loadedDocument, fileName))
            return false;
        while (imported.count() > 0) {
            auto item = imported.get(0);
            const auto flags = imported.traceFlags(item.uuid());
            imported.removeItem(item, false);
            if (!item || getByUUid(item->uuid()))
                continue;
            appendItem(item, false);
            if (flags)
                setTraceFlags(item.uuid(), flags);
            nextColor();
        }
        return true;
    }

    return false;
}

bool SourceList::import(const QUrl &fileName, int type)
{
    if (type == -1) {
        QFileInfo info(fileName.toLocalFile());
        auto ext = info.suffix().toLower();
        if (ext == "txt" || ext == "cal") {
            type = TRANSFER_TXT;
        } else if (ext == "csv") {
            type = TRANSFER_CSV;
        } else if (ext == "frd") {
            type = TRANSFER_FRD;
        } else if (ext == "wav") {
            type = IMPULSE_WAV;
        } else if (ext == "osm" || ext == "ofm") {
            type = SOURCE_FILE;
        } else {
            type = TRANSFER_TXT;
        }
    }

    switch (type) {
    case TRANSFER_TXT:
        return importFile(fileName, "\t");

    case TRANSFER_CSV:
        return importFile(fileName, ",");

    case IMPULSE_TXT:
        return importImpulse(fileName, "\t");

    case IMPULSE_CSV:
        return importImpulse(fileName, ",");

    case IMPULSE_WAV:
        return importWav(fileName);

    case TRANSFER_FRD:
        return importFile(fileName, QString(), true);

    case SOURCE_FILE:
        return importSourceFile(fileName);
    }
    return false;
}

bool SourceList::importFile(const QUrl &fileName, const QString &separator, bool splitWhitespace)
{
    QFile file(fileName.toLocalFile());
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("Couldn't open file");
        return false;
    }

    QString notes = "Imported from " + fileName.toDisplayString(QUrl::PreferLocalFile);
    char line[1024];
    bool fOk, mOk;
    float frequency, magnitude = 0.f, coherence = 1.f, maxMagnitude = -100;
    Complex phase;

    std::vector<Abstract::Source::FTData> d;
    d.reserve(480); //48 ppo
    auto s = std::make_shared<Stored>();
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));

    while (file.readLine(line, 1024) > 0) {
        QString qLine(line);
        auto list = splitWhitespace ? qLine.trimmed().split(whitespace, Qt::SkipEmptyParts)
                                    : qLine.split(separator);
        fOk = mOk = false;

        if (list.size() > 1) {
            frequency = list[0].replace(",", ".").toFloat(&fOk);
            magnitude = list[1].replace("*", "0").replace(",", ".").toFloat(&mOk);
            phase.polar(M_PI * (list.size() > 2 ? list[2].replace("*", "0").replace(",", ".").toFloat() : 0) / 180.f);

            bool coherenceOk = false;
            coherence = (list.size() > 3 ? list[3].replace("*", "0").replace(",", ".").toFloat(&coherenceOk) : 1);

            if (fOk && mOk && list.size() > 1) {
                if (magnitude > maxMagnitude) {
                    maxMagnitude = magnitude;
                }
                if (!coherenceOk) {
                    coherence = 1;
                }

                d.push_back({
                    frequency,
                    magnitude,
                    magnitude,
                    phase,
                    coherence,
                    magnitude,
                    NAN
                });
            }
        }
    }

    bool absolute_scale = maxMagnitude > 30;
    for (auto &row : d) {
        row.module    = std::pow(10.f, (row.module    + (absolute_scale ? 0 : 70) - 140) / 20.f);
        row.magnitude = std::pow(10.f, (row.magnitude - (absolute_scale ? maxMagnitude : 0)      ) / 20.f);
    }
    s->setFrequencyDomainData(std::move(d));
    s->setName(fileName.fileName());
    s->setNotes(notes);
    s->setActive(true);
    Shared::Source shared{ s };
    appendItem(shared, true);
    return true;
}

QList<QUuid> SourceList::checked() const
{
    return m_checked;
}

void SourceList::setChecked(const QList<QUuid> &checked)
{
    m_checked.clear();
    for (auto &uuid : checked) {
        if (getIndexByUUid(uuid) > -1) {
            check(uuid);
        }
    }
}
bool SourceList::importImpulse(const QUrl &fileName, QString separator)
{
    QFile file(fileName.toLocalFile());
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("Couldn't open file");
        return false;
    }

    QString notes = "Imported from " + fileName.toDisplayString(QUrl::PreferLocalFile);
    char line[1024];
    float time, value;

    std::vector<Abstract::Source::TimeData> d;
    d.reserve(6720); //140ms @ 48kHz
    auto s = std::make_shared<Stored>();

    while (file.readLine(line, 1024) > 0) {
        QString qLine(line);
        auto list = qLine.split(separator);

        if (list.size() > 1) {
            time = list[0].replace(",", ".").toFloat();
            value = list[1].replace("*", "0").replace(",", ".").toFloat();

            d.push_back({
                time,
                value
            });

        }
    }

    s->setTimeDomainData(std::move(d));
    s->setName(fileName.fileName());
    s->setNotes(notes);
    s->setActive(true);
    appendItem(Shared::Source{ s }, true);
    return true;
}
bool SourceList::importWav(const QUrl &fileName)
{
    WavFile wav;
    if (!wav.load(fileName.toLocalFile())) {
        qWarning("Couldn't open file");
        return false;
    }

    QString notes = "Imported from " + fileName.toDisplayString(QUrl::PreferLocalFile);
    float time = 0, value = 0, dt = 1000.f / wav.sampleRate(), maxValue = 0, offset = 0;
    bool finished = false;

    std::vector<Abstract::Source::TimeData> d;
    d.reserve(6720); //140ms @ 48kHz
    auto s = std::make_shared<Stored>();

    value = wav.nextSample(false, &finished);
    while (!finished) {
        d.push_back({
            time,
            value
        });

        if (maxValue < std::abs(value)) {
            maxValue = std::abs(value);
            offset = time;
        }
        value = wav.nextSample(false, &finished);
        time += dt;
    }

    for (auto &row : d) {
        row.time = row.time - offset;
    }

    s->setSampleRate(wav.sampleRate());
    s->setTimeDomainData(std::move(d));
    //s->restoreFromImpulse();
    s->setName(fileName.fileName());
    s->setNotes(notes);
    s->setActive(true);
    Shared::Source shared{ s };
    appendItem(shared, true);
    return true;
}
int SourceList::selectedIndex() const
{
    return m_selected;
}

Shared::Source SourceList::selected() const noexcept
{
    return m_items.value(m_selected);
}

QUuid SourceList::selectedUuid() const noexcept
{
    if (m_selected >= 0 && m_selected < m_items.size()) {
        return m_items.at(m_selected)->uuid();
    }
    return {};
}

void SourceList::setSelected(int selected)
{
    if (m_selected != selected) {
        m_selected = selected;
        emit selectedChanged();
    }
}

QColor SourceList::highlightColor() const
{
    if (m_selected >= 0 && m_selected < m_items.size()) {
        auto item = m_items.at(m_selected);
        if (item) {
            return item->color();
        }
    }
    return QColor{ "black" };
}

void SourceList::check(const QUuid item)
{
    if (!isChecked(item)) {
        m_checked.push_back(item);
    }
}

void SourceList::uncheck(const QUuid item)
{
    m_checked.removeAll(item);
}

void SourceList::checkAll()
{
    for (auto &item : m_items) {
        if (item) {
            check(item->uuid());
        }
    }
}

void SourceList::uncheckAll()
{
    m_checked.clear();
}

bool SourceList::isChecked(const QUuid &item) const noexcept
{
    if (item.isNull()) {
        return false;
    }
    return m_checked.contains(item);
}

int SourceList::checkedCount() const
{
    return static_cast<int>(m_checked.count());
}

QUuid SourceList::firstChecked() const noexcept
{
    if (m_checked.length() == 0) {
        return {};
    }
    return m_checked.at(0);
}

bool SourceList::loadList(const QJsonDocument &document, const QUrl &fileName) noexcept
{
    fromJSON( document["list"].toArray(), this );
    setSelected(document["selected"].toInt(-1));

    emit loaded(fileName);
    return true;
}

template<typename T> bool SourceList::loadObject(const QJsonObject &data, const SourceList *topList)
{
    if (data.isEmpty())
        return false;

    auto s = std::make_shared<T>();
    s->fromJSON(data, topList);
    Shared::Source shared{ s };
    appendItem(shared, false);
    nextColor();
    return true;
}

template<typename T, typename... Ts> Shared::Source SourceList::add(Ts... args)
{
    Shared::Source t{ std::make_shared<T>(&args...) };
    appendItem(t, true);
    return t;
}
Shared::Source SourceList::addUnion()
{
    return add<Union>();
}
Shared::Source SourceList::addStandardLine()
{
    return add<StandardLine>();
}

Shared::Source SourceList::addFilter()
{
    return add<FilterSource>();
}

Shared::Source SourceList::addWindowing()
{
    return add<Windowing>();
}

Shared::Source SourceList::addEqualizer()
{
    return add<Source::Equalizer>();
}

Shared::Source SourceList::addGroup()
{
    auto shared_group =  add<Source::Group>();
    if (auto group = std::dynamic_pointer_cast<Source::Group>(shared_group)) {
        auto addInto = selected();
        if (addInto && !std::dynamic_pointer_cast<Source::Group>(addInto))
            moveItemTo(addInto.uuid(), group->sourceList());
    }
    return shared_group;
}

Shared::Source SourceList::addInput()
{
    return add<InputSource>();
}
int SourceList::appendNone()
{
    m_items.prepend(Shared::Source{nullptr});
    return 0;
}
int SourceList::appendAll()
{
    m_items.prepend(Shared::Source{nullptr});
    return 0;
}

void SourceList::appendItem(const Shared::Source &item, bool autocolor)
{
    if (!item || getByUUid(item->uuid())) {
        return;
    }
    auto guard = lock();
    emit preItemAppended();

    if (autocolor) {
        item->setColor(nextColor());
    }
    m_items.append(item);
    watchItem(item);
    emit postItemAppended(item);
    emit countChanged();
}

void SourceList::watchItem(const Shared::Source &item)
{
    if (!item)
        return;
    const QUuid id = item->uuid();
    m_itemConnections.insert(id, {
        connect(item.get(), &Abstract::Source::nameChanged, this, [this, id]() {
            emit itemNameChanged(id);
        }),
        connect(item.get(), &Abstract::Source::colorChanged, this, [this, id]() {
            emit itemColorChanged(id);
        })
    });
}

void SourceList::unwatchItem(const Shared::Source &item)
{
    if (!item)
        return;
    const auto connections = m_itemConnections.take(item->uuid());
    for (const auto &connection : connections)
        disconnect(connection);
}

void SourceList::takeItem(Shared::Source item)
{
    appendItem(item, false);
}

void SourceList::removeItem(const Shared::Source &item, bool deleteItem)
{
    if (!item) {
        return;
    }
    bool removed = false;
    bool selectionChanged = false;
    {
        auto guard = lock();
        m_checked.removeAll(item.uuid());
        for (int i = 0; i < m_items.size(); ++i) {
            if (m_items.at(i) == item) {
                auto removedItem = get_ref(i);
                const int oldSelected = m_selected;
                emit preItemRemoved(removedItem.uuid());
                m_items.removeAt(i);
                unwatchItem(removedItem);
                setTraceFlags(removedItem.uuid(), 0);
                if (deleteItem)
                    removedItem->destroy();
                emit postItemRemoved();
                const int nextSelected = oldSelected == i ? -1 : oldSelected > i ? oldSelected - 1 : oldSelected;
                selectionChanged = m_selected != nextSelected || oldSelected != nextSelected;
                m_selected = nextSelected;
                removed = true;
                break;
            }
        }
    }
    if (selectionChanged)
        emit selectedChanged();
    if (removed)
        emit countChanged();
}

void SourceList::removeItem(const QUuid &uuid, bool deleteItem)
{
    if (auto s = getByUUid(uuid)) {
        removeItem(s, deleteItem);
    }
}
void SourceList::cloneItem(const Shared::Source &item)
{
    if (item) {
        auto newItem = item->clone();
        if (newItem) {
            appendItem(newItem, true);
        }
    }
}

void SourceList::storeItem(const Shared::Source &item)
{
    if (!item) {
        return;
    }
    Shared::Source newItem;
    QMetaObject::invokeMethod(
        item.get(),
        "store",
        Qt::DirectConnection,
        Q_RETURN_ARG(Shared::Source, newItem));

    if (newItem) {
        newItem->setActive(true);
        appendItem(newItem, true);
    }
}
QColor SourceList::nextColor()
{
    m_colorIndex += 3;
    if (m_colorIndex >= m_colors.length()) {
        m_colorIndex -= m_colors.length();
    }

    return m_colors.at(m_colorIndex);
}
