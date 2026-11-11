// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef CHART_SPECTROGRAMHISTORY_H
#define CHART_SPECTROGRAMHISTORY_H

#include <QtGlobal>
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <vector>

namespace Chart {

class SpectrogramHistory
{
public:
    struct Point {
        float frequency;
        float power;
    };
    using Data = std::vector<Point>;

    static constexpr std::size_t MAX_ROWS = 512;

    void clear()
    {
        m_rows.clear();
        m_time = 0;
        m_lastTimestamp = -1;
    }

    void setDuration(int seconds)
    {
        Q_ASSERT(seconds >= 1 && seconds <= 60);
        const qint64 duration = seconds * 1000;
        if (m_duration == duration)
            return;

        m_duration = duration;
        const auto intervals = static_cast<qint64>(MAX_ROWS - 2);
        m_interval = (duration + intervals - 1) / intervals;
        auto rows = std::move(m_rows);
        m_rows.clear();
        for (auto &row : rows)
            appendRow(std::move(row));
        prune();
    }

    void setActive(bool active, qint64 timestamp)
    {
        if (m_active != active) {
            m_active = active;
            m_lastTimestamp = timestamp;
        }
    }

    void append(Data data, qint64 timestamp)
    {
        if (!m_active || data.empty())
            return;

        if (!m_rows.empty()) {
            const auto &previous = m_rows.back().data;
            if (previous.size() != data.size() ||
                !std::equal(previous.begin(), previous.end(), data.begin(),
                            [](const Point &a, const Point &b) { return a.frequency == b.frequency; }))
                clear();
        }
        if (m_lastTimestamp >= 0)
            m_time += timestamp - m_lastTimestamp;
        m_lastTimestamp = timestamp;
        appendRow({m_time, 1, std::move(data)});
        prune();
    }

    std::size_t size() const { return m_rows.size(); }

    std::size_t vertexCount() const
    {
        return hasMesh() ? m_rows.size() * m_rows.front().data.size() : 0;
    }

    std::size_t indexCount() const
    {
        return hasMesh() ? (m_rows.size() - 1) * m_rows.front().data.size() * 2 +
                          (m_rows.size() - 2) * 2 : 0;
    }

    std::size_t vertexCapacity() const
    {
        return hasMesh() ? capacityRows() * m_rows.front().data.size() * 6 : 0;
    }

    std::size_t indexCapacity() const
    {
        return hasMesh() ? (capacityRows() - 1) * m_rows.front().data.size() * 2 +
                          (capacityRows() - 2) * 2 : 0;
    }

    void writeMesh(float *vertices, unsigned int *indices, int floor, int min, int mid, int max) const
    {
        Q_ASSERT(floor < min && min < mid && mid < max);
        if (!hasMesh())
            return;

        std::size_t vertex = 0;
        for (auto row = m_rows.crbegin(); row != m_rows.crend(); ++row) {
            const float age = static_cast<float>(m_time - row->time) / 1000.f;
            for (const auto &point : row->data) {
                const auto rgba = color(point.power, floor, min, mid, max);
                vertices[vertex++] = point.frequency;
                vertices[vertex++] = age;
                for (const auto component : rgba)
                    vertices[vertex++] = component;
            }
        }

        std::size_t index = 0;
        const auto columns = static_cast<unsigned int>(m_rows.front().data.size());
        for (unsigned int row = 0; row + 1 < m_rows.size(); ++row) {
            if (row) {
                indices[index++] = row * columns + columns - 1;
                indices[index++] = row * columns;
            }
            for (unsigned int column = 0; column < columns; ++column) {
                indices[index++] = row * columns + column;
                indices[index++] = (row + 1) * columns + column;
            }
        }
    }

private:
    struct Row {
        qint64 time;
        unsigned int samples;
        Data data;
    };

    bool hasMesh() const
    {
        return m_rows.size() > 1 && m_rows.front().data.size() > 1;
    }

    std::size_t capacityRows() const
    {
        std::size_t capacity = 2;
        while (capacity < m_rows.size())
            capacity *= 2;
        return capacity;
    }

    void appendRow(Row row)
    {
        if (!m_rows.empty() && m_rows.back().time / m_interval == row.time / m_interval) {
            auto &previous = m_rows.back();
            const auto samples = previous.samples + row.samples;
            const double weight = static_cast<double>(row.samples) / samples;
            // Average linear power before applying display thresholds.
            for (std::size_t i = 0; i < row.data.size(); ++i)
                previous.data[i].power += static_cast<float>(
                    (static_cast<double>(row.data[i].power) - previous.data[i].power) * weight);
            previous.samples = samples;
            previous.time = row.time;
        } else {
            m_rows.push_back(std::move(row));
        }
    }

    void prune()
    {
        const auto boundary = m_time - m_duration;
        // Keep the last real row before the boundary for clipping/interpolation.
        while (m_rows.size() > 1 && m_rows[1].time <= boundary)
            m_rows.pop_front();
        while (m_rows.size() > MAX_ROWS)
            m_rows.pop_front();
    }

    static std::array<float, 4> color(float power, int floor, int min, int mid, int max)
    {
        const float level = power > 0 && std::isfinite(power)
                            ? std::clamp(10.f * std::log10(power), float(floor), float(max)) : float(floor);
        constexpr std::array<float, 3> blue{33.f / 255, 150.f / 255, 243.f / 255};
        constexpr std::array<float, 3> green{139.f / 255, 195.f / 255, 74.f / 255};
        constexpr std::array<float, 3> red{244.f / 255, 67.f / 255, 54.f / 255};
        std::array<float, 4> result{blue[0], blue[1], blue[2], 1.f};
        if (level < min) {
            result[3] = (level - floor) / (min - floor);
        } else {
            const auto &first = level < mid ? blue : green;
            const auto &second = level < mid ? green : red;
            const float fraction = level < mid ? (level - min) / (mid - min) : (level - mid) / (max - mid);
            for (std::size_t i = 0; i < first.size(); ++i)
                result[i] = first[i] + fraction * (second[i] - first[i]);
        }
        return result;
    }

    std::deque<Row> m_rows;
    qint64 m_duration = 4000;
    qint64 m_interval = 8;
    qint64 m_time = 0;
    qint64 m_lastTimestamp = -1;
    bool m_active = true;
};

} // namespace Chart

#endif // CHART_SPECTROGRAMHISTORY_H
