#ifndef WORKER_IOSWORKER_H
#define WORKER_IOSWORKER_H

#include <QString>
#include "workerinput.h"

namespace worker
{

bool startIosWorker(const QString& stateDirectory, const WorkerInputOpener& inputOpener,
                    const WorkerInputGainReader& inputGainReader, QString& error);
void stopIosWorker();

} // namespace worker

#endif
