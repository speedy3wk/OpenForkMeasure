#include "assessmenttext.h"

#include <QCoreApplication>
#include <QRegularExpression>

namespace assessment
{

const char* sourceText(Text text)
{
    switch (text) {
    case Text::RecordingNotWholeInput:
        return QT_TRANSLATE_NOOP("report", "The recording does not cover the whole input.");
    case Text::RecordingNoDuration:
        return QT_TRANSLATE_NOOP("report", "The recording has no usable duration.");
    case Text::ClippingCountUnknown:
        return QT_TRANSLATE_NOOP("report", "The clipping count of the input is unknown.");
    case Text::InputInvalidSamples:
        return QT_TRANSLATE_NOOP("report", "The input delivered invalid samples.");
    case Text::InputSignalMissing:
        return QT_TRANSLATE_NOOP("report", "Parts of the input signal are missing.");
    case Text::RollingWindowUnavailable:
        return QT_TRANSLATE_NOOP("report", "The rolling window is unavailable for this recording.");
    case Text::NoCompleteRollingWindow:
        return QT_TRANSLATE_NOOP("report", "The recording has no complete valid %1-minute window.");
    case Text::ClippedLowerBound:
        return QT_TRANSLATE_NOOP(
            "report", "The input clipped, so this level is a lower bound and compliance cannot be confirmed.");
    case Text::ClippedOverLimit:
        return QT_TRANSLATE_NOOP(
            "report", "The input clipped. The true level is at least this high and already exceeds the limit.");
    case Text::ClippedLevelsLowerBounds:
        return QT_TRANSLATE_NOOP("report",
                                 "The input clipped. Levels are lower bounds; compliance cannot be confirmed.");
    case Text::CompleteWindowOverLimit:
        return QT_TRANSLATE_NOOP("report", "A complete 30-minute window exceeded the limit.");
    case Text::ObservedEnergyOverLimit:
        return QT_TRANSLATE_NOOP(
            "report", "The energy observed in a 30-minute window already exceeds the limit for the whole window.");
    case Text::RunningWindowAtRisk:
        return QT_TRANSLATE_NOOP("report", "At the current level the running 30-minute window ends above the limit.");
    case Text::RunningWindowProvisional:
        return QT_TRANSLATE_NOOP("report", "The running 30-minute window is provisional until it completes.");
    case Text::WindowUncertain:
        return QT_TRANSLATE_NOOP("report", "The 30-minute window has uncertain timing or input.");
    case Text::WaitingForLevels:
        return QT_TRANSLATE_NOOP("report", "Waiting for valid measured levels.");
    case Text::LimitComparisonInvalid:
        return QT_TRANSLATE_NOOP("report", "The limit comparison is invalid.");
    case Text::ValueUnavailable:
        return QT_TRANSLATE_NOOP("report", "This value is unavailable for the recording.");
    case Text::DoseUnavailable:
        return QT_TRANSLATE_NOOP("report", "The integrated noise dose is unavailable for this recording.");
    case Text::AttenuationNotSupplied:
        return QT_TRANSLATE_NOOP("report",
                                 "This exposure limit includes hearing-protector attenuation, which was not supplied.");
    case Text::ClockWindowCoverage:
        return QT_TRANSLATE_NOOP(
            "report",
            "Over-limit needs a complete window above the limit or observed energy that alone exceeds it for the whole 30 minutes. A running window is provisional; the remaining budget is the average level the rest of the window may still have.");
    case Text::ProfileRevisionMismatch:
        return QT_TRANSLATE_NOOP("report", "The selected measurement profile does not match a supported revision.");
    case Text::ProfileRevisionUnknown:
        return QT_TRANSLATE_NOOP("report", "Unknown or missing profile revision.");
    case Text::ProfileUnsupported:
        return QT_TRANSLATE_NOOP("report", "Unsupported or obsolete profile.");
    case Text::RulesInvalid:
        return QT_TRANSLATE_NOOP("report", "Missing or invalid assessment rules.");
    case Text::NoLimits:
        return QT_TRANSLATE_NOOP("report", "No assessment limits are configured.");
    case Text::CustomSourceRequired:
        return QT_TRANSLATE_NOOP("report", "Custom thresholds require a saved source or user rationale.");
    case Text::CustomRuleInvalid:
        return QT_TRANSLATE_NOOP("report", "Invalid custom rule.");
    case Text::CustomRuleFields:
        return QT_TRANSLATE_NOOP(
            "report",
            "Custom rules require unique IDs, a supported metric, finite limitDb and a supported comparison.");
    case Text::RollingWindowLength:
        return QT_TRANSLATE_NOOP(
            "report", "Rolling Leq rules require a supported window length (1, 5, 10, 15, 30, 60 or 120 minutes).");
    case Text::LocationEnabledNotBoolean:
        return QT_TRANSLATE_NOOP("report", "Location correction enabled must be a boolean.");
    case Text::LocationNotDocumented:
        return QT_TRANSLATE_NOOP(
            "report", "Document the microphone location, the audience reference location and the correction method.");
    case Text::LocationMethodMissing:
        return QT_TRANSLATE_NOOP("report", "Select a direct measurement or a documented transfer correction.");
    case Text::DirectMeasurementCoincident:
        return QT_TRANSLATE_NOOP(
            "report", "Direct measurements require coincident microphone and audience locations with zero correction.");
    case Text::TransferNotDescribed:
        return QT_TRANSLATE_NOOP("report", "Describe how the third-octave transfer was determined.");
    case Text::TransferBandsInvalid:
        return QT_TRANSLATE_NOOP("report",
                                 "The measured transfer needs finite third-octave bands between -60 and +60 dB.");
    case Text::NoRecordedPoints:
        return QT_TRANSLATE_NOOP("report", "No recorded points.");
    case Text::PointsNotAssessable:
        return QT_TRANSLATE_NOOP("report", "One or more recorded points or rules are not assessable.");
    case Text::PointValuesUnavailable:
        return QT_TRANSLATE_NOOP("report", "One or more values are unavailable for the recording.");
    case Text::AudienceScope:
        return QT_TRANSLATE_NOOP(
            "report",
            "Measured level limits at the documented audience locations. Equipment suitability and operator duties are documented separately.");
    case Text::AudienceDurationBasis:
        return QT_TRANSLATE_NOOP(
            "report", "Observed sample exposure only; no assumed silence, gap filling or unrecorded event coverage.");
    case Text::OccupationalScope:
        return QT_TRANSLATE_NOOP(
            "report",
            "Area noise level at the microphone position during the recorded period; not a personal exposure measurement. Exceedances are definitive; results below a limit cover only the recorded period.");
    case Text::OccupationalScopeEu:
        return QT_TRANSLATE_NOOP(
            "report",
            "Area noise level at the microphone position during the recorded period; not a personal exposure measurement. Action values are compared to unattenuated levels; exposure limits requiring hearing-protector attenuation are not assessable without attenuation data.");
    case Text::OccupationalDurationBasis:
        return QT_TRANSLATE_NOOP(
            "report",
            "Recorded samples only; no shift extrapolation. The unrecorded remainder of the shift is not assessed.");
    case Text::CustomScope:
        return QT_TRANSLATE_NOOP("report", "Saved custom thresholds; no regulatory compliance claim.");
    case Text::UnsupportedScope:
        return QT_TRANSLATE_NOOP("report", "Unsupported or unavailable measurement profile.");
    case Text::CustomDurationBasis:
        return QT_TRANSLATE_NOOP(
            "report", "Actual recorded samples only; no gap filling, shift extrapolation or point summation.");
    case Text::Lex8hScope:
        return QT_TRANSLATE_NOOP(
            "report", "Eight-hour-normalized contribution of this recording, not established daily personal exposure.");
    case Text::MetricSampledPeakC:
        return QT_TRANSLATE_NOOP("report", "LC sampled peak");
    case Text::MetricFastMaximumA:
        return QT_TRANSLATE_NOOP("report", "LA Fast maximum");
    case Text::MetricSlowMaximumA:
        return QT_TRANSLATE_NOOP("report", "LA Slow maximum");
    case Text::MetricImpulseMaximumA:
        return QT_TRANSLATE_NOOP("report", "LA Impulse maximum");
    case Text::MetricLex8hContribution:
        return QT_TRANSLATE_NOOP("report", "LEX,8h contribution");
    case Text::MetricTwaDosimeter:
        return QT_TRANSLATE_NOOP("report", "TWA (dosimeter)");
    case Text::MetricRollingLeqA:
        return QT_TRANSLATE_NOOP("report", "Max LAeq,T (sliding)");
    case Text::MetricRollingLeqC:
        return QT_TRANSLATE_NOOP("report", "Max LCeq,T (sliding)");
    case Text::RollingLeqWindow:
        return QT_TRANSLATE_NOOP("report", "Max L%1eq,%2 min (sliding)");
    case Text::Count:
        break;
    }
    return "";
}

QString sentence(Text text, const QStringList& arguments)
{
    auto result = QString::fromUtf8(sourceText(text));
    for (const auto& argument : arguments)
        result = result.arg(argument);
    return result;
}

QStringList sourceTexts()
{
    QStringList texts;
    for (int i = 0; i < static_cast<int>(Text::Count); ++i)
        texts.append(QString::fromUtf8(sourceText(static_cast<Text>(i))));
    return texts;
}

std::optional<StoredText> parseText(const QString& stored)
{
    for (int i = 0; i < static_cast<int>(Text::Count); ++i) {
        const auto* source = sourceText(static_cast<Text>(i));
        const auto pattern = QString::fromUtf8(source);
        if (!pattern.contains(QLatin1Char('%'))) {
            if (pattern == stored)
                return StoredText{source, {}};
            continue;
        }
        // Placeholders become capture groups; the rest of the source text must match literally.
        static const QRegularExpression placeholder(QStringLiteral("%(\\d)"));
        QString expression = QStringLiteral("^");
        qsizetype end = 0;
        auto matches = placeholder.globalMatch(pattern);
        while (matches.hasNext()) {
            const auto match = matches.next();
            expression +=
                QRegularExpression::escape(pattern.mid(end, match.capturedStart() - end)) + QStringLiteral("(.+)");
            end = match.capturedEnd();
        }
        expression += QRegularExpression::escape(pattern.mid(end)) + QLatin1Char('$');
        const auto match = QRegularExpression(expression).match(stored);
        if (match.hasMatch())
            return StoredText{source, match.capturedTexts().mid(1)};
    }
    return std::nullopt;
}

} // namespace assessment
