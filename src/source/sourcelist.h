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
#ifndef SOURCELIST_H
#define SOURCELIST_H

#include <QtQml/qqmlregistration.h>
#include <QObject>
#include <QHash>
#include <QVector>
#include <QString>
#include <QStringList>
#include <QUrl>
#include "abstract/source.h"
#include "shared/source_shared.h"


class InputSource;
class Union;
class Stored;
class StandardLine;
class FilterSource;
class Windowing;

class SourceList : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool appendInput READ appendInput WRITE setAppendInput NOTIFY appendInputChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QUuid first READ firstSource)
    Q_PROPERTY(int selectedIndex READ selectedIndex WRITE setSelected NOTIFY selectedChanged)
    Q_PROPERTY(Shared::Source selected READ selected NOTIFY selectedChanged FINAL)
    Q_PROPERTY(QColor highlightColor READ highlightColor NOTIFY selectedChanged)
    Q_PROPERTY(bool isRoot READ isRoot CONSTANT)
    Q_PROPERTY(QString traceError READ traceError NOTIFY traceErrorChanged FINAL)
    Q_PROPERTY(bool acceptsTraces READ acceptsTraces CONSTANT FINAL)
    Q_PROPERTY(bool remote READ isRemote CONSTANT FINAL)
    using iterator = QVector<Shared::Source>::iterator;
    using const_iterator = QVector<Shared::Source>::const_iterator;

public:
    explicit SourceList(QObject *parent = nullptr, bool appendInput = true);
    bool appendInput() const noexcept;
    void setAppendInput(bool append);
    SourceList *clone(QObject *parent, QUuid filter = {}, bool unrollGroups = false) const;

    int count() const noexcept;
    const QVector<Shared::Source> &items() const;
    SourceList::iterator begin() noexcept;
    SourceList::iterator end() noexcept;
    SourceList::const_iterator cbegin() const noexcept;
    SourceList::const_iterator cend() const noexcept;

    const Shared::Source &get_ref(int i) const noexcept;
    unsigned size() const;

    Q_INVOKABLE Shared::Source get(int i) const noexcept;
    Q_INVOKABLE Shared::Source getByUUid(QUuid id) const noexcept;
    Q_INVOKABLE Shared::Source getById(const QString &id) const noexcept { return getByUUid(QUuid(id)); }
    int getIndexByUUid(QUuid id) const noexcept;
    //Q_INVOKABLE Shared::Source getGroupByUUid(QUuid id) const noexcept;
    Q_INVOKABLE QUuid getUUid(int id) const noexcept;
    Q_INVOKABLE QUuid firstSource() const noexcept;
    Q_INVOKABLE void clean() noexcept;
    Q_INVOKABLE void reset() noexcept;
    Q_INVOKABLE bool save(const QUrl &fileName) const noexcept;
    Q_INVOKABLE bool load(const QUrl &fileName) noexcept;
    Q_INVOKABLE bool import(const QUrl &fileName, int type);
    Q_INVOKABLE bool importImpulse(const QUrl &fileName, QString separator);
    Q_INVOKABLE bool importWav(const QUrl &fileName) ;
    Q_INVOKABLE bool move(int from, int to) noexcept;
    Q_INVOKABLE bool moveToGroup(QUuid targetId, QUuid groupId);
    Q_INVOKABLE bool moveItemTo(QUuid id, SourceList *destination);
    Q_INVOKABLE SourceList *groupList(int index) const;
    Q_INVOKABLE int indexOf(const Shared::Source &item) const noexcept;
    Q_INVOKABLE int indexOf(const QUuid &id) const noexcept;

    QString traceError() const;
    Q_INVOKABLE bool traceProtected(QUuid id) const;
    Q_INVOKABLE bool traceFavorite(QUuid id) const;
    Q_INVOKABLE bool canRemoveTrace(QUuid id) const;
    Q_INVOKABLE bool setTraceProtected(const QStringList &ids, bool enabled);
    Q_INVOKABLE bool setTraceFavorite(const QStringList &ids, bool enabled);
    Q_INVOKABLE bool removeAnalysisTraces(const QStringList &ids);
    Q_INVOKABLE bool storeAnalysisTraces(const QStringList &ids);
    Q_INVOKABLE bool storeInOrigin(const Shared::Source &item);
    Q_INVOKABLE bool averageAnalysisTraces(const QStringList &ids, int type);
    Q_INVOKABLE bool groupAnalysisTraces(const QStringList &ids);

    int selectedIndex() const;
    Shared::Source selected() const noexcept;
    QUuid selectedUuid() const noexcept;
    void setSelected(int selected);

    QColor highlightColor() const;

    void check(const QUuid item);
    void uncheck(const QUuid item);
    void checkAll();
    void uncheckAll();
    bool isChecked(const QUuid &item) const noexcept;
    int checkedCount() const;
    QUuid firstChecked() const noexcept;

    bool acceptsTraces() const;
    bool isRemote() const;

    bool isRoot() const
    {
        return !!parent();
    }

    enum {
        TRANSFER_TXT    = 0,
        TRANSFER_CSV    = 1,
        IMPULSE_TXT     = 2,
        IMPULSE_CSV     = 3,
        IMPULSE_WAV     = 4,
        TRANSFER_FRD    = 5,
        SOURCE_FILE     = 6
    };

    QList<QUuid> checked() const;
    void setChecked(const QList<QUuid> &checked);

    std::lock_guard<std::mutex> lock() const;

    QJsonArray  toJSON() const noexcept;
    void        fromJSON(const QJsonArray &list, const SourceList *topList) noexcept;

