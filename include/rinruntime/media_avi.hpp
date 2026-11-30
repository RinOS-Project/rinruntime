/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded AVI (RIFF) structure inspection.  Chunk sizes
 * are validated against their parent LIST and the input size before use.  The
 * inspector never allocates. */

#ifndef RINRUNTIME_MEDIA_AVI_HPP
#define RINRUNTIME_MEDIA_AVI_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class AviResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Limit = -3,
    Missing = -4,
};

struct AviSummary {
    std::uint32_t microSecPerFrame = 0u;
    std::uint32_t totalFrames = 0u;
    std::uint32_t streamCount = 0u;
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
};

class AviInspector final {
public:
    static constexpr std::uint32_t kMaxChunks = 4096u;

    static AviResult inspect(const std::uint8_t* bytes, std::size_t size,
                             AviSummary* summary) noexcept {
        if (bytes == nullptr || summary == nullptr || size < 12u)
            return AviResult::InvalidArgument;
        *summary = AviSummary{};
        if (!same(bytes, "RIFF") || !same(bytes + 8u, "AVI "))
            return AviResult::Malformed;
        const std::uint64_t riffSize = read32(bytes + 4u);
        if (riffSize < 4u || riffSize > size - 8u) return AviResult::Malformed;
        const std::size_t end = 8u + static_cast<std::size_t>(riffSize);
        std::uint32_t chunks = 0u;
        bool sawHeader = false;
        std::size_t offset = 12u;
        while (offset < end) {
            if (++chunks > kMaxChunks) return AviResult::Limit;
            if (end - offset < 8u) return AviResult::Malformed;
            const std::uint8_t* header = bytes + offset;
            const std::uint64_t chunkSize = read32(header + 4u);
            if (chunkSize > end - offset - 8u) return AviResult::Malformed;
            const std::size_t payload = offset + 8u;
            const std::size_t next =
                payload + static_cast<std::size_t>(chunkSize) +
                (static_cast<std::size_t>(chunkSize) & 1u);
            if (same(header, "LIST") && chunkSize >= 4u &&
                same(bytes + payload, "hdrl")) {
                sawHeader = true;
                AviResult r = headerList(bytes, payload + 4u,
                                         payload + static_cast<std::size_t>(chunkSize),
                                         summary, &chunks);
                if (r != AviResult::Ok) return r;
            }
            offset = next > end ? end : next;
        }
        if (!sawHeader) return AviResult::Missing;
        return AviResult::Ok;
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

    static AviResult headerList(const std::uint8_t* bytes, std::size_t begin,
                                std::size_t end, AviSummary* summary,
                                std::uint32_t* chunks) noexcept {
        std::size_t offset = begin;
        while (offset < end) {
            if (++*chunks > kMaxChunks) return AviResult::Limit;
            if (end - offset < 8u) return AviResult::Malformed;
            const std::uint8_t* header = bytes + offset;
            const std::uint64_t chunkSize = read32(header + 4u);
            if (chunkSize > end - offset - 8u) return AviResult::Malformed;
            const std::size_t payload = offset + 8u;
            if (same(header, "avih")) {
                if (chunkSize < 40u) return AviResult::Malformed;
                summary->microSecPerFrame = read32(bytes + payload);
                summary->totalFrames = read32(bytes + payload + 16u);
                summary->width = read32(bytes + payload + 32u);
                summary->height = read32(bytes + payload + 36u);
            } else if (same(header, "LIST") && chunkSize >= 4u &&
                       same(bytes + payload, "strl")) {
                /* Count each stream header inside the stream list. */
                const std::size_t listEnd = payload + static_cast<std::size_t>(chunkSize);
                std::size_t inner = payload + 4u;
                while (inner < listEnd) {
                    if (++*chunks > kMaxChunks) return AviResult::Limit;
                    if (listEnd - inner < 8u) return AviResult::Malformed;
                    const std::uint64_t innerSize = read32(bytes + inner + 4u);
                    if (innerSize > listEnd - inner - 8u) return AviResult::Malformed;
                    if (same(bytes + inner, "strh")) summary->streamCount += 1u;
                    inner += 8u + static_cast<std::size_t>(innerSize) +
                             (static_cast<std::size_t>(innerSize) & 1u);
                }
            }
            offset = payload + static_cast<std::size_t>(chunkSize) +
                     (static_cast<std::size_t>(chunkSize) & 1u);
        }
        return AviResult::Ok;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_AVI_HPP