/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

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
#include "spectrogramseriesnode.h"
#include "../spectrogramplot.h"
#include <Metal/Metal.h>

namespace Chart {

#define id_cast(T, t) static_cast<id<T>>(t)

SpectrogramSeriesNode::SpectrogramSeriesNode(QQuickItem *item) : XYSeriesNode(item),
    m_min(0), m_mid(0), m_max(0), m_floor(-140), m_pointsPerOctave(0), m_sourceSize(0),
    m_timer(),
    m_pipeline(nullptr), m_indiciesBuffer(nullptr)
{
    m_timer.start();
    connect(source().get(), &Abstract::Source::readyRead, this,
        [pending = m_dataReady]() { pending->store(true); }, Qt::DirectConnection);
}

SpectrogramSeriesNode::~SpectrogramSeriesNode()
{
    [id_cast(MTLRenderPipelineState, m_pipeline) release];
    [id_cast(MTLBuffer, m_indiciesBuffer) release];
}

void SpectrogramSeriesNode::initRender()
{
    auto library = id_cast(MTLLibrary, m_library);
    auto vertexProgram = [library newFunctionWithName:@"logColorVertex" ];
    auto fragmentProgram = [library newFunctionWithName:@"fillPointColor" ];

    MTLVertexDescriptor *inputLayout = [MTLVertexDescriptor vertexDescriptor];
    inputLayout.attributes[0].format = MTLVertexFormatFloat2;
    inputLayout.attributes[0].offset = 0;
    inputLayout.attributes[0].bufferIndex = 0;

    inputLayout.attributes[1].format = MTLVertexFormatFloat4;
    inputLayout.attributes[1].offset = 2 * sizeof(float);
    inputLayout.attributes[1].bufferIndex = 0;
    inputLayout.layouts[0].stride = 6 * sizeof(float);

    auto pipelineStateDescriptor = static_cast<MTLRenderPipelineDescriptor *>(allocPipelineStateDescriptor());
    pipelineStateDescriptor.vertexDescriptor = inputLayout;
    pipelineStateDescriptor.vertexFunction = vertexProgram;
    pipelineStateDescriptor.fragmentFunction = fragmentProgram;

    NSError *error = nil;
    m_pipeline = [
                     id_cast(MTLDevice, m_device)
                     newRenderPipelineStateWithDescriptor: pipelineStateDescriptor
                     error: &error];

    if (!m_pipeline) {
        const QString msg = QString::fromNSString(error.localizedDescription);
        qDebug() << "Failed to create render pipeline state: %s", qPrintable(msg);
        plot()->setRendererError("Failed to create render pipeline state " + msg);
        m_pipeline = nullptr;
        return;
    }

    [pipelineStateDescriptor release];

    m_matrixBuffer = [
                         id_cast(MTLDevice, m_device)
                         newBufferWithLength: 16 * sizeof(float)
                         options: MTLResourceStorageModeShared
                     ];
}

void SpectrogramSeriesNode::synchronizeSeries()
{
    if (!m_source) {
        return;
    }
    synchronizeMatrix();
    if (auto *spectrogramPlot = dynamic_cast<SpectrogramPlot *>(plot())) {
        if (
            m_pointsPerOctave != spectrogramPlot->pointsPerOctave() ||
            m_sourceSize != m_source->frequencyDomainSize()
        ) {
            m_history.clear();
            m_dataReady->store(true);
        }
        m_sourceSize = m_source->frequencyDomainSize();
        m_pointsPerOctave = spectrogramPlot->pointsPerOctave();
        m_min = spectrogramPlot->min();
        m_mid = spectrogramPlot->mid();
        m_max = spectrogramPlot->max();
        m_floor = spectrogramPlot->floor();
        m_plotActive = spectrogramPlot->active() && m_source->active();
        m_history.setDuration(spectrogramPlot->historySeconds());
        m_history.setActive(m_plotActive, m_timer.elapsed());
    }
}

void SpectrogramSeriesNode::renderSeries()
{
    if (!m_pipeline) {
        return;
    }
    if (!m_source->frequencyDomainSize() || !m_pointsPerOctave) {
        clearRender();
        return;
    }

    if (m_dataReady->exchange(false) && m_plotActive) {
        SpectrogramHistory::Data data;
        data.reserve(m_pointsPerOctave * 11);
        float power = 0;
        iterate(m_pointsPerOctave, [&](const unsigned int &i) {
            power += m_source->module(i) * m_source->module(i);
        }, [&](const float &start, const float &end, const unsigned int &) {
            data.push_back({(start + end) / 2.f, power});
            power = 0;
        });
        m_history.append(std::move(data), m_timer.elapsed());
    }

    if (!m_history.vertexCount()) {
        clearRender();
        return;
    }

    float *vertex_ptr = vertexBuffer(static_cast<unsigned int>(m_history.vertexCapacity()));
    const auto maxIndicesCount = m_history.indexCapacity();
    if ([id_cast(MTLBuffer, m_indiciesBuffer) length] != maxIndicesCount * sizeof(unsigned int)) {
        [id_cast(MTLBuffer, m_indiciesBuffer) release];
        m_indiciesBuffer = [
                               id_cast(MTLDevice, m_device)
                               newBufferWithLength: maxIndicesCount * sizeof(unsigned int)
                               options: MTLResourceStorageModeShared
                           ];
    }
    auto *indicies_ptr = static_cast<unsigned int *>([id_cast(MTLBuffer, m_indiciesBuffer) contents]);
    if (!vertex_ptr || !indicies_ptr) {
        plot()->setRendererError("Cannot allocate spectrogram buffers");
        clearRender();
        return;
    }

    m_history.writeMesh(vertex_ptr, indicies_ptr, m_floor, m_min, m_mid, m_max);

    void *matrix_ptr = [id_cast(MTLBuffer, m_matrixBuffer) contents];
    if (matrix_ptr) {
        m_matrix.copyDataTo(static_cast<float *>(matrix_ptr));
    }

    auto encoder = id_cast(MTLRenderCommandEncoder, commandEncoder());
    [encoder setVertexBuffer: id_cast(MTLBuffer, m_vertexBuffer) offset: 0 atIndex: 0];
    [encoder setVertexBuffer: id_cast(MTLBuffer, m_matrixBuffer) offset: 0 atIndex: 1];
    [encoder setRenderPipelineState: id_cast(MTLRenderPipelineState, m_pipeline)];
    [encoder drawIndexedPrimitives: MTLPrimitiveTypeTriangleStrip
             indexCount: m_history.indexCount()
             indexType: MTLIndexTypeUInt32
             indexBuffer: id_cast(MTLBuffer, m_indiciesBuffer)
             indexBufferOffset: 0
            ];

    [encoder endEncoding];
}

void SpectrogramSeriesNode::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(0, 1, m_yMin, m_yMax, -1, 1);
    m_matrix.scale(1  / logf(m_xMax / m_xMin), 1.0f, 1.0f);
    m_matrix.translate(-1 * logf(m_xMin), 0);
}

const Shared::Source &SpectrogramSeriesNode::source() const
{
    return m_source;
}

} // namespace chart
