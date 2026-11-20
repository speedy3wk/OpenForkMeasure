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

#include <algorithm>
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
        m_traces = plot->timelineTraces(m_source.get());
    }
}

void TimelineSeriesRenderer::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(m_xMin, m_xMax, m_yMax, m_yMin, -1, 1);
}

void TimelineSeriesRenderer::renderSeries()
{
    unsigned int points = 0;
    unsigned int segments = 0;
    for (const auto &trace : std::as_const(m_traces)) {
        for (const auto &run : trace.runs) {
            points += static_cast<unsigned int>(run.size()) + 1;
            segments += static_cast<unsigned int>(std::max<qsizetype>(run.size() - 1, 0));
        }
    }
    if (segments == 0)
        return;

    // A strip vertex is two floats with NaN breaks; an OpenGL 2 segment carries its color.
    const unsigned int maxBufferSize =
        m_openGL33CoreFunctions ? points * 2 : segments * VERTEX_PER_SEGMENT * LINE_VERTEX_SIZE;
    unsigned int verticiesCount = 0;
    if (m_vertices.size() != maxBufferSize) {
        m_vertices.resize(maxBufferSize);
        m_refreshBuffers = true;
    }

    struct Range {
        unsigned int start;
        unsigned int count;
        QColor color;
        float opacity;
    };
    QVector<Range> ranges;
    unsigned int j = 0;
    for (const auto &trace : std::as_const(m_traces)) {
        for (const auto &run : trace.runs) {
            if (m_openGL33CoreFunctions) {
                if (run.size() > 1)
                    ranges.append({verticiesCount, static_cast<unsigned int>(run.size()), trace.color,
                                   trace.opacity});
                for (const auto &point : run) {
                    m_vertices[j] = static_cast<float>(point.x());
                    m_vertices[j + 1] = static_cast<float>(point.y());
                    j += 2;
                    verticiesCount += 1;
                }
                m_vertices[j] = NAN;
                m_vertices[j + 1] = NAN;
                j += 2;
                verticiesCount += 1;
                continue;
            }
            for (qsizetype i = 1; i < run.size(); ++i) {
                addLineSegment(j, verticiesCount,
                               static_cast<float>(run[i - 1].x()), static_cast<float>(run[i - 1].y()),
                               static_cast<float>(run[i].x()), static_cast<float>(run[i].y()),
                               trace.opacity, trace.opacity);
                // addLineSegment takes the source color; each curve has its own.
                for (unsigned int k = j - VERTEX_PER_SEGMENT * LINE_VERTEX_SIZE; k < j; k += LINE_VERTEX_SIZE) {
                    m_vertices[k + 2] = static_cast<GLfloat>(trace.color.redF());
                    m_vertices[k + 3] = static_cast<GLfloat>(trace.color.greenF());
                    m_vertices[k + 4] = static_cast<GLfloat>(trace.color.blueF());
                }
            }
        }
    }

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
        for (const auto &range : std::as_const(ranges)) {
            m_program.setUniformValue(m_colorUniform, static_cast<GLfloat>(range.color.redF()),
                                      static_cast<GLfloat>(range.color.greenF()),
                                      static_cast<GLfloat>(range.color.blueF()),
                                      static_cast<GLfloat>(range.opacity));
            m_openGL33CoreFunctions->glDrawArrays(GL_LINE_STRIP, static_cast<GLint>(range.start),
                                                  static_cast<GLsizei>(range.count));
        }
        m_openGL33CoreFunctions->glDisableVertexAttribArray(0);
        m_refreshBuffers = false;
    } else {
        drawOpenGL2(verticiesCount);
    }
}

} // namespace Chart
