#ifndef ASSESSMENT_ASSESSMENTTEXT_H
#define ASSESSMENT_ASSESSMENTTEXT_H

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace assessment {

// Every English sentence that the assessment stores in a snapshot (reasons, scopes, duration bases, notes,
// location problems, labels of metrics that are words). The report translates these sentences when rendering; their source texts, with `%1`
// placeholders for variable parts, are in sourceText() (translation context "report"). A sentence is
// emitted only through sentence(), so a new sentence needs a new value here and a source text in the switch of
// sourceText(), which lupdate extracts and the compiler checks for completeness. `Count` ends the list.
enum class Text {
    // Evidence of a recording
    RecordingNotWholeInput,
    RecordingNoDuration,
    ClippingCountUnknown,
    InputInvalidSamples,
    InputSignalMissing,
    RollingWindowUnavailable,
    NoCompleteRollingWindow,
    // Clipping, windows and limit comparison
    ClippedLowerBound,
    ClippedOverLimit,
    ClippedLevelsLowerBounds,
    CompleteWindowOverLimit,
    ObservedEnergyOverLimit,
    RunningWindowAtRisk,
    RunningWindowProvisional,
    WindowUncertain,
    WaitingForLevels,
    LimitComparisonInvalid,
    ValueUnavailable,
    DoseUnavailable,
    AttenuationNotSupplied,
    ClockWindowCoverage,
    // Profile problems
    ProfileRevisionMismatch,
    ProfileRevisionUnknown,
    ProfileUnsupported,
    RulesInvalid,
    NoLimits,
    CustomSourceRequired,
    CustomRuleInvalid,
    CustomRuleFields,
    RollingWindowLength,
    // Location of the audience
    LocationEnabledNotBoolean,
    LocationNotDocumented,
    LocationMethodMissing,
    DirectMeasurementCoincident,
    TransferNotDescribed,
    TransferBandsInvalid,
    // Results of a profile
    NoRecordedPoints,
    PointsNotAssessable,
    PointValuesUnavailable,
    AudienceScope,
    AudienceDurationBasis,
    OccupationalScope,
    OccupationalScopeEu,
    OccupationalDurationBasis,
    CustomScope,
    UnsupportedScope,
    CustomDurationBasis,
    Lex8hScope,
    // Labels of metrics that are words rather than symbols
    MetricSampledPeakC,
    MetricFastMaximumA,
    MetricSlowMaximumA,
    MetricImpulseMaximumA,
    MetricLex8hContribution,
    MetricTwaDosimeter,
    MetricRollingLeqA,
    MetricRollingLeqC,
    RollingLeqWindow,
    Count
};

// The English source text, written with `%1`, `%2` for variable parts.
const char *sourceText(Text text);
// The sentence as stored in a snapshot: the source text with the arguments filled in.
QString sentence(Text text, const QStringList &arguments = {});
// The source texts of all sentences.
QStringList sourceTexts();

struct StoredText
{
    const char *sourceText;
    QStringList arguments;
};
// The registered sentence that `stored` is an instance of, with its arguments; empty for other texts.
std::optional<StoredText> parseText(const QString &stored);

} // namespace assessment

#endif // ASSESSMENT_ASSESSMENTTEXT_H
