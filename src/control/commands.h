#ifndef CONTROL_COMMANDS_H
#define CONTROL_COMMANDS_H

#include <QObject>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <memory>
#include <functional>
#include <optional>

#include "audio/deviceinfo.h"
#include "shared/source_shared.h"
#include "workspace/workspacevalues.h"

class Generator;
class InputSource;
class SourceList;

namespace worker
{
class WorkerClient;
}
namespace workspace
{
class Workspace;
}

namespace control
{
enum class Origin { Local, Remote };

struct CommandResult {
    CommandState::State state = CommandState::Unknown;
    QString error;
    QJsonObject result;
};

class Commands : public QObject
{
    Q_OBJECT

public:
    explicit Commands(workspace::Workspace* workspace, worker::WorkerClient* worker,
                      std::shared_ptr<SourceList> sources, std::shared_ptr<Generator> generator,
                      QObject* parent = nullptr);
    ~Commands() override;

    CommandResult execute(const QString& operation, const QJsonObject& arguments, Origin origin);
    static std::optional<CommandResult> remoteDenial(const QString& operation);
    QJsonObject checkSnapshots() const;
    void setDeviceListProvider(std::function<audio::DeviceInfo::List()> provider);
    audio::DeviceInfo::List devices() const;

private:
    QString generatorChangeBlocker(const QJsonObject& arguments) const;
    CommandResult setGeneratorDevice(const QString& deviceId) const;
    CommandResult setGeneratorChannels(const QJsonArray& requested) const;
    CommandResult setGeneratorSweep(const QJsonObject& sweep) const;
    bool applyGeneratorValue(const QString& field, const QJsonValue& value) const;
    CommandResult commandSetGenerator(const QJsonObject& arguments);
    Shared::Source sourceSettingTarget(const QJsonObject& arguments, const QUuid& sourceId) const;
    bool frozenByPreparation(const QUuid& sourceId) const;
    QString sourceChangeBlocker(const QJsonObject& arguments, const Shared::Source& target, bool frozen) const;
    CommandResult applySourceSetting(const Shared::Source& target, const QString& field, const QJsonValue& value) const;
    std::optional<bool> applyUnionSetting(const Shared::Source& target, const QString& field, const QJsonValue& value,
                                          QString& error) const;
    std::optional<bool> applyWindowingSetting(const Shared::Source& target, const QString& field,
                                              const QJsonValue& value, QString& error) const;
    bool applyInputSetting(const std::shared_ptr<InputSource>& source, const QString& field,
                           const QJsonValue& value) const;
    bool storeSourceCopy(Abstract::Source& source) const;
    CommandResult commandSetSource(const QJsonObject& arguments) const;
    CommandResult commandCreateJob(const QJsonObject& arguments);
    CommandResult commandPrepareMeasurement(const QJsonObject& arguments);
    CommandResult commandSaveProfile(const QJsonObject& arguments);
    CommandResult commandAddPoint(const QJsonObject& arguments, Origin origin);
    enum class CheckCaptureKind { Acoustic, SourceAcoustic, Location };
    CommandResult startCheckCapture(const QJsonObject& arguments, CheckCaptureKind kind, const QString& subjectId,
                                    const QString& phase, const QString& keepId,
                                    const std::function<QJsonObject()>& prepare);
    void releaseTerminalCheckCaptures();
    void releaseCompletedCheckCaptures(const QString& subjectId, CheckCaptureKind kind, const QString& phase,
                                       const QString& keepId = {});
    bool completedCheckCapture(const QString& captureId, CheckCaptureKind kind, const QString& subjectId,
                               workspace::Recording& recording) const;
    CommandResult commandReleaseCheckCapture(const QJsonObject& arguments);
    CommandResult commandCaptureCheck(const QJsonObject& arguments);
    QString latestCheckId(const QString& measurementPointId) const;
    CommandResult commandCapturedCheck(const QString& operation, const QJsonObject& arguments);
    CommandResult commandCaptureLocation(const QJsonObject& arguments);
    CommandResult commandLocationCheck(const QString& operation, const QJsonObject& arguments);
    CommandResult commandSourceAcousticCheck(const QString& operation, const QJsonObject& arguments);
    CommandResult commandPrepareRecording(const QJsonObject& arguments);
    CommandResult commandStartRecording(const QJsonObject& arguments);
    CommandResult commandStopRecording(const QJsonObject& arguments);
    CommandResult commandImportRecordedMeasurement(const QJsonObject& arguments);
    CommandResult commandStartSourceAcousticCheck(const QJsonObject& arguments);
    CommandResult commandSetLocationEnabled(const QJsonObject& arguments);
    std::optional<workspace::Recording> reviewableRecording(const QString& measurementId) const;
    CommandResult beginRecordingImport(const QString& measurementId, const workspace::Recording& recording);
    void syncRecordingObservations();
    void forgetCheck(const QString& checkId);
    QString commandError(const QString& fallback) const;

    QPointer<workspace::Workspace> m_workspace;
    QPointer<worker::WorkerClient> m_worker;
    std::shared_ptr<SourceList> m_sources;
    std::shared_ptr<Generator> m_generator;
    struct ActiveCheck {
        QString subjectId;
        CheckCaptureKind kind = CheckCaptureKind::Acoustic;
        QString phase;
        bool releaseRequested = false;
    };
    QHash<QString, ActiveCheck> m_checkCaptures;
    std::function<audio::DeviceInfo::List()> m_deviceListProvider;
    QSet<QString> m_observedRecordings;
    QSet<QString> m_recordingsAwaitingStart;
    QHash<QString, QString> m_automaticImportAttempts;
};

inline CommandResult commandCompleted(const QJsonObject& result = {})
{
    return {CommandState::Completed, {}, result};
}
inline CommandResult commandPending(const QJsonObject& result = {})
{
    return {CommandState::Pending, {}, result};
}
inline CommandResult commandFailed(const QString& error = {})
{
    return {CommandState::Failed, error, {}};
}
inline CommandResult commandDenied(const QString& error)
{
    return {CommandState::Denied, error, {}};
}

} // namespace control

#endif
