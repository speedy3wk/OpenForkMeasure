#include "workspaceproxy.h"

#include "workspace.h"
#include "math/locationcorrection.h"
#include "worker/workerclient.h"

#include <cmath>

namespace workspace
{

QVariant WorkspaceProxy::inspectCapturedCheck(const QString& measurementPointId, const QString& captureId,
                                              const QString& directory, bool post)
{
    return runPayload(QStringLiteral("inspectCapturedCheck"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId},
                       {"captureId", captureId},
                       {"directory", directory},
                       {"post", post}}));
}

bool WorkspaceProxy::recordCapturedCheck(const QString& measurementPointId, const QString& captureId,
                                         const QString& directory, const QString& expectedDigest, bool post)
{
    return runCommand(QStringLiteral("recordCapturedCheck"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId},
                       {"captureId", captureId},
                       {"directory", directory},
                       {"expectedDigest", expectedDigest},
                       {"post", post}}));
}

QVariant WorkspaceProxy::inspectGuidedCheck(const QString& measurementPointId, const QString& directory, bool post)
{
    return runPayload(QStringLiteral("inspectGuidedCheck"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId}, {"directory", directory}, {"post", post}}));
}

bool WorkspaceProxy::recordGuidedCheck(const QString& measurementPointId, const QString& directory,
                                       const QString& expectedDigest, bool post)
{
    return runCommand(QStringLiteral("recordGuidedCheck"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId},
         {"directory", directory},
         {"expectedDigest", expectedDigest},
         {"post", post}}));
}

QVariant WorkspaceProxy::prepareAcousticCheck(const QString& measurementPointId, const QString& phase,
                                              double referenceDb, double frequencyHz, int durationSeconds)
{
    return runPayload(QStringLiteral("prepareAcousticCheck"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId},
         {"phase", phase},
         {"referenceDb", referenceDb},
         {"frequencyHz", frequencyHz},
         {"durationSeconds", durationSeconds}}));
}

QString WorkspaceProxy::captureCheck(const QString& measurementPointId, const QString& phase, double referenceDb,
                                     double frequencyHz, int durationSeconds)
{
    runCommand(QStringLiteral("captureCheck"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId},
                {"phase", phase},
                {"referenceDb", referenceDb},
                {"frequencyHz", frequencyHz},
                {"durationSeconds", durationSeconds},
                {"confirmed", true}}));
    return m_lastRequestId;
}

QVariant WorkspaceProxy::prepareSourceAcousticCheck(const QString& sourceId, double referenceDb, double frequencyHz,
                                                    int durationSeconds)
{
    return runPayload(QStringLiteral("prepareSourceAcousticCheck"), QJsonObject::fromVariantMap({{"sourceId", sourceId},
         {"referenceDb", referenceDb},
         {"frequencyHz", frequencyHz},
         {"durationSeconds", durationSeconds}}));
}

QVariant WorkspaceProxy::inspectSourceAcousticCheck(const QString& sourceId, const QString& captureId)
{
    return runPayload(QStringLiteral("inspectSourceAcousticCheck"), QJsonObject::fromVariantMap({{"sourceId", sourceId}, {"captureId", captureId}}));
}

bool WorkspaceProxy::applySourceAcousticGain(const QString& sourceId, const QString& captureId,
                                             const QString& expectedDigest, bool confirmed)
{
    return runCommand(QStringLiteral("applySourceAcousticGain"), QJsonObject::fromVariantMap({{"sourceId", sourceId},
         {"captureId", captureId},
         {"expectedDigest", expectedDigest},
         {"confirmed", confirmed}}));
}

bool WorkspaceProxy::confirmSourceCalibration(const QString& sourceId, const QString& captureId,
                                              const QString& expectedDigest)
{
    return runCommand(QStringLiteral("confirmSourceCalibration"), QJsonObject::fromVariantMap({{"sourceId", sourceId}, {"captureId", captureId}, {"expectedDigest", expectedDigest}}));
}

