/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded EBML (WebM / Matroska) structure inspection.
 * Element IDs and sizes are validated against their parent and the input size
 * before use.  Unknown sizes are accepted only for the Segment element.  The
 * inspector never allocates. */

#ifndef RINRUNTIME_MEDIA_MATROSKA_HPP
#define RINRUNTIME_MEDIA_MATROSKA_HPP

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class MatroskaResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Limit = -3,
    Missing = -4,
};

struct MatroskaSummary {
    bool hasEbmlHeader = false;
    std::uint64_t timestampScale = 1000000u;
    double durationTicks = 0.0;
    bool hasDuration = false;
    std::uint32_t trackCount = 0u;
};

class MatroskaInspector final {
public:
    static constexpr std::uint32_t kMaxElements = 4096u;

    static MatroskaResult inspect(const std::uint8_t* bytes, std::size_t size,
                                  MatroskaSummary* summary) noexcept {
        if (bytes == nullptr || summary == nullptr || size == 0u)
            return MatroskaResult::InvalidArgument;
        *summary = MatroskaSummary{};
        std::uint32_t elements = 0u;
        std::size_t offset = 0u;
        bool sawSegment = false;
        while (offset < size) {
            Element element;
            MatroskaResult r = readElement(bytes, size, offset, size, &element);
            if (r != MatroskaResult::Ok) return r;
            if (++elements > kMaxElements) return MatroskaResult::Limit;
            if (element.id == kEbmlHeader) {
                if (offset != 0u) return MatroskaResult::Malformed;
                summary->hasEbmlHeader = true;
            } else if (element.id == kSegment) {
                if (!summary->hasEbmlHeader) return MatroskaResult::Malformed;
                sawSegment = true;
                r = segment(bytes, element, summary, &elements);
                if (r != MatroskaResult::Ok) return r;
            } else {
                return MatroskaResult::Malformed;
            }
            offset = element.end;
        }
        if (!summary->hasEbmlHeader || !sawSegment) return MatroskaResult::Missing;
        return MatroskaResult::Ok;
    }

private:
    static constexpr std::uint64_t kEbmlHeader = 0x1A45DFA3u;
    static constexpr std::uint64_t kSegment = 0x18538067u;
    static constexpr std::uint64_t kInfo = 0x1549A966u;
    static constexpr std::uint64_t kTimestampScale = 0x2AD7B1u;
    static constexpr std::uint64_t kDuration = 0x4489u;
    static constexpr std::uint64_t kTracks = 0x1654AE6Bu;
    static constexpr std::uint64_t kTrackEntry = 0xAEu;

    struct Element {
        std::uint64_t id = 0u;
        std::size_t payload = 0u;
        std::size_t end = 0u;
        bool unknownSize = false;
    };

    /* Reads an element header at offset within [offset, limit). */
    static MatroskaResult readElement(const std::uint8_t* bytes, std::size_t size,
                                      std::size_t offset, std::size_t limit,
                                      Element* out) noexcept {
        if (offset >= limit) return MatroskaResult::Malformed;
        std::size_t idLength = vintLength(bytes[offset]);
        if (idLength == 0u || idLength > 4u) return MatroskaResult::Malformed;
        if (limit - offset < idLength) return MatroskaResult::Malformed;
        std::uint64_t id = 0u;
        for (std::size_t i = 0u; i < idLength; ++i)
            id = (id << 8) | bytes[offset + i];
        std::size_t cursor = offset + idLength;
        if (cursor >= limit) return MatroskaResult::Malformed;
        std::size_t sizeLength = vintLength(bytes[cursor]);
        if (sizeLength == 0u || sizeLength > 8u) return MatroskaResult::Malformed;
        if (limit - cursor < sizeLength) return MatroskaResult::Malformed;
        std::uint64_t value = bytes[cursor] & (0xFFu >> sizeLength);
        bool allOnes = value == (0xFFu >> sizeLength);
        for (std::size_t i = 1u; i < sizeLength; ++i) {
            value = (value << 8) | bytes[cursor + i];
            allOnes = allOnes && bytes[cursor + i] == 0xFFu;
        }
        cursor += sizeLength;
        out->id = id;
        out->payload = cursor;
        out->unknownSize = allOnes;
        if (allOnes) {
            out->end = limit;
        } else {
            if (value > limit - cursor) return MatroskaResult::Malformed;
            out->end = cursor + static_cast<std::size_t>(value);
        }
        (void)size;
        return MatroskaResult::Ok;
    }

