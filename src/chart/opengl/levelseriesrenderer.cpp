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
#include "levelseriesrenderer.h"
#include "common/notifier.h"
#include "measurement.h"
#include <cmath>

namespace Chart {

LevelSeriesRenderer::LevelSeriesRenderer(): XYSeriesRenderer(false, false), m_clock(), m_history(0)
{
    m_clock.start();
    m_nextSampleMs = m_clock.elapsed();
}

qint64 LevelSeriesRenderer::sampleIntervalMs() const
{
    return m_type == LevelPlot::Type::Leq ? 1000 : Measurement::TIMER_INTERVAL;
}

qint64 LevelSeriesRenderer::currentTimeMs() const
{
    const qint64 now = m_clock.elapsed();
    const qint64 paused = m_pauseStartMs > 0 ? now - m_pauseStartMs : 0;
    return now - m_shiftMs - paused;
}

void LevelSeriesRenderer::resetHistory()
{
    m_history.clear();
    m_leq.reset();
    m_shiftMs = 0;
    m_pauseStartMs = 0;
    m_nextSampleMs = currentTimeMs();
}

void LevelSeriesRenderer::init()
{

    if (m_openGL33CoreFunctions) {
        m_program.addShaderFromSourceFile(QOpenGLShader::Vertex, ":/pos.vert");
        m_program.addShaderFromSourceFile(QOpenGLShader::Geometry, ":/line.geom");
        m_program.addShaderFromSourceFile(QOpenGLShader::Fragment, ":/color.frag");
    } else {
        m_program.addShaderFromSourceFile(QOpenGLShader::Vertex, ":/opengl2/point.vert");
        m_program.addShaderFromSourceFile(QOpenGLShader::Fragment, ":/opengl2/color.frag");
    }
    if (!m_program.link()) {
        emit Notifier::getInstance()->newMessage("LevelSeriesRenderer", m_program.log());
    }

    if (m_openGL33CoreFunctions) {
        m_colorUniform  = m_program.uniformLocation("m_color");
        m_matrixUniform = m_program.uniformLocation("matrix");
        m_widthUniform  = m_program.uniformLocation("width");
        m_screenUniform = m_program.uniformLocation("screen");
    } else {
        m_positionAttribute = m_program.attributeLocation("position");
        m_colorUniform  = m_program.attributeLocation("color");
        m_matrixUniform = m_program.uniformLocation("matrix");
    }
}


void LevelSeriesRenderer::synchronize(QQuickFramebufferObject *item)
{
    XYSeriesRenderer::synchronize(item);
    if (!m_source)
        return;

    if (auto *plot = dynamic_cast<LevelPlot *>(m_item ? m_item->parent() : nullptr)) {
        const auto response = m_source->property("levelResponse").toInt();

        if (
            m_curve != plot->curve() ||
            m_time != plot->time() ||
            m_mode != plot->mode() ||
            m_type != plot->type() ||
            m_timeName != plot->timeName() ||
            m_response != response
        ) {

            m_curve = plot->curve();
            m_time = plot->time();
            m_mode = plot->mode();
            m_type = plot->type();
            m_timeName = plot->timeName();
            m_response = response;

            if (m_type == LevelPlot::Type::Leq) {
                m_leq.setTime(m_timeName);
            }
            resetHistory();
        }
        if (m_pause != plot->pause()) {
            if (plot->pause()) {
                m_pauseStartMs = m_clock.elapsed();
            } else if (m_pauseStartMs > 0) {
                m_shiftMs += m_clock.elapsed() - m_pauseStartMs;
                m_pauseStartMs = 0;
            }
        }
        m_pause = plot->pause();
        if (!m_source->active()) {
            resetHistory();
        }
        // Live source getters take their own data lock, unlike the render callback.
        if (m_type == LevelPlot::Leq && m_response == Meter::Exponential)
            m_sampleLeq = m_source->currentLeq(m_curve, m_timeName, m_leq).db;
    }
}

void LevelSeriesRenderer::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(m_xMin, m_xMax, m_yMax, m_yMin, -1, 1);
}

