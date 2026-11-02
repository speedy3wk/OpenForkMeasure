#ifndef SOUNDLEVEL_WORKSPACE_H
#define SOUNDLEVEL_WORKSPACE_H

#include <QObject>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QVariantList>
#include <functional>

namespace soundlevel {

class Workspace : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QVariantList jobs READ jobs NOTIFY jobsChanged)
    Q_PROPERTY(QVariantList profiles READ profiles CONSTANT)

public:
    explicit Workspace(const QString &databasePath, QObject *parent = nullptr);
    ~Workspace() override;

    bool ready() const;
    QString lastError() const;
    QVariantList jobs() const;
    QVariantList profiles() const;

    Q_INVOKABLE bool initialize();
    Q_INVOKABLE bool reload();
    Q_INVOKABLE bool createJob(const QString &name, const QString &profileId);
    Q_INVOKABLE bool addPoint(const QString &jobId, const QString &name,
                              const QString &sourceId, const QVariantMap &chain);
    Q_INVOKABLE bool archiveDraft(const QString &jobId);

signals:
    void readyChanged();
    void lastErrorChanged();
    void jobsChanged();

private:
    bool fail(const QString &message);
    void clearError();
    bool transact(const std::function<bool()> &write);
    bool appendEvent(const QString &jobId, const QString &kind, const QJsonObject &payload);
    bool requireDraft(const QString &jobId);

    QString m_databasePath;
    QSqlDatabase m_database;
    bool m_schemaAccepted = false;
    bool m_ready = false;
    QString m_lastError;
    QVariantList m_jobs;
};

} // namespace soundlevel

#endif
