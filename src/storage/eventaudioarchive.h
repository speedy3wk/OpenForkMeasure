#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QUuid>
#include <QVector>
#include <optional>

namespace soundlevel {

struct EventAudioIdentity
{
    QUuid measurementId;
    QUuid measurementPointId;
    std::optional<QUuid> sourceId;
    std::optional<quint32> channel;
    std::optional<quint32> sampleRate;
    std::optional<double> pascalsPerFullScale;
    QByteArray profileDigest;
};

struct EventAudioEvidence
{
    QJsonObject metadata;
    QString metadataPath;
    QString audioPath;
    QByteArray metadataDigest;
    QString integrity;
    QString linkProblem;
};

struct EventAudioInventory
{
    QString directory;
    EventAudioIdentity identity;
    QHash<QString, QByteArray> frozenDigests;
    bool frozen = false;
};

class EventAudioArchive
{
public:
    enum class Verification { MetadataOnly, Full };
    static constexpr quint64 PreRollSeconds = 10;
    static constexpr quint64 PostRollSeconds = 10;
    static constexpr quint64 MaximumClipSeconds = 60;
    static constexpr qint64 MaximumMetadataBytes = 1024 * 1024;

    static QByteArray profileDigest(const QJsonObject &profile);
    // Full verification includes finalized WAV headers and sample digests;
    // metadata-only inspection never claims the audio is verified.
    static bool inspect(const QString &directory, const EventAudioIdentity &identity,
                        QVector<EventAudioEvidence> &events, QString &error,
                        Verification verification = Verification::Full);
    static bool inspectInventory(const EventAudioInventory &inventory,
                                 QVector<EventAudioEvidence> &events, QString &error);
    static bool verifyClip(EventAudioEvidence &event, QString &error);
    static bool copyVerifiedClip(const EventAudioEvidence &event, const QString &directory,
                                 QJsonArray &files, QString &error);
    static QJsonArray describe(const QVector<EventAudioEvidence> &events);
};

} // namespace soundlevel
