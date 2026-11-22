#ifndef SOUNDLEVEL_RECORDING_H
#define SOUNDLEVEL_RECORDING_H

#include "workerinput.h"
#include <QJsonObject>
#include <QSet>
#include <QElapsedTimer>
#include <vector>

namespace soundlevel {

class Recording : public QObject
{
public:
    explicit Recording(const QString &root, QObject *parent = nullptr);
    ~Recording() override;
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
    static bool recover(const QString &root, QJsonArray &measurements, QString &error);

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
