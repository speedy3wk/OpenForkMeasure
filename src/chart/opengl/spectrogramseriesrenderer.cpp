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
#include "spectrogramseriesrenderer.h"

#include <QQuickWindow>
#include <cmath>
#include "common/notifier.h"
#include "seriesfbo.h"
#include "../spectrogramplot.h"

using namespace Chart;

SpectrogramSeriesRenderer::SpectrogramSeriesRenderer()
    : FrequencyBasedSeriesRenderer(), m_min(0), m_mid(0), m_max(0), m_floor(-140), m_pointsPerOctave(0), m_timer(),
      m_sourceSize(0), m_active(true)
{
    m_timer.start();
    m_gpuVertices.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    m_gpuIndices.setUsagePattern(QOpenGLBuffer::DynamicDraw);
}

SpectrogramSeriesRenderer::~SpectrogramSeriesRenderer()
{
    QObject::disconnect(m_readConnection);
}

void SpectrogramSeriesRenderer::init()
{
    m_program.addShaderFromSourceFile(QOpenGLShader::Vertex,
                                      m_openGL33CoreFunctions ? ":/spectrogram.vert" : ":/opengl2/logx.vert");
    m_program.addShaderFromSourceFile(QOpenGLShader::Fragment,
                                      m_openGL33CoreFunctions ? ":/spectrogram.frag" : ":/opengl2/color.frag");

    if (!m_program.link()) {
        emit Notifier::getInstance() -> newMessage("SpectrogramSeriesRenderer", m_program.log());
    }
    m_matrixUniform = m_program.uniformLocation("matrix");

    if (!m_openGL33CoreFunctions) {
        m_positionAttribute = m_program.attributeLocation("position");
        m_colorUniform = m_program.attributeLocation("color");
    }
}
void SpectrogramSeriesRenderer::synchronize(QQuickFramebufferObject* item)
{
    XYSeriesRenderer::synchronize(item);
    if (!m_source)
        return;

    if (!m_readConnection) {
        m_readConnection = QObject::connect(
            m_source.get(), &Abstract::Source::readyRead, item, [pending = m_dataReady]() { pending->store(true); },
            Qt::DirectConnection);
    }
    if (auto* plot = dynamic_cast<SpectrogramPlot*>(m_item ? m_item->parent() : nullptr)) {
        if (m_pointsPerOctave != plot->pointsPerOctave() || m_sourceSize != m_source->frequencyDomainSize()) {
            m_refreshBuffers = true;
            m_history.clear();
            m_dataReady->store(true);
            m_vertices.clear();
        }
        m_sourceSize = m_source->frequencyDomainSize();
        m_pointsPerOctave = plot->pointsPerOctave();
        m_min = plot->min();
        m_mid = plot->mid();
        m_max = plot->max();
        m_floor = plot->floor();
        m_active = plot->active() && m_source->active();
        m_history.setDuration(plot->historySeconds());
        m_history.setActive(m_active, m_timer.elapsed());
    }
}

void SpectrogramSeriesRenderer::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(0, 1, m_yMax, m_yMin, -1, 1);
    m_matrix.scale(1 / logf(m_xMax / m_xMin), 1.0f, 1.0f);
    m_matrix.translate(-1 * logf(m_xMin), 0);
}
void SpectrogramSeriesRenderer::renderSeries()
{
    if (!m_source->active() || !m_source->frequencyDomainSize() || !m_pointsPerOctave)
        return;

    if (m_dataReady->exchange(false) && m_active) {
        SpectrogramHistory::Data historyData;
        historyData.reserve(m_pointsPerOctave * 11);
        float power = 0;
        iterate(
            m_pointsPerOctave, [&](const unsigned int& i) { power += m_source->module(i) * m_source->module(i); },
            [&](const float& start, const float& end, const unsigned int&) {
                historyData.push_back({(start + end) / 2.f, power});
                power = 0;
            });
        m_history.append(std::move(historyData), m_timer.elapsed());
    }

    if (!m_history.vertexCount())
        return;

    const auto maxBufferSize = m_history.vertexCapacity();
    const auto maxIndicesCount = m_history.indexCapacity();
    if (m_vertices.size() != maxBufferSize) {
        m_vertices.resize(maxBufferSize);
        m_refreshBuffers = true;
    }

    if (m_indices.size() != maxIndicesCount) {
        m_indices.resize(maxIndicesCount);
        m_refreshBuffers = true;
    }

    m_history.writeMesh(m_vertices.data(), m_indices.data(), m_floor, m_min, m_mid, m_max);
    const auto indicesCount = static_cast<GLsizei>(m_history.indexCount());

    m_program.setUniformValue(m_matrixUniform, m_matrix);

    if (m_openGL33CoreFunctions) {
        if ((!m_gpuVertices.isCreated() && !m_gpuVertices.create()) ||
            (!m_gpuIndices.isCreated() && !m_gpuIndices.create()) ||
            (!m_vertexArray.isCreated() && !m_vertexArray.create())) {
            plot()->setRendererError("Cannot create spectrogram buffers");
            return;
        }

        m_vertexArray.bind();
        if (!m_gpuVertices.bind() || !m_gpuIndices.bind()) {
            plot()->setRendererError("Cannot bind spectrogram buffers");
            return;
        }

        if (m_refreshBuffers) {
            m_gpuIndices.allocate(static_cast<int>(sizeof(unsigned int) * maxIndicesCount));
            m_gpuVertices.allocate(static_cast<int>(sizeof(GLfloat) * maxBufferSize));
            m_openGL33CoreFunctions->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat),
                                                           reinterpret_cast<const void*>(0));
            m_openGL33CoreFunctions->glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat),
                                                           reinterpret_cast<const void*>(2 * sizeof(GLfloat)));
        }
        m_gpuIndices.write(0, m_indices.data(), static_cast<int>(sizeof(unsigned int) * m_history.indexCount()));
        m_gpuVertices.write(0, m_vertices.data(), static_cast<int>(6 * sizeof(GLfloat) * m_history.vertexCount()));

        m_openGL33CoreFunctions->glEnableVertexAttribArray(0);
        m_openGL33CoreFunctions->glEnableVertexAttribArray(1);
        m_openGL33CoreFunctions->glDrawElements(GL_TRIANGLE_STRIP, indicesCount, GL_UNSIGNED_INT, 0);
        m_openGL33CoreFunctions->glDisableVertexAttribArray(1);
        m_openGL33CoreFunctions->glDisableVertexAttribArray(0);
        m_vertexArray.release();

        m_refreshBuffers = false;
    } else {
        m_openGLFunctions->glVertexAttribPointer(static_cast<GLuint>(m_positionAttribute), 2, GL_FLOAT, GL_FALSE,
                                                 LINE_VERTEX_SIZE * sizeof(GLfloat),
                                                 static_cast<const void*>(m_vertices.data()));
        m_openGLFunctions->glVertexAttribPointer(static_cast<GLuint>(m_colorUniform), 4, GL_FLOAT, GL_FALSE,
                                                 LINE_VERTEX_SIZE * sizeof(GLfloat),
                                                 static_cast<const void*>(&m_vertices[2]));

        m_openGLFunctions->glEnableVertexAttribArray(0);
        m_openGLFunctions->glEnableVertexAttribArray(1);
        m_openGLFunctions->glDrawElements(GL_TRIANGLE_STRIP, indicesCount, GL_UNSIGNED_INT, m_indices.data());
        m_openGLFunctions->glDisableVertexAttribArray(1);
        m_openGLFunctions->glDisableVertexAttribArray(0);
    }
}
