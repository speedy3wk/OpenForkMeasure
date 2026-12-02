#ifndef AUTOSHOTANALYSIS_H
#define AUTOSHOTANALYSIS_H

#include <QCoreApplication>
#include <QList>
#include <QString>
#include "shared/source_shared.h"

class SourceList;

// Follow-up analyses of the Auto Shot workflows. They read finished captures and add the derived
// sources (suggestions, predicted sums, averages, EQ proposals) to the source list.
class AutoShotAnalysis
{
    Q_DECLARE_TR_FUNCTIONS(AutoShotAnalysis)

public:
    struct Outcome {
        bool ok = false;
        // The result on success, the reason on failure.
        QString text;
    };

    static Outcome alignTopSub(SourceList& sources, const Shared::Source& top, const Shared::Source& sub,
                               double crossoverLow, double crossoverHigh);
    static Outcome delayChange(const Shared::Source& main, const Shared::Source& delaySpeaker, long mainDelay,
                               long speakerArrival);
    static Outcome spatialAverage(SourceList& sources, const QList<Shared::Source>& captures);
    static Outcome proposeEq(SourceList& sources, const Shared::Source& source, double lowHz, double highHz);
};

#endif
