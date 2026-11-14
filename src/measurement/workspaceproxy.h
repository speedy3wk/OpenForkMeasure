#ifndef SOUNDLEVEL_WORKSPACEPROXY_H
#define SOUNDLEVEL_WORKSPACEPROXY_H

#include <QObject>
#include <QtQml/qqmlregistration.h>
#include <QHash>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QUrl>
#include <functional>

namespace remote {
class Client;
}

namespace soundlevel {

class Workspace;

// Single entry point for the measurement workspace in QML.
//
// The workspace exists twice: a local Workspace backed by SQLite, and a remote
// one reached through remote::Client. QML used to choose between them at every
// call site, which duplicated the same decision across the UI. This proxy makes
// that decision once.
//
// Every command is asynchronous. A local command completes before the call
// returns and emits commandFinished immediately; a remote command emits it when
// the reply arrives. Callers handle one contract either way.
class WorkspaceProxy : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("WorkspaceProxy is provided by qmlservices")

    // Null selects the local workspace; a host selects the remote one.
    Q_PROPERTY(remote::Client *remoteHost READ remoteHost WRITE setRemoteHost NOTIFY remoteHostChanged)
    Q_PROPERTY(bool remote READ isRemote NOTIFY remoteHostChanged)

    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QVariantList jobs READ jobs NOTIFY jobsChanged)
    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY sessionsChanged)
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY profilesChanged)
    Q_PROPERTY(QVariantList metricCatalog READ metricCatalog NOTIFY metricCatalogChanged)

