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
#include "levelseriesnode.h"
#include "inputsource.h"
#include <cmath>
#include <Metal/Metal.h>

namespace Chart {

#define id_cast(T, t) static_cast<id<T>>(t)

LevelSeriesNode::LevelSeriesNode(QQuickItem *item): XYSeriesNode(item),
    m_clock(), m_history(0)
{
    m_clock.start();
    m_nextSampleMs = m_clock.elapsed();
}

qint64 LevelSeriesNode::sampleIntervalMs() const
{
    return m_type == LevelPlot::Type::Leq ? 1000 : InputSource::TIMER_INTERVAL;
}

qint64 LevelSeriesNode::currentTimeMs() const
{
    const qint64 now = m_clock.elapsed();
    const qint64 paused = m_pauseStartMs > 0 ? now - m_pauseStartMs : 0;
    return now - m_shiftMs - paused;
}

void LevelSeriesNode::resetHistory()
{
    m_history.clear();
    m_leq.reset();
    m_shiftMs = 0;
    m_pauseStartMs = 0;
    m_nextSampleMs = currentTimeMs();
}

LevelSeriesNode::~LevelSeriesNode()
{
    [id_cast(MTLRenderPipelineState, m_pipeline) release];
}

void LevelSeriesNode::initRender()
{
    m_pipeline = initLine("lineVertex");
}

void LevelSeriesNode::synchronizeSeries()
{
    synchronizeMatrix();
    if (auto *levelPlot = dynamic_cast<LevelPlot *>(plot())) {
        const auto response = m_source->property("levelResponse").toInt();

        if (
            m_curve    != levelPlot->curve() ||
            m_time     != levelPlot->time() ||
            m_mode     != levelPlot->mode() ||
            m_type     != levelPlot->type() ||
            m_timeName != levelPlot->timeName() ||
            m_response != response
        ) {

            m_curve = levelPlot->curve();
            m_time = levelPlot->time();
            m_mode = levelPlot->mode();
            m_type = levelPlot->type();
            m_timeName = levelPlot->timeName();
            m_response = response;

            if (m_type == LevelPlot::Type::Leq) {
                m_leq.setTime(m_timeName);
            }
            resetHistory();
        }
        if (m_pause != levelPlot->pause()) {
            if (levelPlot->pause()) {
                m_pauseStartMs = m_clock.elapsed();
            } else if (m_pauseStartMs > 0) {
                m_shiftMs += m_clock.elapsed() - m_pauseStartMs;
                m_pauseStartMs = 0;
            }
        }
        m_pause = levelPlot->pause();
        if (!m_source->active()) {
            resetHistory();
        }
        // Live source getters take their own data lock, unlike the render callback.
        if (m_type == LevelPlot::Leq && m_response == Meter::Exponential)
            m_sampleLeq = m_source->currentLeq(m_curve, m_timeName, m_leq).db;
    }
}

void LevelSeriesNode::renderSeries()
{
    if (!m_source->active()) {
        resetHistory();
        clearRender();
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

    unsigned int maxBufferSize = MAX_HISTORY_SIZE * VERTEX_PER_SEGMENT * LINE_VERTEX_SIZE, verticiesCount = 0;
    float *vertex_ptr = vertexBuffer(maxBufferSize);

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

        if (std::isfinite(lastPoint.time) && std::isfinite(level) && std::isfinite(lastPoint.value) &&
            (lastPoint.time - time) <= maxGap) {
            addLineSegment(vertex_ptr, j, verticiesCount,
                           lastPoint.time, lastPoint.value,
                           time, level,
                           1, 1);
        }
        lastPoint.time = time;
        lastPoint.value = level;
    }

    encodeLine(m_pipeline, verticiesCount);
}

void LevelSeriesNode::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(m_xMin, m_xMax, m_yMin, m_yMax, -1, 1);
}

} // namespace chart
