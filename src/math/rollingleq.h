#ifndef MATH_ROLLINGLEQ_H
#define MATH_ROLLINGLEQ_H

#include <QtGlobal>
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <vector>

namespace math
{

// Rolling equivalent levels over whole closed intervals, shared by the recording
// archive (profile levels) and the event recorder (sliding triggers). One history
// of intervals serves every window; each window keeps the whole intervals that
// cover its length. A window is "exact" when those intervals cover no more than
// its length and "enclosing" when the oldest interval sticks out of it. The
// full-window maximum comes from exact windows when there are any.
class RollingLeqSet
{
public:
    struct Request {
        quint32 seconds;
        bool c;
    };

    struct Window {
        quint32 seconds = 0;
        bool c = false;
        quint64 samples = 0;
        quint64 bad = 0;
        long double energy = 0;
        long double compensation = 0;
        // Mean squares in squared full-scale units; NaN until a window qualifies.
        double maximumObserved = std::numeric_limits<double>::quiet_NaN();
        double maximumFull = std::numeric_limits<double>::quiet_NaN();
        bool maximumFullExact = false;
        // UTC span of the intervals of the window that raised the maximum; 0 without timing.
        qint64 maximumObservedStartUtcMs = 0;
        qint64 maximumObservedEndUtcMs = 0;
        qint64 maximumFullStartUtcMs = 0;
        qint64 maximumFullEndUtcMs = 0;
        bool full = false;
        bool exact = true;
        // Position of the oldest interval of the window in the shared history.
        quint64 head = 0;

        // Mean square of the window; NaN without samples.
        double meanSquare() const
        {
            return samples ? static_cast<double>((energy + compensation) / samples)
                           : std::numeric_limits<double>::quiet_NaN();
        }
        // The window holds no invalid or uncertain interval.
        bool valid() const { return samples != 0 && bad == 0; }
        // A full window of valid intervals without gaps.
        bool currentFull() const { return valid() && full; }
    };

    RollingLeqSet(quint32 sampleRate, const std::vector<Request>& requests) : m_sampleRate(sampleRate)
    {
        for (const auto& request : requests) {
            Window window;
            window.seconds = request.seconds;
            window.c = request.c;
            m_windows.push_back(window);
        }
    }

    // One closed interval; bad marks invalid samples or uncertain timing of the weighting. utcStartMs is
    // the interval's UTC start and only labels the windows that hold a maximum.
    void add(quint64 firstSample, quint64 sampleCount, double energyA, double energyC, bool badA, bool badC,
             qint64 utcStartMs = 0)
    {
        m_history.push_back({firstSample, sampleCount, energyA, energyC, badA, badC, utcStartMs});
        const quint64 end = firstSample + sampleCount;
        const quint64 newest = m_base + m_history.size() - 1;
        quint64 oldest = newest;
        for (auto& window : m_windows) {
            const auto& entry = m_history.back();
            const double energy = window.c ? entry.energyC : entry.energyA;
            const bool bad = window.c ? entry.badC : entry.badA;
            if (window.samples == 0)
                window.head = newest;
            add(window, energy);
            window.samples += sampleCount;
            window.bad += bad;
            const quint64 length = quint64(m_sampleRate) * window.seconds;
            const quint64 boundary = end > length ? end - length : 0;
            while (window.head < newest) {
                const auto& front = m_history[window.head - m_base];
                if (front.first + front.count > boundary)
                    break;
                add(window, -(window.c ? front.energyC : front.energyA));
                window.samples -= front.count;
                window.bad -= (window.c ? front.badC : front.badA);
                ++window.head;
            }
            const auto first = m_history[window.head - m_base].first;
            window.full = end - first >= length && window.samples == end - first;
            window.exact = end - first <= length;
            if (!window.bad) {
                const auto value = window.meanSquare();
                if (!std::isnan(value)) {
                    const auto startUtc = m_history[window.head - m_base].utcStartMs;
                    const auto endUtc = utcStartMs > 0 ? utcStartMs + static_cast<qint64>(std::llround(
                                                                          double(sampleCount) * 1000.0 / m_sampleRate))
                                                       : 0;
                    const bool timed = startUtc > 0 && endUtc > 0;
                    if (std::isnan(window.maximumObserved) || value > window.maximumObserved) {
                        window.maximumObserved = value;
                        window.maximumObservedStartUtcMs = timed ? startUtc : 0;
                        window.maximumObservedEndUtcMs = timed ? endUtc : 0;
                    }
                    // An exact window is the defined window and always replaces an enclosing maximum.
                    if (window.full && (std::isnan(window.maximumFull) || (window.exact && !window.maximumFullExact) ||
                                        (window.exact == window.maximumFullExact && value > window.maximumFull))) {
                        window.maximumFull = value;
                        window.maximumFullExact = window.exact;
                        window.maximumFullStartUtcMs = timed ? startUtc : 0;
                        window.maximumFullEndUtcMs = timed ? endUtc : 0;
                    }
                }
            }
            oldest = std::min(oldest, window.head);
        }
        while (m_base < oldest) {
            m_history.pop_front();
            ++m_base;
        }
    }

    const std::vector<Window>& windows() const { return m_windows; }

    // The window of the given length and weighting, or nullptr when it was not requested.
    const Window* find(quint32 seconds, bool c) const
    {
        for (const auto& window : m_windows)
            if (window.seconds == seconds && window.c == c)
                return &window;
        return nullptr;
    }

private:
    struct Entry {
        quint64 first;
        quint64 count;
        double energyA;
        double energyC;
        bool badA;
        bool badC;
        qint64 utcStartMs;
    };

    // Kahan-Babuska compensated sum of the window energy.
    static void add(Window& window, long double value)
    {
        const auto sum = window.energy + value;
        window.compensation +=
            std::abs(window.energy) >= std::abs(value) ? (window.energy - sum) + value : (value - sum) + window.energy;
        window.energy = sum;
    }

    quint32 m_sampleRate;
    std::vector<Window> m_windows;
    std::deque<Entry> m_history;
    // Position of m_history.front() since the start.
    quint64 m_base = 0;
};

} // namespace math

#endif // MATH_ROLLINGLEQ_H
