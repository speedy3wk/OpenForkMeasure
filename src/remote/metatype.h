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
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return normalizeMetaTypeId(property.metaType().id());
#else
    return static_cast<int>(property.type());
#endif
}

inline int metaTypeId(const QVariant &value) noexcept
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return normalizeMetaTypeId(value.metaType().id());
#else
    return static_cast<int>(value.type());
#endif
}

} // namespace remote

#endif // REMOTE_METATYPE_H