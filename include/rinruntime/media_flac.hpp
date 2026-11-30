/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded FLAC stream header inspection: the fLaC marker,
 * the metadata block chain, and the mandatory STREAMINFO block.  Block lengths
 * are validated against the input before use.  Audio frames are not decoded
 * here.  The inspector never allocates. */

#ifndef RINRUNTIME_MEDIA_FLAC_HPP
#define RINRUNTIME_MEDIA_FLAC_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class FlacResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Limit = -3,
    Missing = -4,
};

struct FlacStreamInfo {
    std::uint16_t minBlockSize = 0u;
    std::uint16_t maxBlockSize = 0u;
    std::uint32_t sampleRate = 0u;
    std::uint8_t channels = 0u;
    std::uint8_t bitsPerSample = 0u;
    std::uint64_t totalSamples = 0u;
    std::uint32_t blockCount = 0u;
};

class FlacInspector final {
public:
    static constexpr std::uint32_t kMaxBlocks = 256u;

    static FlacResult inspect(const std::uint8_t* bytes, std::size_t size,
                              FlacStreamInfo* info) noexcept {
        if (bytes == nullptr || info == nullptr || size < 4u)
            return FlacResult::InvalidArgument;
        *info = FlacStreamInfo{};
        if (bytes[0] != 'f' || bytes[1] != 'L' || bytes[2] != 'a' || bytes[3] != 'C')
            return FlacResult::Malformed;
        std::size_t offset = 4u;
        bool last = false;
        bool sawStreamInfo = false;
        while (!last) {
            if (info->blockCount >= kMaxBlocks) return FlacResult::Limit;
            if (size - offset < 4u) return FlacResult::Malformed;
            const std::uint8_t header = bytes[offset];
            last = (header & 0x80u) != 0u;
            const std::uint8_t type = header & 0x7Fu;
            const std::size_t length = (std::size_t)bytes[offset + 1u] << 16 |
                                       (std::size_t)bytes[offset + 2u] << 8 |
                                       (std::size_t)bytes[offset + 3u];
            offset += 4u;
            if (length > size - offset) return FlacResult::Malformed;
            if (type == 0u) {
                if (sawStreamInfo) return FlacResult::Malformed;
                if (length != 34u) return FlacResult::Malformed;
                parseStreamInfo(bytes + offset, info);
                sawStreamInfo = true;
            }
            info->blockCount += 1u;
            offset += length;
        }
        if (!sawStreamInfo) return FlacResult::Missing;
        if (info->sampleRate == 0u || info->channels == 0u ||
            info->bitsPerSample < 4u)
            return FlacResult::Malformed;
        return FlacResult::Ok;
    }

private:
    static void parseStreamInfo(const std::uint8_t* p, FlacStreamInfo* info) noexcept {
        info->minBlockSize = static_cast<std::uint16_t>(p[0] << 8 | p[1]);
        info->maxBlockSize = static_cast<std::uint16_t>(p[2] << 8 | p[3]);
        /* Bytes 10..13: sample rate (20 bits), channels-1 (3), bps-1 (5),
         * total samples (36 bits), packed MSB-first. */
        info->sampleRate = (std::uint32_t)p[10] << 12 | (std::uint32_t)p[11] << 4 |
                           (std::uint32_t)p[12] >> 4;
        info->channels = static_cast<std::uint8_t>(((p[12] >> 1) & 0x07u) + 1u);
        info->bitsPerSample = static_cast<std::uint8_t>((((p[12] & 0x01u) << 4) |
                                                         (p[13] >> 4)) + 1u);
        info->totalSamples = (std::uint64_t)(p[13] & 0x0Fu) << 32 |
                             (std::uint64_t)p[14] << 24 | (std::uint64_t)p[15] << 16 |
                             (std::uint64_t)p[16] << 8 | (std::uint64_t)p[17];
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_FLAC_HPP