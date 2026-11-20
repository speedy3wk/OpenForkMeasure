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

#include <algorithm>
#include <array>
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
    if (auto *timeline = dynamic_cast<TimelinePlot *>(plot()))
        m_traces = timeline->timelineTraces(m_source.get());
}

void TimelineSeriesNode::renderSeries()
{
    unsigned int maxSegments = 0;
    for (const auto &trace : std::as_const(m_traces))
        for (const auto &run : trace.runs)
            maxSegments += static_cast<unsigned int>(std::max<qsizetype>(run.size() - 1, 0));
    if (maxSegments == 0 || !m_pipeline) {
        clearRender();
        return;
    }

    float *vertex_ptr = vertexBuffer(maxSegments * VERTEX_PER_SEGMENT * LINE_VERTEX_SIZE);
    unsigned int verticiesCount = 0;
    unsigned int j = 0;
    struct Range {
        unsigned int start;
        unsigned int count;
        std::array<float, 4> color;
    };
    QVector<Range> ranges;
    // Runs never bridge a gap; the vertex weight is the fragment alpha.
    for (const auto &trace : std::as_const(m_traces)) {
        const unsigned int start = verticiesCount;
        for (const auto &run : trace.runs) {
            for (qsizetype i = 1; i < run.size(); ++i) {
                addLineSegment(vertex_ptr, j, verticiesCount,
                               static_cast<float>(run[i - 1].x()), static_cast<float>(run[i - 1].y()),
                               static_cast<float>(run[i].x()), static_cast<float>(run[i].y()),
                               trace.opacity, trace.opacity);
            }
        }
        if (verticiesCount > start)
            ranges.append({start, verticiesCount - start,
                           {{static_cast<float>(trace.color.redF()), static_cast<float>(trace.color.greenF()),
                             static_cast<float>(trace.color.blueF()), 1.f}}});
    }

    void *matrix_ptr = [id_cast(MTLBuffer, m_matrixBuffer) contents];
    if (matrix_ptr)
        m_matrix.copyDataTo(static_cast<float *>(matrix_ptr));
    auto encoder = id_cast(MTLRenderCommandEncoder, commandEncoder());
    [encoder setVertexBuffer: id_cast(MTLBuffer, m_vertexBuffer) offset: 0 atIndex: 0];
    [encoder setVertexBuffer: id_cast(MTLBuffer, m_matrixBuffer) offset: 0 atIndex: 1];
    [encoder setVertexBuffer: id_cast(MTLBuffer, m_sizeBuffer)   offset: 0 atIndex: 2];
    [encoder setVertexBuffer: id_cast(MTLBuffer, m_widthBuffer)  offset: 0 atIndex: 3];
    [encoder setRenderPipelineState: id_cast(MTLRenderPipelineState, m_pipeline)];
    for (const auto &range : std::as_const(ranges)) {
        [encoder setFragmentBytes: range.color.data() length: sizeof(range.color) atIndex: 1];
        [encoder drawPrimitives: MTLPrimitiveTypeTriangle
                 vertexStart: range.start
                 vertexCount: range.count];
    }
    [encoder endEncoding];
}

void TimelineSeriesNode::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(m_xMin, m_xMax, m_yMin, m_yMax, -1, 1);
}

} // namespace chart
