/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded ISO BMFF (MP4) box structure inspection.
 * Every box is validated against its parent and the input size before use.
 * The inspector never allocates and never trusts a declared size beyond the
 * caller-provided buffer. */

#ifndef RINRUNTIME_MEDIA_MP4_HPP
#define RINRUNTIME_MEDIA_MP4_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class Mp4Result : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Limit = -3,
    Missing = -4,
};

struct Mp4Summary {
    bool hasFtyp = false;
    std::uint32_t movieTimescale = 0u;
    std::uint64_t movieDuration = 0u;
    std::uint32_t trackCount = 0u;
};

class Mp4Inspector final {
public:
    static constexpr std::uint32_t kMaxDepth = 8u;
    static constexpr std::uint32_t kMaxBoxes = 4096u;

    /* Inspects a complete MP4 buffer.  The first top-level box must be 'ftyp'
     * and a 'moov' box must carry a valid 'mvhd' header. */
    static Mp4Result inspect(const std::uint8_t* bytes, std::size_t size,
                             Mp4Summary* summary) noexcept {
        if (bytes == nullptr || summary == nullptr || size == 0u)
            return Mp4Result::InvalidArgument;
        *summary = Mp4Summary{};
        std::uint32_t boxes = 0u;
        Walk walk{bytes, size, summary, &boxes, false, false};
        Mp4Result result = walk.children(0u, size, 0u, true);
        if (result != Mp4Result::Ok) return result;
        if (!summary->hasFtyp) return Mp4Result::Missing;
        if (!walk.sawMovie) return Mp4Result::Missing;
        if (!walk.sawMovieHeader) return Mp4Result::Missing;
        return Mp4Result::Ok;
    }

private:
    struct Walk {
        const std::uint8_t* bytes;
        std::size_t size;
        Mp4Summary* summary;
        std::uint32_t* boxes;
        bool sawMovie;
        bool sawMovieHeader;

        static std::uint32_t read32(const std::uint8_t* p) noexcept {
            return (std::uint32_t)p[0] << 24 | (std::uint32_t)p[1] << 16 |
                   (std::uint32_t)p[2] << 8 | (std::uint32_t)p[3];
        }
        static std::uint64_t read64(const std::uint8_t* p) noexcept {
            return (std::uint64_t)read32(p) << 32 | read32(p + 4);
        }
        static bool same(const std::uint8_t* p, const char* type) noexcept {
            return p[0] == (std::uint8_t)type[0] &&
                   p[1] == (std::uint8_t)type[1] &&
                   p[2] == (std::uint8_t)type[2] &&
                   p[3] == (std::uint8_t)type[3];
        }

        /* Walks the boxes in [begin, end), which must tile exactly. */
        Mp4Result children(std::size_t begin, std::size_t end,
                           std::uint32_t depth, bool topLevel) noexcept {
            std::size_t offset = begin;
            bool first = true;
            while (offset < end) {
                if (depth > kMaxDepth) return Mp4Result::Limit;
                if (++*boxes > kMaxBoxes) return Mp4Result::Limit;
                if (end - offset < 8u) return Mp4Result::Malformed;
                const std::uint8_t* header = bytes + offset;
                std::uint64_t boxSize = read32(header);
                std::size_t headerSize = 8u;
                if (boxSize == 1u) {
                    if (end - offset < 16u) return Mp4Result::Malformed;
                    boxSize = read64(header + 8u);
                    headerSize = 16u;
                } else if (boxSize == 0u) {
                    boxSize = end - offset;
                }
                if (boxSize < headerSize || boxSize > end - offset)
                    return Mp4Result::Malformed;
                const std::size_t box = static_cast<std::size_t>(boxSize);
                const std::uint8_t* type = header + 4u;
                if (topLevel && first && !same(type, "ftyp"))
                    return Mp4Result::Malformed;
                if (topLevel && same(type, "ftyp")) summary->hasFtyp = true;
                if (topLevel && same(type, "moov")) {
                    sawMovie = true;
                    Mp4Result r = movie(offset + headerSize, offset + box, depth + 1u);
                    if (r != Mp4Result::Ok) return r;
                }
                first = false;
                offset += box;
            }
            return Mp4Result::Ok;
        }

        Mp4Result movie(std::size_t begin, std::size_t end,
                        std::uint32_t depth) noexcept {
            std::size_t offset = begin;
            while (offset < end) {
                if (depth > kMaxDepth) return Mp4Result::Limit;
                if (++*boxes > kMaxBoxes) return Mp4Result::Limit;
                if (end - offset < 8u) return Mp4Result::Malformed;
                const std::uint8_t* header = bytes + offset;
                std::uint64_t boxSize = read32(header);
                std::size_t headerSize = 8u;
                if (boxSize == 1u) {
                    if (end - offset < 16u) return Mp4Result::Malformed;
                    boxSize = read64(header + 8u);
                    headerSize = 16u;
                } else if (boxSize == 0u) {
                    boxSize = end - offset;
                }
                if (boxSize < headerSize || boxSize > end - offset)
                    return Mp4Result::Malformed;
                const std::size_t box = static_cast<std::size_t>(boxSize);
                const std::uint8_t* type = header + 4u;
                if (same(type, "mvhd")) {
                    Mp4Result r = movieHeader(offset + headerSize, offset + box);
                    if (r != Mp4Result::Ok) return r;
                    sawMovieHeader = true;
                } else if (same(type, "trak")) {
                    summary->trackCount += 1u;
                }
                offset += box;
            }
            return Mp4Result::Ok;
        }

        Mp4Result movieHeader(std::size_t begin, std::size_t end) noexcept {
            if (end - begin < 4u) return Mp4Result::Malformed;
            const std::uint8_t version = bytes[begin];
            if (version == 0u) {
                if (end - begin < 4u + 8u + 8u) return Mp4Result::Malformed;
                summary->movieTimescale = read32(bytes + begin + 4u + 8u);
                summary->movieDuration = read32(bytes + begin + 4u + 12u);
            } else if (version == 1u) {
                if (end - begin < 4u + 16u + 12u) return Mp4Result::Malformed;
                summary->movieTimescale = read32(bytes + begin + 4u + 16u);
                summary->movieDuration = read64(bytes + begin + 4u + 20u);
            } else {
                return Mp4Result::Malformed;
            }
            return Mp4Result::Ok;
        }
    };
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_MP4_HPP