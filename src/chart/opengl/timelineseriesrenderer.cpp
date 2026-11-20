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
#include "timelineseriesrenderer.h"
#include "common/notifier.h"

#include <cmath>

namespace Chart {

TimelineSeriesRenderer::TimelineSeriesRenderer() : XYSeriesRenderer(false, false)
{
}

void TimelineSeriesRenderer::init()
{
    if (m_openGL33CoreFunctions) {
        m_program.addShaderFromSourceFile(QOpenGLShader::Vertex, ":/pos.vert");
        m_program.addShaderFromSourceFile(QOpenGLShader::Geometry, ":/line.geom");
        m_program.addShaderFromSourceFile(QOpenGLShader::Fragment, ":/color.frag");
    } else {
        m_program.addShaderFromSourceFile(QOpenGLShader::Vertex, ":/opengl2/point.vert");
        m_program.addShaderFromSourceFile(QOpenGLShader::Fragment, ":/opengl2/color.frag");
    }
    if (!m_program.link())
        emit Notifier::getInstance()->newMessage("TimelineSeriesRenderer", m_program.log());

    if (m_openGL33CoreFunctions) {
        m_colorUniform = m_program.uniformLocation("m_color");
        m_matrixUniform = m_program.uniformLocation("matrix");
        m_widthUniform = m_program.uniformLocation("width");
        m_screenUniform = m_program.uniformLocation("screen");
    } else {
        m_positionAttribute = m_program.attributeLocation("position");
        m_colorUniform = m_program.attributeLocation("color");
        m_matrixUniform = m_program.uniformLocation("matrix");
    }
}

void TimelineSeriesRenderer::synchronize(QQuickFramebufferObject *item)
{
    XYSeriesRenderer::synchronize(item);
    if (auto *plot = dynamic_cast<TimelinePlot *>(m_item ? m_item->parent() : nullptr)) {
        m_correctionADb = plot->correctionADb();
        m_correctionCDb = plot->correctionCDb();
        m_points = plot->timelinePoints(m_source.get());
    }
}

void TimelineSeriesRenderer::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(m_xMin, m_xMax, m_yMax, m_yMin, -1, 1);
}

void TimelineSeriesRenderer::renderSeries()
{
    if (m_points.isEmpty())
        return;

    // Two traces; a strip vertex is two floats, an OpenGL 2 segment twelve.
    const auto maxSegments = static_cast<unsigned int>(m_points.size()) * 2 + 1;
    unsigned int maxBufferSize =
        maxSegments * (m_openGL33CoreFunctions ? 4 : VERTEX_PER_SEGMENT * LINE_VERTEX_SIZE);
    unsigned int verticiesCount = 0;

    if (m_vertices.size() != maxBufferSize) {
        m_vertices.resize(maxBufferSize);
        m_refreshBuffers = true;
    }

    unsigned int j = 0;
    const auto appendBreak = [&]() {
        if (m_openGL33CoreFunctions && j + 2 <= m_vertices.size()) {
            m_vertices[j] = NAN;
            m_vertices[j + 1] = NAN;
            verticiesCount += 1;
            j += 2;
        }
    };
    const auto drawTrace = [&](bool useA) {
        const float alpha = useA ? 1.f : TimelinePlot::cTraceOpacity;
        bool havePrevious = false;
        float previousX = 0;
        float previousY = 0;
        for (const auto &point : m_points) {
            const bool available = useA ? point.aAvailable : point.cAvailable;
            if (!available || point.gapBefore) {
                appendBreak();
                havePrevious = false;
            }
            if (!available)
                continue;
            const double value = useA ? point.aDb + m_correctionADb :
                                        point.cDb + m_correctionCDb;
            if (!std::isfinite(value)) {
                appendBreak();
                havePrevious = false;
                continue;
            }
            const auto x = static_cast<float>((point.startSeconds + point.endSeconds) / 2);
            const auto y = static_cast<float>(value);
            if (m_openGL33CoreFunctions) {
                if (j + 2 > m_vertices.size())
                    return;
                m_vertices[j] = x;
                m_vertices[j + 1] = y;
                verticiesCount += 1;
                j += 2;
            } else {
                if (havePrevious)
                    addLineSegment(j, verticiesCount, previousX, previousY, x, y, alpha, alpha);
            }
            previousX = x;
            previousY = y;
            havePrevious = true;
        }
    };
    drawTrace(true);
    appendBreak();
    const unsigned int cStart = verticiesCount;
    drawTrace(false);

    m_program.setUniformValue(m_matrixUniform, m_matrix);
    if (m_openGL33CoreFunctions) {
        m_program.setUniformValue(m_screenUniform, m_width, m_height);
        m_program.setUniformValue(m_widthUniform, m_weight * m_retinaScale);

        if (m_refreshBuffers) {
            m_openGL33CoreFunctions->glGenBuffers(1, &m_vertexBufferId);
            m_openGL33CoreFunctions->glGenVertexArrays(1, &m_vertexArrayId);
        }
        m_openGL33CoreFunctions->glBindVertexArray(m_vertexArrayId);
        m_openGL33CoreFunctions->glBindBuffer(GL_ARRAY_BUFFER, m_vertexBufferId);
        if (m_refreshBuffers) {
            m_openGL33CoreFunctions->glBufferData(GL_ARRAY_BUFFER, sizeof(GLfloat) * maxBufferSize,
                                                  nullptr, GL_DYNAMIC_DRAW);
            m_openGL33CoreFunctions->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(GLfloat),
                                                           reinterpret_cast<const void *>(0));
        }
        m_openGL33CoreFunctions->glBufferSubData(GL_ARRAY_BUFFER, 0, 2 * sizeof(GLfloat) * verticiesCount,
                                                 m_vertices.data());
        m_openGL33CoreFunctions->glEnableVertexAttribArray(0);
        const auto color = m_source->color();
        const auto setAlpha = [&](float alpha) {
            m_program.setUniformValue(m_colorUniform, static_cast<GLfloat>(color.redF()),
                                      static_cast<GLfloat>(color.greenF()),
                                      static_cast<GLfloat>(color.blueF()),
                                      static_cast<GLfloat>(color.alphaF()) * alpha);
        };
        setAlpha(1.f);
        bool cTrace = false;
        unsigned int start = 0;
        for (unsigned int i = 0; i <= verticiesCount; ++i) {
            if (i == verticiesCount || !std::isfinite(m_vertices[2 * i + 1])) {
                if (!cTrace && start >= cStart) {
                    setAlpha(TimelinePlot::cTraceOpacity);
                    cTrace = true;
                }
                if (i > start + 1)
                    m_openGL33CoreFunctions->glDrawArrays(GL_LINE_STRIP, start, i - start);
                start = i + 1;
            }
        }
        m_openGL33CoreFunctions->glDisableVertexAttribArray(0);
        m_refreshBuffers = false;
    } else {
        drawOpenGL2(verticiesCount);
    }
}

} // namespace Chart
