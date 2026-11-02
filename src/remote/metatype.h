#ifndef REMOTE_METATYPE_H
#define REMOTE_METATYPE_H

#include <QMetaProperty>
#include <QVariant>

namespace remote {

inline int normalizeMetaTypeId(int typeId) noexcept
{
    return typeId >= QMetaType::User ? QMetaType::User : typeId;
}

inline int metaTypeId(const QMetaProperty &property) noexcept
{
    return normalizeMetaTypeId(property.metaType().id());
}

inline int metaTypeId(const QVariant &value) noexcept
{
    return normalizeMetaTypeId(value.metaType().id());
}

} // namespace remote

#endif // REMOTE_METATYPE_H