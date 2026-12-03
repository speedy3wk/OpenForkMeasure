#include "hostproxy.h"

#include "math/locationcorrection.h"

#include <cmath>

namespace control
{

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

LocationCheckCapture HostProxy::locationCaptureFromReply(const QVariant& reply) const
{
    return LocationCheckCapture::fromVariantMap(reply.toMap());
}

LocationTransferPreview HostProxy::locationTransferPreview(const LocationCheckCapture& baseline,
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

} // namespace control