QVariant WorkspaceProxy::applyCapturedGain(const QString& measurementPointId, const QString& checkId, bool confirmed)
{
    return runPayload(QStringLiteral("applyCapturedGain"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId}, {"checkId", checkId}, {"confirmed", confirmed}}));
}

QVariant WorkspaceProxy::prepareLocationCheck(const QString& measurementPointId, const QString& position,
                                              const QString& locationName, int durationSeconds,
                                              const QVariantMap& signalSettings, const QString& baselineId)
{
    return runPayload(QStringLiteral("prepareLocationCheck"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId},
         {"position", position},
         {"locationName", locationName},
         {"durationSeconds", durationSeconds},
         {"signalSettings", signalSettings},
         {"baselineId", baselineId}}));
}

QString WorkspaceProxy::captureLocation(const QString& measurementPointId, const QString& position,
                                        const QString& locationName, int durationSeconds,
                                        const QVariantMap& signalSettings, const QString& baselineId)
{
    runCommand(QStringLiteral("captureLocation"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId},
                {"position", position},
                {"locationName", locationName},
                {"durationSeconds", durationSeconds},
                {"signalSettings", signalSettings},
                {"baselineId", baselineId}}));
    return m_lastRequestId;
}

LocationCheckCapture LocationCheckCapture::fromVariantMap(const QVariantMap& capture)
{
    const auto position = capture.value("position").toString();
    const auto captureId = capture.value("captureId").toString();
    bool hasA = false;
    bool hasC = false;
    const auto leqA = capture.value("leqADb").toDouble(&hasA);
    const auto leqC = capture.value("leqCDb").toDouble(&hasC);
    const auto spectrum = QJsonArray::fromVariantList(capture.value("spectrum").toList());
    if (captureId.isEmpty() || (position != QLatin1String("measurement") && position != QLatin1String("target")) ||
        !hasA || !hasC || !std::isfinite(leqA) || !std::isfinite(leqC) || spectrum.isEmpty())
        return {};
    return {captureId, position == QLatin1String("measurement"), capture.value("locationName").toString(), leqA, leqC,
            spectrum};
}

LocationCheckCapture WorkspaceProxy::inspectLocationCheck(const QString& measurementPointId, const QString& captureId)
{
    return LocationCheckCapture::fromVariantMap(runPayload(QStringLiteral("inspectLocation"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId}, {"captureId", captureId}})));
}

LocationCheckCapture WorkspaceProxy::locationCaptureFromReply(const QVariant& reply) const
{
    return LocationCheckCapture::fromVariantMap(reply.toMap());
}

bool WorkspaceProxy::applyCapturedLocation(const QString& measurementPointId, const QString& baselineId,
                                           const QString& targetId, bool confirmed)
{
    return runCommand(QStringLiteral("applyLocation"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId},
         {"baselineId", baselineId},
         {"targetId", targetId},
         {"confirmed", confirmed}}));
}

LocationTransferPreview WorkspaceProxy::locationTransferPreview(const LocationCheckCapture& baseline,
                                                                const LocationCheckCapture& target) const
{
    const auto monitoring = math::LocationCorrection::bandsFromJson(baseline.spectrum);
    const auto measured = math::LocationCorrection::bandsFromJson(target.spectrum);
    math::LocationCorrection correction;
    correction.enabled = true;
    correction.method = QStringLiteral("transfer");
    correction.bands = math::LocationCorrection::transfer(monitoring, measured);
    LocationTransferPreview preview;
    if (!correction.valid())
        return preview;
    preview.available = true;
    preview.correctionA = correction.correctionDb(Weighting::A);
    preview.correctionB = correction.correctionDb(Weighting::B);
    preview.correctionC = correction.correctionDb(Weighting::C);
    preview.correctionZ = correction.correctionDb(Weighting::Z);
    preview.randomErrorDb = math::LocationCorrection::transferErrorDb(monitoring, measured);
    preview.bandCount = int(correction.bands.size());
    return preview;
}

bool WorkspaceProxy::setLocationEnabled(const QString& measurementPointId, bool enabled)
{
    return runCommand(QStringLiteral("setLocationEnabled"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId}, {"enabled", enabled}}));
}

} // namespace workspace
