/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded Opus packet framing (RFC 6716 section 3).
 * This parses the TOC byte, the four frame-count codes (0: one frame, 1: two
 * equal frames, 2: two frames of different size, 3: arbitrary count with
 * optional CBR/VBR sizes and padding) and reports each frame's byte range.
 * It does not decode audio.  No allocation; all work is bounded by the packet
 * size and by kMaxFrames. */

#ifndef RINRUNTIME_MEDIA_OPUS_PACKET_HPP
#define RINRUNTIME_MEDIA_OPUS_PACKET_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class OpusPacketResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
};

struct OpusPacketFrame {
    std::uint32_t offset = 0u;
    std::uint32_t length = 0u;
};

struct OpusPacket {
    std::uint8_t config = 0u;
    bool stereo = false;
    bool vbr = false;
    bool hasPadding = false;
    std::uint8_t frameCount = 0u;
    std::uint32_t frameDurationUs = 0u;
    std::uint32_t paddingLength = 0u;
    OpusPacketFrame frames[48];
};

class OpusPacketParser final {
public:
    static constexpr std::uint32_t kMaxFrames = 48u;
    static constexpr std::uint32_t kMaxFrameBytes = 1275u;
    static constexpr std::uint32_t kMaxPacketDurationUs = 120000u;

    /* Frame duration in microseconds for TOC config 0..31 (RFC 6716 table 2),
     * or 0 for an out-of-range config. */
    static std::uint32_t frameDurationUs(std::uint8_t config) noexcept {
        static const std::uint32_t kDurations[32] = {
            10000u, 20000u, 40000u, 60000u,   // SILK NB
            10000u, 20000u, 40000u, 60000u,   // SILK MB
            10000u, 20000u, 40000u, 60000u,   // SILK WB
            10000u, 20000u,                   // Hybrid SWB
            10000u, 20000u,                   // Hybrid FB
            2500u, 5000u, 10000u, 20000u,     // CELT NB
            2500u, 5000u, 10000u, 20000u,     // CELT WB
            2500u, 5000u, 10000u, 20000u,     // CELT SWB
            2500u, 5000u, 10000u, 20000u,     // CELT FB
        };
        return config < 32u ? kDurations[config] : 0u;
    }

    static OpusPacketResult parse(const std::uint8_t* data, std::size_t size,
                                  OpusPacket* out) noexcept {
        if (data == nullptr || out == nullptr) return OpusPacketResult::InvalidArgument;
        *out = OpusPacket{};
        if (size == 0u) return OpusPacketResult::Malformed;  // R1

        const std::uint8_t toc = data[0];
        out->config = static_cast<std::uint8_t>(toc >> 3u);
        out->stereo = ((toc >> 2u) & 1u) != 0u;
        out->frameDurationUs = frameDurationUs(out->config);
        const std::uint8_t code = static_cast<std::uint8_t>(toc & 3u);
        const std::uint32_t total = static_cast<std::uint32_t>(size);

        switch (code) {
        case 0u: {  // one frame: the rest of the packet
            if (total - 1u > kMaxFrameBytes) return OpusPacketResult::Malformed;
            return setFrames(out, 1u, OpusPacketFrame{1u, total - 1u},
                             OpusPacketFrame{});
        }
        case 1u: {  // two frames of equal size
            const std::uint32_t rest = total - 1u;
            if ((rest & 1u) != 0u) return OpusPacketResult::Malformed;
            const std::uint32_t each = rest / 2u;
            if (each > kMaxFrameBytes) return OpusPacketResult::Malformed;
            return setFrames(out, 2u, OpusPacketFrame{1u, each},
                             OpusPacketFrame{1u + each, each});
        }
        case 2u: {  // two frames of different size
            std::uint32_t pos = 2u;
            std::uint32_t first = 0u;
            if (total < 2u) return OpusPacketResult::Malformed;
            if (!readFrameSize(data, total, 1u, &first, &pos)) {
                return OpusPacketResult::Malformed;
            }
            if (first > total - pos) return OpusPacketResult::Malformed;
            const std::uint32_t second = total - pos - first;
            if (first > kMaxFrameBytes || second > kMaxFrameBytes)
                return OpusPacketResult::Malformed;
            return setFrames(out, 2u, OpusPacketFrame{pos, first},
                             OpusPacketFrame{pos + first, second});
        }
        default:
            return parseArbitrary(data, total, out);
        }
    }

private:
    /* Reads a 1- or 2-byte frame size starting at index at. On success stores
     * the size and the index just past the size field. */
    static bool readFrameSize(const std::uint8_t* data, std::uint32_t total,
                              std::uint32_t at, std::uint32_t* size,
                              std::uint32_t* next) noexcept {
        if (at >= total) return false;
        const std::uint32_t first = data[at];
        if (first < 252u) {
            *size = first;
            *next = at + 1u;
            return true;
        }
        if (at + 1u >= total) return false;
        *size = 4u * static_cast<std::uint32_t>(data[at + 1u]) + first;
        *next = at + 2u;
        return true;
    }

