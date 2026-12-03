#include "host.h"

#include "math/locationcorrection.h"

#include <cmath>

namespace control
{

LocationCheckCapture LocationCheckCapture::fromJson(const QJsonObject& capture)
{
    const auto position = capture.value("position").toString();
    const auto captureId = capture.value("captureId").toString();
    const auto a = capture.value("leqADb");
    const auto c = capture.value("leqCDb");
    const auto leqA = a.toDouble();
    const auto leqC = c.toDouble();
    const auto spectrum = math::LocationCorrection::bandsFromJson(capture.value("spectrum").toArray());
    if (captureId.isEmpty() || (position != QLatin1String("measurement") && position != QLatin1String("target")) ||
        !a.isDouble() || !c.isDouble() || !std::isfinite(leqA) || !std::isfinite(leqC) || spectrum.isEmpty())
        return {};
    return {captureId, position == QLatin1String("measurement"), capture.value("locationName").toString(), leqA, leqC,
            spectrum};
}

control::LocationCheckCapture Host::locationCaptureFromReply(const QJsonObject& reply) const
{
    return LocationCheckCapture::fromJson(reply);
}

control::LocationTransferPreview Host::locationTransferPreview(const control::LocationCheckCapture& baseline,
                                                               const control::LocationCheckCapture& target) const
{
    const auto& monitoring = baseline.spectrum;
    const auto& measured = target.spectrum;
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
