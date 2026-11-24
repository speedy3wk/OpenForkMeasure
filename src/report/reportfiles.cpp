#include "reportfiles.h"

#include <QChar>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>

namespace report {

namespace {

// Windows reserves these names with or without an extension.
bool isReservedDeviceName(const QString &name)
{
    const auto stem = name.section(QLatin1Char('.'), 0, 0).toUpper();
    static const QSet<QString> devices{"CON", "PRN", "AUX", "NUL"};
    if (devices.contains(stem))
        return true;
    return stem.size() == 4 && (stem.startsWith(QLatin1String("COM")) || stem.startsWith(QLatin1String("LPT"))) &&
           stem.at(3) >= QLatin1Char('1') && stem.at(3) <= QLatin1Char('9');
}

bool keepsCharacter(char32_t c)
{
    return QChar::isLetterOrNumber(c) || QChar::isMark(c) || c == '-' || c == '_' || c == '.';
}

QString trimmedEnds(const QString &text)
{
    qsizetype begin = 0, end = text.size();
    const auto trimmed = [](QChar c) { return c == QLatin1Char('.') || c == QLatin1Char('-'); };
    while (begin < end && trimmed(text.at(begin)))
        ++begin;
    while (end > begin && trimmed(text.at(end - 1)))
        --end;
    return text.mid(begin, end - begin);
}

QString limitedToBytes(const QString &text, int maxBytes)
{
    QString out;
    int bytes = 0;
    for (const char32_t c : text.toUcs4()) {
        const auto piece = QString::fromUcs4(&c, 1);
        const auto size = piece.toUtf8().size();
        if (bytes + size > maxBytes)
            break;
        out += piece;
        bytes += size;
    }
    return out;
}

} // namespace

QString sanitizeFileName(const QString &name, const QString &fallback, int maxBytes)
{
    QString out;
    for (const char32_t c : name.normalized(QString::NormalizationForm_C).toUcs4()) {
        if (keepsCharacter(c))
            out += QString::fromUcs4(&c, 1);
        else if (!out.endsWith(QLatin1Char('-')))
            out += QLatin1Char('-');
    }
    out = trimmedEnds(limitedToBytes(trimmedEnds(out), maxBytes));
    if (out.isEmpty())
        return fallback;
    if (!isReservedDeviceName(out))
        return out;
    const auto stemLength = out.indexOf(QLatin1Char('.')) < 0 ? out.size() : out.indexOf(QLatin1Char('.'));
    return out.left(stemLength) + QLatin1Char('_') + out.mid(stemLength);
}

bool isSafeFileName(const QString &name)
{
    return !name.isEmpty() && name.toUtf8().size() <= 255 && sanitizeFileName(name, QString(), 255) == name;
}

QString reportBaseName(const QString &jobName, const QString &measurementName, const QString &createdUtc,
                       const QString &suffix)
{
    const auto created = QDateTime::fromString(createdUtc, Qt::ISODateWithMs).toUTC();
    const auto stamp = created.isValid() ? created.toString(QStringLiteral("yyyyMMdd-HHmm")) + QLatin1Char('Z')
                                         : QStringLiteral("undated");
    return sanitizeFileName(jobName, QStringLiteral("report")) + QLatin1Char('_') +
           sanitizeFileName(measurementName, QStringLiteral("measurement")) + QLatin1Char('_') + stamp +
           (suffix.isEmpty() ? QString() : QLatin1Char('_') + sanitizeFileName(suffix, QString()));
}

QString claimUniqueDirectory(const QString &parent, const QString &base,
                             const std::function<bool(const QString &path)> &claim)
{
    const QDir directory(parent);
    for (int attempt = 1; attempt <= 1000; ++attempt) {
        const auto path = directory.filePath(attempt == 1 ? base : base + QLatin1Char('-') + QString::number(attempt));
        if (!QFileInfo::exists(path) && claim(path))
            return path;
    }
    return {};
}

bool applyPublishPermissions(const QString &root, QString &failedPath)
{
#ifdef Q_OS_WIN
    Q_UNUSED(root)
    Q_UNUSED(failedPath)
    return true;
#else
    constexpr auto directoryMode = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                                   QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther |
                                   QFileDevice::ExeOther;
    constexpr auto fileMode = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup |
                              QFileDevice::ReadOther;
    const auto apply = [&failedPath](const QString &path, QFileDevice::Permissions mode) {
        if (QFile::setPermissions(path, mode))
            return true;
        failedPath = path;
        return false;
    };
    if (!apply(root, directoryMode))
        return false;
    QDirIterator it(root, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        if (!apply(it.filePath(), it.fileInfo().isDir() ? directoryMode : fileMode))
            return false;
    }
    return true;
#endif
}

} // namespace report
