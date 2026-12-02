#ifndef TESTS_EXPORTEDREPORT_H
#define TESTS_EXPORTEDREPORT_H

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include "report/reportlayout.h"

#ifndef Q_OS_WIN
#include <sys/stat.h>
#endif

// Locates the readable files of an exported report folder: <job>_<measurement>_<yyyyMMdd-HHmm>Z[-n].
namespace exportedreport
{

inline QString fileWithSuffix(const QString& directory, const QString& suffix)
{
    const auto names = QDir(directory).entryList({"*" + suffix}, QDir::Files, QDir::Name);
    for (const auto& name : names) {
        if (name != "manifest.json")
            return QDir(directory).filePath(name);
    }
    return {};
}

// The built-in report layout, as the export uses it by default.
inline report::ReportLayout defaultLayout()
{
    report::ReportLayout layout;
    QString error;
    if (!report::ReportLayout::builtIn(layout, error))
        qFatal("%s", qPrintable(error));
    return layout;
}

inline QByteArray readAll(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

inline QString snapshotPath(const QString& directory)
{
    return fileWithSuffix(directory, ".json");
}
inline QString pdfPath(const QString& directory)
{
    return fileWithSuffix(directory, ".pdf");
}

// Published report folders below `parent`; hidden staging folders are not listed.
inline QStringList folders(const QString& parent)
{
    static const QRegularExpression pattern("_\\d{8}-\\d{4}Z(-\\d+)?$");
    return QDir(parent).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name).filter(pattern);
}

#ifndef Q_OS_WIN
inline int posixMode(const QString& path)
{
    struct stat status;
    return ::stat(QFile::encodeName(path).constData(), &status) == 0 ? int(status.st_mode & 0777) : -1;
}

// First entry of the published tree that is not 0755 (directories) or 0644 (files); empty when all match.
inline QString firstUnexpectedMode(const QString& root)
{
    if (posixMode(root) != 0755)
        return root;
    QDirIterator it(root, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        if (posixMode(it.filePath()) != (it.fileInfo().isDir() ? 0755 : 0644))
            return it.filePath();
    }
    return {};
}
#endif

} // namespace exportedreport

#endif