    /* Stores one or two frames; the second argument is ignored for count 1. */
    static OpusPacketResult setFrames(OpusPacket* out, std::uint32_t count,
                                      OpusPacketFrame first,
                                      OpusPacketFrame second) noexcept {
        out->frameCount = static_cast<std::uint8_t>(count);
        out->frames[0] = first;
        if (count == 2u) out->frames[1] = second;
        return OpusPacketResult::Ok;
    }

    static OpusPacketResult parseArbitrary(const std::uint8_t* data,
                                           std::uint32_t total,
                                           OpusPacket* out) noexcept {
        if (total < 2u) return OpusPacketResult::Malformed;
        const std::uint8_t header = data[1];
        out->vbr = (header & 0x80u) != 0u;
        out->hasPadding = (header & 0x40u) != 0u;
        const std::uint32_t count = header & 0x3fu;
        if (count == 0u || count > kMaxFrames) return OpusPacketResult::Malformed;
        if (static_cast<std::uint64_t>(count) * out->frameDurationUs >
            kMaxPacketDurationUs) {
            return OpusPacketResult::Malformed;
        }
        out->frameCount = static_cast<std::uint8_t>(count);

        std::uint32_t pos = 2u;
        std::uint32_t padding = 0u;
        if (out->hasPadding) {
            for (;;) {
                if (pos >= total) return OpusPacketResult::Malformed;
                const std::uint32_t byte = data[pos++];
                if (byte == 255u) {
                    padding += 254u;
                    if (padding > total) return OpusPacketResult::Malformed;
                    continue;
                }
                padding += byte;
                break;
            }
        }
        if (padding > total - pos) return OpusPacketResult::Malformed;
        out->paddingLength = padding;
        const std::uint32_t limit = total - padding;

        if (!out->vbr) {  // CBR: all frames have the same size
            const std::uint32_t body = limit - pos;
            if (body % count != 0u) return OpusPacketResult::Malformed;
            const std::uint32_t each = body / count;
            if (each > kMaxFrameBytes) return OpusPacketResult::Malformed;
            for (std::uint32_t i = 0u; i < count; ++i) {
                out->frames[i] = OpusPacketFrame{pos + i * each, each};
            }
            return OpusPacketResult::Ok;
        }

        // VBR: the first count-1 sizes come first; the last frame takes the rest.
        std::uint32_t sizes[kMaxFrames];
        std::uint32_t used = 0u;
        for (std::uint32_t i = 0u; i + 1u < count; ++i) {
            std::uint32_t size = 0u;
            std::uint32_t next = 0u;
            if (pos >= limit || !readFrameSize(data, limit, pos, &size, &next)) {
                return OpusPacketResult::Malformed;
            }
            if (size > kMaxFrameBytes) return OpusPacketResult::Malformed;
            sizes[i] = size;
            used += size;
            pos = next;
        }
        if (pos > limit || used > limit - pos) return OpusPacketResult::Malformed;
        const std::uint32_t last = limit - pos - used;
        if (last > kMaxFrameBytes) return OpusPacketResult::Malformed;
        std::uint32_t offset = pos;
        for (std::uint32_t i = 0u; i + 1u < count; ++i) {
            out->frames[i] = OpusPacketFrame{offset, sizes[i]};
            offset += sizes[i];
        }
        out->frames[count - 1u] = OpusPacketFrame{offset, last};
        return OpusPacketResult::Ok;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_OPUS_PACKET_HPP
