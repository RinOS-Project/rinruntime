/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded WAV (RIFF WAVE) PCM decoding.  Only linear PCM
 * with 8-bit unsigned or 16-bit signed little-endian samples is decoded; other
 * formats are reported as unsupported.  Output lands in a caller-owned buffer
 * and the reader never allocates. */

#ifndef RINRUNTIME_MEDIA_PCM_HPP
#define RINRUNTIME_MEDIA_PCM_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class PcmResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Unsupported = -3,
    Capacity = -4,
    Missing = -5,
};

struct PcmFormat {
    std::uint16_t channels = 0u;
    std::uint32_t sampleRate = 0u;
    std::uint16_t bitsPerSample = 0u;
    std::uint32_t frameCount = 0u;
};

class WavPcmReader final {
public:
    /* Reads the fmt and data chunks.  Only PCM (format tag 1) with 8 or 16 bits
     * per sample and 1 or 2 channels is supported. */
    static PcmResult inspect(const std::uint8_t* bytes, std::size_t size,
                             PcmFormat* format,
                             const std::uint8_t** data,
                             std::size_t* dataSize) noexcept {
        if (bytes == nullptr || format == nullptr || data == nullptr ||
            dataSize == nullptr || size < 12u)
            return PcmResult::InvalidArgument;
        *format = PcmFormat{};
        *data = nullptr;
        *dataSize = 0u;
        if (!same(bytes, "RIFF") || !same(bytes + 8u, "WAVE"))
            return PcmResult::Malformed;
        const std::uint64_t riffSize = read32(bytes + 4u);
        if (riffSize < 4u || riffSize > size - 8u) return PcmResult::Malformed;
        const std::size_t end = 8u + static_cast<std::size_t>(riffSize);
        bool sawFormat = false;
        bool sawData = false;
        std::size_t offset = 12u;
        while (offset < end) {
            if (end - offset < 8u) return PcmResult::Malformed;
            const std::uint8_t* header = bytes + offset;
            const std::uint64_t chunkSize = read32(header + 4u);
            if (chunkSize > end - offset - 8u) return PcmResult::Malformed;
            const std::size_t payload = offset + 8u;
            const std::size_t length = static_cast<std::size_t>(chunkSize);
            if (same(header, "fmt ")) {
                if (length < 16u) return PcmResult::Malformed;
                const std::uint16_t tag = read16(bytes + payload);
                format->channels = read16(bytes + payload + 2u);
                format->sampleRate = read32(bytes + payload + 4u);
                format->bitsPerSample = read16(bytes + payload + 14u);
                if (tag != 1u) return PcmResult::Unsupported;
                if (format->channels < 1u || format->channels > 2u)
                    return PcmResult::Unsupported;
                if (format->bitsPerSample != 8u && format->bitsPerSample != 16u)
                    return PcmResult::Unsupported;
                if (format->sampleRate == 0u) return PcmResult::Malformed;
                sawFormat = true;
            } else if (same(header, "data")) {
                *data = bytes + payload;
                *dataSize = length;
                sawData = true;
            }
            offset = payload + length + (length & 1u);
        }
        if (!sawFormat || !sawData) return PcmResult::Missing;
        const std::size_t frameBytes =
            (std::size_t)format->channels * (format->bitsPerSample / 8u);
        if (*dataSize % frameBytes != 0u) return PcmResult::Malformed;
        format->frameCount =
            static_cast<std::uint32_t>(*dataSize / frameBytes);
        return PcmResult::Ok;
    }

    /* Decodes all samples to signed 16-bit, interleaved.  8-bit unsigned input
     * is re-centred and scaled to the 16-bit range. */
    static PcmResult decode(const std::uint8_t* bytes, std::size_t size,
                            std::int16_t* out, std::size_t capacity,
                            std::size_t* samplesWritten) noexcept {
        if (samplesWritten == nullptr || out == nullptr) return PcmResult::InvalidArgument;
        *samplesWritten = 0u;
        PcmFormat format;
        const std::uint8_t* data = nullptr;
        std::size_t dataSize = 0u;
        PcmResult r = inspect(bytes, size, &format, &data, &dataSize);
        if (r != PcmResult::Ok) return r;
        const std::size_t samples = dataSize / (format.bitsPerSample / 8u);
        if (samples > capacity) return PcmResult::Capacity;
        if (format.bitsPerSample == 8u) {
            for (std::size_t i = 0u; i < samples; ++i)
                out[i] = static_cast<std::int16_t>((static_cast<int>(data[i]) - 128) * 256);
        } else {
            for (std::size_t i = 0u; i < samples; ++i)
                out[i] = static_cast<std::int16_t>(
                    static_cast<std::uint16_t>(data[2u * i]) |
                    static_cast<std::uint16_t>(data[2u * i + 1u]) << 8);
        }
        *samplesWritten = samples;
        return PcmResult::Ok;
    }

private:
    static bool same(const std::uint8_t* p, const char* tag) noexcept {
        return p[0] == (std::uint8_t)tag[0] && p[1] == (std::uint8_t)tag[1] &&
               p[2] == (std::uint8_t)tag[2] && p[3] == (std::uint8_t)tag[3];
    }
    static std::uint32_t read32(const std::uint8_t* p) noexcept {
        return (std::uint32_t)p[0] | (std::uint32_t)p[1] << 8 |
               (std::uint32_t)p[2] << 16 | (std::uint32_t)p[3] << 24;
    }
    static std::uint16_t read16(const std::uint8_t* p) noexcept {
        return static_cast<std::uint16_t>(p[0] | p[1] << 8);
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_PCM_HPP