void LevelSeriesRenderer::renderSeries()
{
    if (!m_source->active()) {
        resetHistory();
        return;
    }

    if (!m_pause) {
        const qint64 interval = sampleIntervalMs();
        const qint64 now = currentTimeMs();
        if (now >= m_nextSampleMs) {
            // A long stall (window still opening, hidden window) means the history no
            // longer describes a continuous trace; start over instead of bridging it.
            if (!m_history.empty() && (now - m_history.back().timeMs) > interval * 3) {
                m_history.clear();
                m_leq.reset();
            }
            // Keep the sample grid phase-locked instead of restarting the clock, so the
            // spacing stays uniform even when a frame arrives late.
            m_nextSampleMs += interval;
            if (m_nextSampleMs <= now) {
                m_nextSampleMs = now + interval;
            }
            switch (m_type) {
            case LevelPlot::Type::RMS: {
                auto level = m_source->level(m_curve, m_time);
                if (m_mode == LevelPlot::SPL) {
                    level += LevelPlot::SPL_OFFSET + m_source->splCorrection(m_curve);
                }
                m_history.push_back( {now, level});
                break;
            }
            case LevelPlot::Type::Leq: {
                if (m_response != Meter::Exponential)
                    m_leq.addOneSecondValue(m_source->level(m_curve, Meter::Time::Fast));
                const float level = (m_response == Meter::Exponential ? m_sampleLeq :
                    m_source->currentLeq(m_curve, m_timeName, m_leq).db) + LevelPlot::SPL_OFFSET +
                    m_source->splCorrection(m_curve);
                m_history.push_back( {now, level});
                break;
            }
            }
        }
    }

    if (m_history.size() > MAX_HISTORY_SIZE) {
        m_history.pop_front();
    }

    unsigned int maxBufferSize =
        MAX_HISTORY_SIZE * (m_openGL33CoreFunctions ? 4 : VERTEX_PER_SEGMENT * LINE_VERTEX_SIZE),
        verticiesCount = 0;

    if (m_vertices.size() != maxBufferSize) {
        m_vertices.resize(maxBufferSize);
        m_refreshBuffers = true;
    }

    // Anchor the trace to the live clock so it scrolls every frame instead of jumping
    // once per sample.
    const float now = static_cast<float>(currentTimeMs()) / 1000.f;
    // A stalled render loop (e.g. while the window is still opening) leaves a gap in the
    // history. Never bridge it with a straight line: that would show data never measured.
    const float maxGap = static_cast<float>(sampleIntervalMs()) * 3.f / 1000.f;
    float level = 0;
    unsigned int j = 0;
    struct renderPoint {
        float time;
        float value;
    };
    renderPoint lastPoint = {NAN, NAN};

    for (auto point = m_history.crbegin(); point != m_history.crend(); ++point) {
        const float time = static_cast<float>(point->timeMs) / 1000.f - now;
        level = point->value;

        if (m_openGL33CoreFunctions) {
            if (std::isfinite(lastPoint.time) && (lastPoint.time - time) > maxGap &&
                j + 4 <= m_vertices.size()) {
                // Break the strip instead of bridging a gap with a straight line.
                m_vertices[j] = time;
                m_vertices[j + 1] = NAN;
                verticiesCount += 1;
                j += 2;
            }
            if (j + 2 > m_vertices.size()) {
                break;
            }
            m_vertices[j] = time;
            m_vertices[j + 1] = level;
            verticiesCount += 1;
            j += 2;
            lastPoint.time = time;
            lastPoint.value = level;
        } else {
            if (std::isfinite(lastPoint.time) && std::isfinite(level) && std::isfinite(lastPoint.value) &&
                (lastPoint.time - time) <= maxGap) {
                addLineSegment(j, verticiesCount,
                               lastPoint.time, lastPoint.value,
                               time, level,
                               1, 1);
            }
            lastPoint.time = time;
            lastPoint.value = level;
        }
    }

    m_program.setUniformValue(m_matrixUniform, m_matrix);
    m_program.setUniformValue(m_screenUniform, m_width, m_height);
    m_program.setUniformValue(m_widthUniform, m_weight * m_retinaScale);

    if (m_openGL33CoreFunctions) {
        if (m_refreshBuffers) {
            m_openGL33CoreFunctions->glGenBuffers(1, &m_vertexBufferId);
            m_openGL33CoreFunctions->glGenVertexArrays(1, &m_vertexArrayId);
        }
        m_openGL33CoreFunctions->glBindVertexArray(m_vertexArrayId);
        m_openGL33CoreFunctions->glBindBuffer(GL_ARRAY_BUFFER, m_vertexBufferId);
        if (m_refreshBuffers) {
            m_openGL33CoreFunctions->glBufferData(GL_ARRAY_BUFFER, sizeof(GLfloat) * maxBufferSize, nullptr, GL_DYNAMIC_DRAW);
            m_openGL33CoreFunctions->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(GLfloat),
                                                           reinterpret_cast<const void *>(0));
        }
        m_openGL33CoreFunctions->glBufferSubData(GL_ARRAY_BUFFER, 0, 2 * sizeof(GLfloat) * verticiesCount, m_vertices.data());

        m_openGL33CoreFunctions->glEnableVertexAttribArray(0);
        unsigned int start = 0;
        for (unsigned int i = 0; i <= verticiesCount; ++i) {
            if (i == verticiesCount || !std::isfinite(m_vertices[2 * i + 1])) {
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

} // namespace chart
