#ifndef SOUNDLEVEL_WORKSPACE_H
#define SOUNDLEVEL_WORKSPACE_H

#include <QObject>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QVariantList>
#include <QUrl>
#include <QStringList>
#include <functional>

namespace soundlevel {

class Workspace : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QVariantList jobs READ jobs NOTIFY jobsChanged)
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY profilesChanged)
    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY sessionsChanged)

public:
    explicit Workspace(const QString &databasePath, QObject *parent = nullptr);
    ~Workspace() override;

    bool ready() const;
    QString lastError() const;
    QVariantList jobs() const;
    QVariantList profiles() const;
    QVariantList sessions() const;

    Q_INVOKABLE bool initialize();
    Q_INVOKABLE bool reload();
    Q_INVOKABLE bool createJob(const QString &name, const QString &profileId,
                               const QVariantList &assessmentRules = {}, const QString &rationale = {});
    Q_INVOKABLE bool updateJobProfile(const QString &jobId, const QString &profileId,
                                     const QVariantList &assessmentRules = {}, const QString &rationale = {});
    Q_INVOKABLE bool saveProfile(const QString &name, const QVariantList &assessmentRules,
                                const QString &rationale, const QString &profileId = {});
    Q_INVOKABLE bool deleteProfile(const QString &profileId);
    Q_INVOKABLE bool addPoint(const QString &jobId, const QString &name,
                              const QString &sourceId, const QVariantMap &chain);
    Q_INVOKABLE bool updateAudienceLocation(const QString &jobId, const QString &pointId,
                                            const QVariantMap &location);
    Q_INVOKABLE bool archiveDraft(const QString &jobId);
    Q_INVOKABLE bool prepareSession(const QString &jobId, const QString &name,
                                    const QString &operatorName);
    Q_INVOKABLE bool renameSession(const QString &sessionId, const QString &displayName);
    using SessionDeletionGuard = std::function<bool(const QStringList &, QString &)>;
    void setSessionDeletionGuard(const SessionDeletionGuard &guard);
    Q_INVOKABLE bool deleteSession(const QString &sessionId);
    Q_INVOKABLE bool deleteJob(const QString &jobId);
    Q_INVOKABLE QVariantMap recordingScaleSuggestion(const QString &sessionPointId);
    Q_INVOKABLE bool cancelPreparation(const QString &sessionId, const QString &reason);
    Q_INVOKABLE bool recordExternalPreCheck(const QString &sessionPointId,
                                           const QVariantMap &observation);
    Q_INVOKABLE bool recordExternalPostCheck(const QString &sessionPointId,
                                            const QVariantMap &observation);
    Q_INVOKABLE QVariantMap inspectCapturedPreCheck(const QString &sessionPointId, const QString &directory);
    Q_INVOKABLE QVariantMap inspectCapturedPostCheck(const QString &sessionPointId, const QString &directory);
    Q_INVOKABLE bool recordCapturedPreCheck(const QString &sessionPointId, const QString &directory,
                                           const QString &expectedDigest, const QVariantMap &documentation);
    Q_INVOKABLE bool recordCapturedPostCheck(const QString &sessionPointId, const QString &directory,
                                            const QString &expectedDigest, const QVariantMap &documentation);
    Q_INVOKABLE QVariantMap prepareAcousticCheck(const QString &sessionPointId, const QString &phase,
                                                double referenceDb, double frequencyHz, int durationSeconds);
    using AcousticGainAdjuster = std::function<bool(const QString &, const QJsonObject &, double,
                                                    QJsonObject &, QString &)>;
    void setAcousticGainAdjuster(const AcousticGainAdjuster &adjuster);
    Q_INVOKABLE QVariantMap applyCapturedGain(const QString &sessionPointId, const QString &checkId,
                                             bool confirmed);
    Q_INVOKABLE QVariantMap exportPreparationReport(const QString &sessionId, const QUrl &directory,
                                                    const QString &language);
    Q_INVOKABLE QVariantMap exportRecordedReport(const QString &sessionId, const QUrl &directory,
                                                 const QString &language);
    using RecordingSourceResolver = std::function<bool(const QString &, const QJsonObject &,
                                                        QJsonObject &, QString &)>;
    void setRecordingSourceResolver(const RecordingSourceResolver &resolver);
    Q_INVOKABLE QVariantMap prepareRecording(const QString &sessionId, const QVariantMap &pressureScales,
                                             bool confirmedUnvalidated, int shortLeqWindowMinutes = 1);
    Q_INVOKABLE QVariantMap recordingRequest(const QString &sessionId);
    bool validateRecordingRequest(const QString &sessionId, QVariantMap &request);
    Q_INVOKABLE bool importRecordedSession(const QString &sessionId, const QString &directory);
    Q_INVOKABLE QVariantMap recordingTimeline(const QString &sessionId, const QString &pointId,
                                               double fromSeconds, double toSeconds, int maxBuckets);
    Q_INVOKABLE QVariantMap assessRecording(const QString &sessionId, const QVariantList &points, bool live);
    Q_INVOKABLE QVariantMap previewProfile(const QVariantMap &profile, const QVariantMap &point, bool current);

signals:
    void readyChanged();
    void lastErrorChanged();
    void jobsChanged();
    void sessionsChanged();
    void profilesChanged();

private:
    bool selectProfile(const QString &profileId, const QVariantList &rules,
                       const QString &rationale, QVariantMap &profile);
    bool fail(const QString &message);
    void clearError();
    bool transact(const std::function<bool()> &write);
    bool appendEvent(const QString &jobId, const QString &kind, const QJsonObject &payload);
    bool requireDraft(const QString &jobId);
    bool migrateSessions();
    bool insertPreparation(const QString &jobId, const QString &name, const QString &operatorName,
                           const QString &id);
    bool loadSessions(QVariantList &sessions, const QString &sessionId = {});
    bool preparationReportSnapshot(const QString &sessionId, const QString &language, QJsonObject &snapshot,
                                   bool recorded = false);
    QVariantMap exportEvidenceReport(const QString &sessionId, const QUrl &directory,
                                     const QString &language, bool recorded);
    bool recordExternalCheck(const QString &sessionPointId, const QVariantMap &observation, bool post);
    QVariantMap inspectCapturedCheck(const QString &sessionPointId, const QString &directory, bool post);
    bool recordCapturedCheck(const QString &sessionPointId, const QString &directory,
                             const QString &expectedDigest, const QVariantMap &documentation, bool post);
    bool readRecordingRequest(const QString &sessionId, QJsonObject &request);
    bool readSessionEvent(const QString &sessionId, const QString &kind, QJsonObject &payload);
    bool requireUnrecordedPreparation(const QString &sessionId);
    bool deleteSessions(const QVariantList &sessions, const QString &deletedJobId = {});

    QString m_databasePath;
    QSqlDatabase m_database;
    bool m_schemaAccepted = false;
    bool m_ready = false;
    QString m_lastError;
    QVariantList m_jobs;
    QVariantList m_sessions;
    QVariantList m_savedProfiles;
    RecordingSourceResolver m_recordingSourceResolver;
    AcousticGainAdjuster m_acousticGainAdjuster;
    SessionDeletionGuard m_sessionDeletionGuard;
};

} // namespace soundlevel

#endif