public slots:
    Q_INVOKABLE QColor nextColor();

    Q_INVOKABLE Shared::Source  addInput();
    Q_INVOKABLE Shared::Source  addUnion();
    Q_INVOKABLE Shared::Source  addStandardLine();
    Q_INVOKABLE Shared::Source  addFilter();
    Q_INVOKABLE Shared::Source  addWindowing();
    Q_INVOKABLE Shared::Source  addGroup();
    Q_INVOKABLE Shared::Source  addEqualizer();

    Q_INVOKABLE void appendItem(const Shared::Source &item, bool autocolor = false);
    Q_INVOKABLE void takeItem(Shared::Source item);
    void removeItem(const Shared::Source &item, bool deleteItem = true);
    Q_INVOKABLE void removeItem(const QUuid &uuid, bool deleteItem = true);
    Q_INVOKABLE void cloneItem(const Shared::Source &item);
    Q_INVOKABLE void storeItem(const Shared::Source &item);

    int appendNone();
    int appendAll();

signals:
    void preItemAppended();
    void postItemAppended(const Shared::Source &);

    void preItemRemoved(QUuid index);
    void postItemRemoved();

    void preItemMoved(int from, int to);
    void postItemMoved();

    void postItemChanged(const Shared::Source &, const QVector<int> &roles);
    //! Emitted when an item's own name or color changes, so views can refresh that row.
    void itemNameChanged(QUuid id);
    void itemColorChanged(QUuid id);

    void selectedChanged();
    void loaded(QUrl fileName);

    void countChanged();
    void appendInputChanged();
    void traceMetadataChanged(QUuid id);
    void traceErrorChanged();

private:
    enum TraceFlag : unsigned { ProtectedTrace = 1, FavoriteTrace = 2 };
    unsigned traceFlags(QUuid id) const;
    void setTraceFlags(QUuid id, unsigned flags);
    bool containsProtectedTrace() const;
    bool containsList(const SourceList *list) const;
    SourceList *originFor(QUuid id);
    bool selectedAnalysisTraces(const QStringList &ids, QVector<Shared::Source> &selected);
    bool setAnalysisTraceFlag(const QStringList &ids, unsigned flag, bool enabled);
    bool failTrace(const QString &message);
    void clearTraceError();
    bool loadList(const QJsonDocument &document, const QUrl &fileName) noexcept;
    bool importSourceFile(const QUrl &fileName) noexcept;
    template<typename T> bool loadObject(const QJsonObject &data, const SourceList *topList);
    template<typename T, typename... Ts> Shared::Source add(Ts...);
    bool importFile(const QUrl &fileName, const QString &separator, bool splitWhitespace = false);
    void appendItemsFrom(const SourceList *list, QUuid filter, bool unrollGroups);
    void appendClonedItem(const SourceList *list, const Shared::Source &item, QUuid filter, bool unrollGroups);
    void removeClonedItem(const Shared::Source &item, QUuid filter, bool unrollGroups);
    void watchItem(const Shared::Source &item);
    void unwatchItem(const Shared::Source &item);

    QVector<Shared::Source> m_items;
    QList<QUuid> m_checked{};
    const QList<QColor> m_colors {
        "#F44336", "#FFEB3B", "#9C27B0", "#673AB7",
        "#3F51B5", "#2196F3", "#03A9F4", "#00BCD4",
        "#009688", "#4CAF50", "#8BC34A", "#CDDC39",
        "#E91E63", "#FFC107", "#FF9800", "#FF5722",
        "#795548", "#9E9E9E", "#607D8B"
    };
    int m_colorIndex;
    int m_selected;
    bool m_appendInput = true;
    mutable std::mutex m_mutex;
    mutable std::mutex m_traceMutex;
    QHash<QUuid, unsigned> m_traceFlags;
    QHash<QUuid, QVector<QMetaObject::Connection>> m_itemConnections;
    QString m_traceError;
};

#endif // SOURCELIST_H
