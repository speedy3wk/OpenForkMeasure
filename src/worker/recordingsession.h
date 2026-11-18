#ifndef SOUNDLEVEL_RECORDINGSESSION_H
#define SOUNDLEVEL_RECORDINGSESSION_H

#include "workerinput.h"
#include <QJsonObject>
#include <QSet>
#include <QElapsedTimer>
#include <vector>

namespace soundlevel {

class RecordingSession : public QObject
{
public:
    explicit RecordingSession(const QString &root, QObject *parent = nullptr);
    ~RecordingSession() override;
    bool start(const QJsonObject &request, const WorkerInputOpener &opener,
               const WorkerInputGainReader &inputGainReader = {});
    // Input volume changes kept per point; later changes are only counted.
    static constexpr int MaximumInputGainChanges = 100;
    bool stop();
    bool active() const;
    bool hasUncommittedState() const;
    bool guidedCheck() const;
    QJsonObject status() const;
    QString lastError() const;
    QSet<QString> devices() const;
    static bool recover(const QString &root, QJsonArray &sessions, QString &error);

private:
    struct Point;
    bool persist(const QString &state, const QString &error = {});
    bool fail(const QString &error);
    void drain();
    void sampleInputGain();
    void detach();
    void releaseArchives();
    QJsonObject pointStatus() const;

    QString m_root;
    QString m_directory;
    QString m_error;
    QString m_pendingState;
    QString m_pendingError;
    QJsonObject m_manifest;
    std::vector<std::unique_ptr<Point>> m_points;
    QTimer m_timer;
    bool m_active = false;
    int m_flushTicks = 0;
    QElapsedTimer m_healthCheck;
    QElapsedTimer m_inputGainCheck;
    WorkerInputGainReader m_inputGainReader;
};

} // namespace soundlevel

#endif