public:
    explicit WorkspaceProxy(Workspace *workspace, QObject *parent = nullptr);
    ~WorkspaceProxy() override;

    remote::Client *remoteHost() const;
    void setRemoteHost(remote::Client *host);
    bool isRemote() const;

    bool ready() const;
    QString lastError() const;
    QVariantList jobs() const;
    QVariantList sessions() const;
    QVariantList profiles() const;
    QVariantList metricCatalog() const;

    // Lifecycle and error state.
    Q_INVOKABLE void initialize();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void clearError();

    // Jobs and profiles.
    Q_INVOKABLE void ensureDefaultJob();
    Q_INVOKABLE void createJob(const QString &name, const QString &profileId,
                               const QVariantList &assessmentRules = {}, const QString &rationale = {});
    Q_INVOKABLE void renameJob(const QString &jobId, const QString &name);
    Q_INVOKABLE void updateJobProfile(const QString &jobId, const QString &profileId,
                                      const QVariantList &assessmentRules = {}, const QString &rationale = {});
    Q_INVOKABLE void saveProfile(const QString &name, const QVariantList &assessmentRules,
                                 const QString &rationale, const QString &profileId = {});
    Q_INVOKABLE void deleteProfile(const QString &profileId);
    Q_INVOKABLE void addPoint(const QString &jobId, const QString &name,
                              const QString &sourceId, const QVariantMap &chain);
    Q_INVOKABLE void updateAudienceLocation(const QString &jobId, const QString &pointId,
                                            const QVariantMap &location);
    Q_INVOKABLE void archiveDraft(const QString &jobId);

    // Sessions and recording.
    Q_INVOKABLE void prepareSession(const QString &jobId, const QString &name, const QString &operatorName);
    Q_INVOKABLE void renameSession(const QString &sessionId, const QString &displayName);
    Q_INVOKABLE void cancelPreparation(const QString &sessionId, const QString &reason);
    Q_INVOKABLE void prepareRecording(const QString &sessionId, const QVariantMap &pressureScales,
                                      bool confirmedUnvalidated, int shortLeqWindowMinutes = 1,
                                      bool eventAudioEnabled = false,
                                      qint64 eventAudioBudgetBytes = 1073741824LL);
    Q_INVOKABLE void importRecordedSession(const QString &sessionId, const QString &directory);
    Q_INVOKABLE void recordingScaleSuggestion(const QString &sessionPointId);
    Q_INVOKABLE void recordingRequest(const QString &sessionId);
    Q_INVOKABLE void recordingTimeline(const QString &sessionId, const QString &pointId,
                                       double fromSeconds, double toSeconds, int maxBuckets);

    // Captured checks.
    Q_INVOKABLE void recordExternalPreCheck(const QString &sessionPointId, const QVariantMap &observation);
    Q_INVOKABLE void recordExternalPostCheck(const QString &sessionPointId, const QVariantMap &observation);
    Q_INVOKABLE void inspectCapturedPreCheck(const QString &sessionPointId, const QString &directory);
    Q_INVOKABLE void inspectCapturedPostCheck(const QString &sessionPointId, const QString &directory);
    Q_INVOKABLE void recordCapturedPreCheck(const QString &sessionPointId, const QString &directory,
                                            const QString &expectedDigest, const QVariantMap &documentation);
    Q_INVOKABLE void recordCapturedPostCheck(const QString &sessionPointId, const QString &directory,
                                             const QString &expectedDigest, const QVariantMap &documentation);
    Q_INVOKABLE void inspectGuidedCheck(const QString &sessionPointId, const QString &directory, bool post);
    Q_INVOKABLE void recordGuidedCheck(const QString &sessionPointId, const QString &directory,
                                       const QString &expectedDigest, bool post);

    // Acoustic and location checks.
    Q_INVOKABLE void prepareAcousticCheck(const QString &sessionPointId, const QString &phase,
                                          double referenceDb, double frequencyHz, int durationSeconds);
    Q_INVOKABLE void prepareSourceAcousticCheck(const QString &sourceId, double referenceDb,
                                                double frequencyHz, int durationSeconds);
    Q_INVOKABLE void inspectSourceAcousticCheck(const QString &sourceId, const QString &captureId);
    Q_INVOKABLE void applySourceAcousticGain(const QString &sourceId, const QString &captureId,
                                             const QString &expectedDigest, bool confirmed);
    Q_INVOKABLE void applyCapturedGain(const QString &sessionPointId, const QString &checkId, bool confirmed);
    Q_INVOKABLE void prepareLocationCheck(const QString &sessionPointId, const QString &position,
                                          const QString &locationName, int durationSeconds,
                                          const QVariantMap &signalSettings, const QString &baselineId = {});
    Q_INVOKABLE void inspectLocationCheck(const QString &sessionPointId, const QString &captureId);
    Q_INVOKABLE void applyCapturedLocation(const QString &sessionPointId, const QString &baselineId,
                                           const QString &targetId, bool confirmed);
    Q_INVOKABLE void setLocationEnabled(const QString &sessionPointId, bool enabled);

    // Events and reports.
    Q_INVOKABLE void clippingEvents(const QString &sessionId, const QString &pointId);
    Q_INVOKABLE void inspectEventAudioAsync(const QString &sessionId, const QString &pointId,
                                            const QString &clipId = {}, int offset = 0, int limit = 50);
    Q_INVOKABLE void recordOperatorAnnotation(const QString &sessionId, const QString &pointId,
                                              const QString &sampleFrame, const QString &author,
                                              const QString &category, const QString &text);
    Q_INVOKABLE void operatorAnnotations(const QString &sessionId, int offset = 0, int limit = 50);
    Q_INVOKABLE void assessRecording(const QString &sessionId, const QVariantList &points, bool live);
    Q_INVOKABLE void previewProfile(const QVariantMap &profile, const QVariantMap &point, bool current);
    Q_INVOKABLE void exportPreparationReport(const QString &sessionId, const QUrl &directory,
                                             const QString &language);
    Q_INVOKABLE void exportRecordedReport(const QString &sessionId, const QUrl &directory,
                                          const QString &language);
    Q_INVOKABLE void exportRecordedReportWithEventAudioAsync(const QString &sessionId, const QUrl &directory,
                                                             const QString &language,
                                                             const QVariantList &clips);
    Q_INVOKABLE void inputChannelName(const QVariantMap &sourceSnapshot);

    // Deletion stays local: the server refuses it, and so does this proxy.
    Q_INVOKABLE void deleteJob(const QString &jobId);
    Q_INVOKABLE void deleteSession(const QString &sessionId);

signals:
    void remoteHostChanged();
    void readyChanged();
    void lastErrorChanged();
    void jobsChanged();
    void sessionsChanged();
    void profilesChanged();
    void metricCatalogChanged();

    // Emitted once per command. `state` is "completed", "rejected", "denied" or
    // "unavailable"; `result` carries the payload for commands that return one.
    void commandFinished(const QString &operation, const QString &state,
                         const QString &error, const QVariantMap &result);

private:
    void connectWorkspace();
    void connectRemoteHost();
    void refreshFromRemote();

    // Runs a command against the active backend. `local` performs the local call
    // and returns its payload; `remoteOperation` names the server operation.
    // `localOnly` commands are refused when a remote host is selected.
    void runCommand(const QString &operation, const QVariantMap &arguments,
                    const std::function<QVariantMap()> &local, bool localOnly = false);

    void setError(const QString &message);
    void emitFinished(const QString &operation, const QString &state,
                      const QString &error, const QVariantMap &result);

    Workspace *m_workspace = nullptr;
    remote::Client *m_remoteHost = nullptr;
    QString m_remoteError;
    QHash<QString, QString> m_pendingOperations;
};

} // namespace soundlevel

#endif // SOUNDLEVEL_WORKSPACEPROXY_H
