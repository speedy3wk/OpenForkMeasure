#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace audio
{

// Layout of one non-interleaved ASIO channel buffer. Kept free of ASIO SDK types
// so the conversion can be tested on every platform.
struct AsioSampleFormat {
    enum Kind : std::uint8_t { Unsupported, Integer, Float };

    Kind kind = Unsupported;
    std::uint8_t bytes = 0;
    // Integer samples occupy the low validBits of their container (ASIOSTInt32LSB16 etc.).
    std::uint8_t validBits = 0;
    bool bigEndian = false;

    bool supported() const { return kind != Unsupported; }
};

// Values of the ASIO SDK ASIOSampleType enumeration; asioplugin.cpp asserts them against asio.h.
inline AsioSampleFormat asioSampleFormat(long type)
{
    using F = AsioSampleFormat;
    switch (type) {
    case 0:
        return {F::Integer, 2, 16, true}; // ASIOSTInt16MSB
    case 1:
        return {F::Integer, 3, 24, true}; // ASIOSTInt24MSB
    case 2:
        return {F::Integer, 4, 32, true}; // ASIOSTInt32MSB
    case 3:
        return {F::Float, 4, 32, true}; // ASIOSTFloat32MSB
    case 4:
        return {F::Float, 8, 64, true}; // ASIOSTFloat64MSB
    case 8:
        return {F::Integer, 4, 16, true}; // ASIOSTInt32MSB16
    case 9:
        return {F::Integer, 4, 18, true}; // ASIOSTInt32MSB18
    case 10:
        return {F::Integer, 4, 20, true}; // ASIOSTInt32MSB20
    case 11:
        return {F::Integer, 4, 24, true}; // ASIOSTInt32MSB24
    case 16:
        return {F::Integer, 2, 16, false}; // ASIOSTInt16LSB
    case 17:
        return {F::Integer, 3, 24, false}; // ASIOSTInt24LSB
    case 18:
        return {F::Integer, 4, 32, false}; // ASIOSTInt32LSB
    case 19:
        return {F::Float, 4, 32, false}; // ASIOSTFloat32LSB
    case 20:
        return {F::Float, 8, 64, false}; // ASIOSTFloat64LSB
    case 24:
        return {F::Integer, 4, 16, false}; // ASIOSTInt32LSB16
    case 25:
        return {F::Integer, 4, 18, false}; // ASIOSTInt32LSB18
    case 26:
        return {F::Integer, 4, 20, false}; // ASIOSTInt32LSB20
    case 27:
        return {F::Integer, 4, 24, false}; // ASIOSTInt32LSB24
    default:
        return {}; // DSD and unknown types
    }
}

namespace detail
{

inline std::uint64_t loadAsioBytes(const unsigned char* data, unsigned int bytes, bool bigEndian)
{
    std::uint64_t value = 0;
    for (unsigned int i = 0; i < bytes; ++i)
        value |= std::uint64_t(data[i]) << (8 * (bigEndian ? bytes - 1 - i : i));
    return value;
}

inline void storeAsioBytes(unsigned char* data, std::uint64_t value, unsigned int bytes, bool bigEndian)
{
    for (unsigned int i = 0; i < bytes; ++i)
        data[i] = static_cast<unsigned char>(value >> (8 * (bigEndian ? bytes - 1 - i : i)));
}

} // namespace detail

// Converts one ASIO channel buffer to Float32, writing every `stride`-th destination sample.
inline void readAsioChannel(const void* source, const AsioSampleFormat& format, std::size_t frames, float* destination,
                            std::size_t stride)
{
    const auto* bytes = static_cast<const unsigned char*>(source);
    for (std::size_t frame = 0; frame < frames; ++frame, bytes += format.bytes) {
        const auto raw = detail::loadAsioBytes(bytes, format.bytes, format.bigEndian);
        float value = 0.f;
        if (format.kind == AsioSampleFormat::Float) {
            if (format.bytes == sizeof(float)) {
                const auto bits = static_cast<std::uint32_t>(raw);
                std::memcpy(&value, &bits, sizeof(value));
            } else {
                double wide = 0;
                std::memcpy(&wide, &raw, sizeof(wide));
                value = static_cast<float>(wide);
            }
        } else if (format.kind == AsioSampleFormat::Integer) {
            const unsigned int bits = format.validBits;
            const std::uint64_t sign = std::uint64_t(1) << (bits - 1);
            const std::uint64_t mask = (sign << 1) - 1;
            // Sign-extend from the valid bits, whether or not the driver extended the container.
            const auto sample = static_cast<std::int64_t>(((raw & mask) ^ sign)) - static_cast<std::int64_t>(sign);
            value = static_cast<float>(static_cast<double>(sample) / static_cast<double>(sign));
        }
        destination[frame * stride] = value;
    }
}

// Converts Float32 samples (every `stride`-th source sample) into one ASIO channel buffer.
// Integer output is rounded, clipped to full scale and sign-extended into its container.
inline void writeAsioChannel(void* destination, const AsioSampleFormat& format, std::size_t frames, const float* source,
                             std::size_t stride)
{
    auto* bytes = static_cast<unsigned char*>(destination);
    for (std::size_t frame = 0; frame < frames; ++frame, bytes += format.bytes) {
        const float value = source[frame * stride];
        std::uint64_t raw = 0;
        if (format.kind == AsioSampleFormat::Float) {
            if (format.bytes == sizeof(float)) {
                std::uint32_t bits = 0;
                std::memcpy(&bits, &value, sizeof(bits));
                raw = bits;
            } else {
                const double wide = value;
                std::memcpy(&raw, &wide, sizeof(raw));
            }
        } else if (format.kind == AsioSampleFormat::Integer) {
            const double scale = static_cast<double>(std::uint64_t(1) << (format.validBits - 1));
            double scaled = std::isfinite(value) ? std::round(double(value) * scale) : 0.0;
            if (scaled > scale - 1)
                scaled = scale - 1;
            if (scaled < -scale)
                scaled = -scale;
            raw = static_cast<std::uint64_t>(static_cast<std::int64_t>(scaled));
        }
        detail::storeAsioBytes(bytes, raw, format.bytes, format.bigEndian);
    }
}

} // namespace audio
