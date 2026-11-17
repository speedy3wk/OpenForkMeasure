/**
 *  OSM
 *  Copyright (C) 2026  OpenForkMeasure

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
#include "timelineseriesnode.h"

#include <cmath>
#include <Metal/Metal.h>

namespace Chart {

#define id_cast(T, t) static_cast<id<T>>(t)

TimelineSeriesNode::TimelineSeriesNode(QQuickItem *item) : XYSeriesNode(item)
{
}

TimelineSeriesNode::~TimelineSeriesNode()
{
    [id_cast(MTLRenderPipelineState, m_pipeline) release];
}

void TimelineSeriesNode::initRender()
{
    m_pipeline = initLine("lineVertex");
}

void TimelineSeriesNode::synchronizeSeries()
{
    synchronizeMatrix();
    if (auto *timeline = dynamic_cast<TimelinePlot *>(plot())) {
        m_correctionADb = timeline->correctionADb();
        m_correctionCDb = timeline->correctionCDb();
        m_limitDb = timeline->limitDb();
        m_points = timeline->timelinePoints(m_source.get());
    }
}

void TimelineSeriesNode::renderSeries()
{
    if (m_points.isEmpty()) {
        clearRender();
        return;
    }

    // Two traces plus the limit line, each segment needs six vertices.
    const auto maxSegments = static_cast<unsigned int>(m_points.size()) * 2 + 1;
    unsigned int maxBufferSize = maxSegments * VERTEX_PER_SEGMENT * LINE_VERTEX_SIZE;
    unsigned int verticiesCount = 0;
    float *vertex_ptr = vertexBuffer(maxBufferSize);
    unsigned int j = 0;

    // A gap in the recording must not be bridged: the line stops and restarts.
    const auto drawTrace = [&](bool useA) {
        bool havePrevious = false;
        float previousX = 0;
        float previousY = 0;
        for (const auto &point : m_points) {
            const bool available = useA ? point.aAvailable : point.cAvailable;
            if (!available || point.gapBefore) {
                havePrevious = false;
            }
            if (!available)
                continue;
            const double value = (useA ? point.aDb + m_correctionADb :
                                  point.cDb + m_correctionCDb);
            if (!std::isfinite(value)) {
                havePrevious = false;
                continue;
            }
            const auto x = static_cast<float>((point.startSeconds + point.endSeconds) / 2);
            const auto y = static_cast<float>(value);
            if (havePrevious) {
                addLineSegment(vertex_ptr, j, verticiesCount, previousX, previousY, x, y, 1, 1);
            }
            previousX = x;
            previousY = y;
            havePrevious = true;
        }
    };
    drawTrace(true);
    drawTrace(false);

    if (std::isfinite(m_limitDb)) {
        const auto from = static_cast<float>(m_points.front().startSeconds);
        const auto to = static_cast<float>(m_points.back().endSeconds);
        const auto limit = static_cast<float>(m_limitDb);
        addLineSegment(vertex_ptr, j, verticiesCount, from, limit, to, limit, 1, 1);
    }

    encodeLine(m_pipeline, verticiesCount);
}

void TimelineSeriesNode::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(m_xMin, m_xMax, m_yMin, m_yMax, -1, 1);
}

} // namespace chart