    static std::size_t vintLength(std::uint8_t first) noexcept {
        for (std::size_t length = 1u; length <= 8u; ++length)
            if ((first & (0x80u >> (length - 1u))) != 0u) return length;
        return 0u;
    }

    static std::uint64_t readUnsigned(const std::uint8_t* bytes, std::size_t begin,
                                      std::size_t end) noexcept {
        std::uint64_t value = 0u;
        for (std::size_t i = begin; i < end && i < begin + 8u; ++i)
            value = (value << 8) | bytes[i];
        return value;
    }

    static MatroskaResult segment(const std::uint8_t* bytes, const Element& seg,
                                  MatroskaSummary* summary,
                                  std::uint32_t* elements) noexcept {
        std::size_t offset = seg.payload;
        while (offset < seg.end) {
            Element child;
            MatroskaResult r = readElement(bytes, seg.end, offset, seg.end, &child);
            if (r != MatroskaResult::Ok) return r;
            if (++*elements > kMaxElements) return MatroskaResult::Limit;
            if (!child.unknownSize) {
                if (child.id == kInfo) {
                    r = info(bytes, child, summary, elements);
                    if (r != MatroskaResult::Ok) return r;
                } else if (child.id == kTracks) {
                    r = tracks(bytes, child, summary, elements);
                    if (r != MatroskaResult::Ok) return r;
                }
            }
            offset = child.end;
        }
        return MatroskaResult::Ok;
    }

    static MatroskaResult info(const std::uint8_t* bytes, const Element& parent,
                               MatroskaSummary* summary,
                               std::uint32_t* elements) noexcept {
        std::size_t offset = parent.payload;
        while (offset < parent.end) {
            Element child;
            MatroskaResult r = readElement(bytes, parent.end, offset, parent.end, &child);
            if (r != MatroskaResult::Ok) return r;
            if (++*elements > kMaxElements) return MatroskaResult::Limit;
            const std::size_t length = child.end - child.payload;
            if (child.id == kTimestampScale) {
                if (length == 0u || length > 8u) return MatroskaResult::Malformed;
                summary->timestampScale = readUnsigned(bytes, child.payload, child.end);
                if (summary->timestampScale == 0u) return MatroskaResult::Malformed;
            } else if (child.id == kDuration) {
                if (length != 4u && length != 8u) return MatroskaResult::Malformed;
                summary->durationTicks = readFloat(bytes, child.payload, length);
                summary->hasDuration = true;
            }
            offset = child.end;
        }
        return MatroskaResult::Ok;
    }

    static double readFloat(const std::uint8_t* bytes, std::size_t begin,
                            std::size_t length) noexcept {
        std::uint64_t bits = readUnsigned(bytes, begin, begin + length);
        if (length == 4u) {
            std::uint32_t narrow = static_cast<std::uint32_t>(bits);
            std::uint32_t sign = narrow >> 31;
            std::int32_t exponent = static_cast<std::int32_t>((narrow >> 23) & 0xFFu);
            std::uint32_t mantissa = narrow & 0x7FFFFFu;
            double value;
            if (exponent == 0 && mantissa == 0u) value = 0.0;
            else if (exponent == 0xFF) value = 0.0;
            else value = (1.0 + mantissa / 8388608.0) * std::ldexp(1.0, exponent - 127);
            return sign ? -value : value;
        }
        std::uint64_t sign = bits >> 63;
        std::int32_t exponent = static_cast<std::int32_t>((bits >> 52) & 0x7FFu);
        std::uint64_t mantissa = bits & 0xFFFFFFFFFFFFFull;
        double value;
        if (exponent == 0 && mantissa == 0u) value = 0.0;
        else if (exponent == 0x7FF) value = 0.0;
        else value = (1.0 + mantissa / 4503599627370496.0) * std::ldexp(1.0, exponent - 1023);
        return sign ? -value : value;
    }

    static MatroskaResult tracks(const std::uint8_t* bytes, const Element& parent,
                                 MatroskaSummary* summary,
                                 std::uint32_t* elements) noexcept {
        std::size_t offset = parent.payload;
        while (offset < parent.end) {
            Element child;
            MatroskaResult r = readElement(bytes, parent.end, offset, parent.end, &child);
            if (r != MatroskaResult::Ok) return r;
            if (++*elements > kMaxElements) return MatroskaResult::Limit;
            if (child.id == kTrackEntry) summary->trackCount += 1u;
            offset = child.end;
        }
        return MatroskaResult::Ok;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_MATROSKA_HPP