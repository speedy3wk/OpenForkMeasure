#pragma once

#include "assessment/assessment.h"
#include "math/rollingleq.h"
#include "storage/timeseriesarchive.h"

#include <QHash>
#include <QJsonObject>
#include <QStringList>
#include <memory>
#include <vector>

namespace audio {

class EventAudioBudget
{
public:
    static constexpr quint64 MaximumBufferBytes = 256ULL * 1024 * 1024;
    static constexpr quint64 MaximumMetadataBudgetBytes = 64ULL * 1024 * 1024;

    explicit EventAudioBudget(quint64 audioBytes);
    bool reserveAudio(quint64 bytes);
    void releaseAudio(quint64 bytes);
    bool reserveBuffer(quint64 bytes);
    void releaseBuffer(quint64 bytes);
    bool reserveMetadata(quint64 bytes);
    void releaseMetadata(quint64 bytes);
    quint64 availableAudio() const;
    quint64 audioLimit() const;
    quint64 audioUsed() const;
    quint64 metadataUsed() const;

private:
    quint64 m_audioLimit;
    quint64 m_audioUsed = 0;
    quint64 m_bufferUsed = 0;
    quint64 m_metadataUsed = 0;
};

struct EventAudioConfiguration
{
    QString directory;
    storage::TimeSeriesFormat format;
    QUuid sourceId;
    quint32 channel = 0;
    QJsonObject profile;
    QJsonObject location;
};

// Called only by the existing archive consumer, never from an audio callback.
class EventAudioRecorder
{
public:
    EventAudioRecorder(EventAudioConfiguration configuration, std::shared_ptr<EventAudioBudget> budget);
    ~EventAudioRecorder();
    EventAudioRecorder(const EventAudioRecorder &) = delete;
    EventAudioRecorder &operator=(const EventAudioRecorder &) = delete;

    bool prepare();
    bool consume(const math::EnergyInterval &interval, const float *samples);
    bool completedClockWindow(const storage::CompletedClockWindow &window);
    bool finish();
    bool interrupt(const QString &reason);
    QJsonObject status() const;
    QString lastError() const;

private:
    struct RuleState;
    struct Clip;
    struct Trigger;

    bool fail(const QString &message);
    bool stopWithError(const QString &state, const QString &message);
    bool writeMetadata(const Clip &clip, bool create, QString &error);
    bool readMetadata(const QString &id, QJsonObject &object, QString &error) const;
    bool commitMetadata(const QString &id, const QJsonObject &object, QString &error);
    bool linkPreviousClip(const QString &nextId, QString &error);
    bool addPreviousReferences(const QString &id, quint64 end, quint64 frame,
                               const QVector<Trigger> &triggers, QString &error);
    bool reserveClipBudget();
    void releaseClipBudget();
    bool startClip(quint64 firstFrame, quint64 triggerFrame, const QVector<Trigger> &triggers,
                   const QString &clipId = {}, const QString &previousId = {},
                   const QJsonArray &previousReferences = {}, bool budgetReserved = false);
    bool finishClip(const QString &state, const QString &reason, const QString &nextId = {});
    bool appendAudio(const float *samples, const quint8 *tags, quint64 count, quint32 quality);
    bool appendRing(quint64 firstFrame, quint64 endFrame);
    bool advanceAudio(const float *samples, quint64 count, quint32 quality);
    void rememberSamples(const float *samples, quint64 count, quint32 quality);
    bool trigger(const QVector<Trigger> &triggers, quint64 frame);
    void addReferences(QJsonArray &references, const QVector<Trigger> &triggers);
    bool anyActive() const;

    EventAudioConfiguration m_configuration;
    std::shared_ptr<EventAudioBudget> m_budget;
    std::vector<RuleState> m_rules;
    QStringList m_unavailableRules;
    std::vector<float> m_ring;
    std::vector<quint8> m_tags;
    std::unique_ptr<Clip> m_clip;
    std::optional<math::EnergyInterval> m_previousInterval;
    // Rolling levels of the sliding-window rules, advanced with every consumed interval.
    std::optional<math::RollingLeqSet> m_rolling;
    quint64 m_bufferBytes = 0;
    quint64 m_nextFrame = 0;
    quint64 m_ringCount = 0;
    quint64 m_ringWrite = 0;
    quint64 m_postUntil = 0;
    quint64 m_completedClips = 0;
    quint64 m_lastCompleteEnd = 0;
    QString m_lastCompleteId;
    QHash<QString, quint64> m_metadataReservations;
    QByteArray m_profileDigest;
    QString m_state = QStringLiteral("unprepared");
    QString m_error;
};

} // namespace audio
