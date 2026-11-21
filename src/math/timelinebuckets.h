#ifndef MATH_TIMELINEBUCKETS_H
#define MATH_TIMELINEBUCKETS_H

#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <limits>

namespace soundlevel {

//! Display buckets of a timeline, shared by the live observation and the
//! recording archive so both show the same measurement at the same resolution.
//!
//! A bucket is anchored at a fixed origin and has a fixed width, so a bucket
//! never moves once it has been drawn: index = floor((sample - origin) / width).
//! Only the width derivation differs between the two producers, because the
//! archive shows a fixed range while the live observation keeps growing.
struct TimelineBuckets
{
    //! Sample position of the first bucket's start.
    long double origin = 0;
    //! Width of one bucket in samples; at least one.
    long double width = 1;
    //! Number of buckets; the last one also holds everything beyond it.
    int count = 1;

    //! Bucket holding the given sample position, clamped to the bucket count.
    int index(long double sample) const
    {
        if (!(width > 0) || count < 1)
            return 0;
        const auto raw = std::floor((sample - origin) / width);
        if (!(raw > 0))
            return 0;
        return raw >= count - 1 ? count - 1 : int(raw);
    }

    //! First sample position of a bucket.
    long double startOf(int bucket) const
    {
        return origin + width * std::clamp(bucket, 0, count - 1);
    }

    //! End of a bucket, exclusive; the last bucket is open ended, so callers
    //! clamp it to the range they read.
    long double endOf(int bucket) const
    {
        return bucket >= count - 1 ? std::numeric_limits<long double>::infinity() : startOf(bucket + 1);
    }

    //! Buckets of a fixed sample range, as the recording archive shows it.
    static TimelineBuckets forRange(long double from, long double to, int maxBuckets)
    {
        TimelineBuckets result;
        result.origin = from;
        result.count = std::max(1, maxBuckets);
        result.width = std::max(1.0L, std::ceil((to - from) / result.count));
        return result;
    }

    //! Buckets that only grow by powers of two, as the live observation needs
    //! them: a longer observation merges neighbouring buckets instead of moving
    //! the ones already drawn.
    static TimelineBuckets forLive(quint64 samplesPerSecond, quint64 intervals, int maxBuckets)
    {
        TimelineBuckets result;
        result.count = std::max(1, maxBuckets);
        quint64 stride = 1;
        while (intervals > quint64(result.count) * stride)
            stride *= 2;
        result.width = static_cast<long double>(stride * std::max<quint64>(1, samplesPerSecond));
        return result;
    }
};

} // namespace soundlevel

#endif // MATH_TIMELINEBUCKETS_H
