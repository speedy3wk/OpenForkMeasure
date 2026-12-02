/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#ifndef CHART_LEVELSERIESNODE_H
#define CHART_LEVELSERIESNODE_H

#include <deque>
#include <QElapsedTimer>

#include "xyseriesnode.h"
#include "chart/levelplot.h"

namespace Chart
{

class LevelSeriesNode : public XYSeriesNode
{
    Q_OBJECT

public:
    LevelSeriesNode(QQuickItem* item);
    ~LevelSeriesNode();

protected:
    void initRender() override;
    void synchronizeSeries() override;
    void renderSeries() override;
    void updateMatrix() override;

private:
    //! MTLRenderPipelineState
    void* m_pipeline = nullptr;

    Weighting::Curve m_curve = Weighting::A;
    Meter::Time m_time = Meter::Slow;
    QString m_timeName;
    LevelPlot::Mode m_mode = LevelPlot::SPL;
    LevelPlot::Type m_type = LevelPlot::RMS;
    int m_response = -1;
    double m_sampleLeq = NAN;
    //! Monotonic clock for sample timestamps; restarted only when the history resets.
    QElapsedTimer m_clock;
    //! Clock time the next sample is due, kept phase-locked to the sample interval.
    qint64 m_nextSampleMs = 0;
    //! Accumulated pause duration, added to stored timestamps so the trace does not jump.
    qint64 m_shiftMs = 0;
    qint64 m_pauseStartMs = 0;
    math::Leq m_leq;

    bool m_pause = false;

    struct timePoint {
        qint64 timeMs;
        float value;
    };
    static const unsigned int MAX_HISTORY_SIZE = 750;
    std::deque<timePoint> m_history;

    qint64 sampleIntervalMs() const;
    qint64 currentTimeMs() const;
    void resetHistory();
};

} // namespace chart

#endif // CHART_LEVELSERIESNODE_H
