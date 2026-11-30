/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded Vorbis I codebook header parsing (Vorbis I
 * section 3.2.1).  Vorbis packets are read least-significant bit first.  This
 * layer parses the codebook dimensions, per-entry codeword lengths (ordered or
 * sparse) and lookup-table metadata.  Huffman symbol decoding and the vector
 * lookup values are separate layers.  The reader never allocates. */

#ifndef RINRUNTIME_MEDIA_VORBIS_CODEBOOK_HPP
#define RINRUNTIME_MEDIA_VORBIS_CODEBOOK_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class VorbisCodebookResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Limit = -3,
    EndOfPacket = -4,
};

/* LSB-first bit reader used by Vorbis packets. */
class VorbisBitReader final {
public:
    VorbisBitReader(const std::uint8_t* bytes, std::size_t size) noexcept
        : bytes_(bytes), size_(size), bit_(0u) {}

    bool read(std::uint32_t count, std::uint32_t* value) noexcept {
        if (count > 32u) return false;
        if (bit_ + count > size_ * 8u) return false;
        std::uint32_t v = 0u;
        for (std::uint32_t i = 0u; i < count; ++i) {
            const std::size_t pos = bit_ + i;
            v |= (std::uint32_t)((bytes_[pos >> 3] >> (pos & 7u)) & 1u) << i;
        }
        bit_ += count;
        *value = v;
        return true;
    }
    std::size_t bitPosition() const noexcept { return bit_; }

private:
    const std::uint8_t* bytes_;
    std::size_t size_;
    std::size_t bit_;
};

struct VorbisCodebook {
    std::uint16_t dimensions = 0u;
    std::uint32_t entries = 0u;
    bool ordered = false;
    bool sparse = false;
    std::uint32_t usedEntries = 0u;
    std::uint32_t lookupType = 0u;
    std::uint32_t lookupValueCount = 0u;   /* multiplicands read for lookup 1 or 2 */
    std::uint32_t valueBits = 0u;
    std::uint32_t sequenceP = 0u;
    std::uint32_t minimumBits = 0u;
    std::uint32_t maximumBits = 0u;
};

class VorbisCodebookParser final {
public:
    static constexpr std::uint32_t kMaxEntries = 65536u;

    /* Parses one codebook starting at the reader's position.  lengths receives
     * the codeword length of every entry (0 = unused), bounded by capacity. */
    static VorbisCodebookResult parse(VorbisBitReader& in, std::uint8_t* lengths,
                                      std::uint32_t capacity,
                                      VorbisCodebook* book) noexcept {
        if (lengths == nullptr || book == nullptr) return VorbisCodebookResult::InvalidArgument;
        *book = VorbisCodebook{};
        std::uint32_t sync, dims, entries;
        if (!in.read(24u, &sync)) return VorbisCodebookResult::EndOfPacket;
        if (sync != 0x564342u) return VorbisCodebookResult::Malformed;
        if (!in.read(16u, &dims) || !in.read(24u, &entries))
            return VorbisCodebookResult::EndOfPacket;
        if (dims == 0u || entries == 0u) return VorbisCodebookResult::Malformed;
        if (entries > kMaxEntries || entries > capacity) return VorbisCodebookResult::Limit;
        book->dimensions = static_cast<std::uint16_t>(dims);
        book->entries = entries;

        std::uint32_t flag;
        if (!in.read(1u, &flag)) return VorbisCodebookResult::EndOfPacket;
        book->ordered = flag != 0u;
        if (book->ordered) {
            std::uint32_t length;
            if (!in.read(5u, &length)) return VorbisCodebookResult::EndOfPacket;
            std::uint32_t current = 0u;
            while (current < entries) {
                std::uint32_t run;
                if (!in.read(ilog(entries - current), &run))
                    return VorbisCodebookResult::EndOfPacket;
                if (length == 0u || length > 32u) return VorbisCodebookResult::Malformed;
                if (run > entries - current) return VorbisCodebookResult::Malformed;
                for (std::uint32_t i = 0u; i < run; ++i)
                    lengths[current + i] = static_cast<std::uint8_t>(length);
                current += run;
                ++length;
                if (length > 33u) return VorbisCodebookResult::Malformed;
            }
        } else {
            if (!in.read(1u, &flag)) return VorbisCodebookResult::EndOfPacket;
            book->sparse = flag != 0u;
            for (std::uint32_t e = 0u; e < entries; ++e) {
                std::uint32_t used = 1u;
                if (book->sparse && (in.read(1u, &used) == false))
                    return VorbisCodebookResult::EndOfPacket;
                if (!used) {
                    lengths[e] = 0u;
                    continue;
                }
                std::uint32_t length;
                if (!in.read(5u, &length)) return VorbisCodebookResult::EndOfPacket;
                lengths[e] = static_cast<std::uint8_t>(length + 1u);
            }
        }
        std::uint32_t used = 0u;
        for (std::uint32_t e = 0u; e < entries; ++e)
            if (lengths[e] != 0u) ++used;
        if (used == 0u) return VorbisCodebookResult::Malformed;
        book->usedEntries = used;

        std::uint32_t lookup;
        if (!in.read(4u, &lookup)) return VorbisCodebookResult::EndOfPacket;
        book->lookupType = lookup;
        if (lookup == 0u) return VorbisCodebookResult::Ok;
        if (lookup > 2u) return VorbisCodebookResult::Malformed;
        if (!in.read(32u, &book->minimumBits) || !in.read(32u, &book->maximumBits))
            return VorbisCodebookResult::EndOfPacket;
        if (!in.read(4u, &book->valueBits)) return VorbisCodebookResult::EndOfPacket;
        book->valueBits += 1u;
        if (!in.read(1u, &book->sequenceP)) return VorbisCodebookResult::EndOfPacket;
        if (lookup == 1u) {
            book->lookupValueCount = quantvals(entries, dims);
        } else {
            book->lookupValueCount = entries * dims;
        }
        if (book->lookupValueCount > kMaxEntries * 8u) return VorbisCodebookResult::Limit;
        /* The multiplicand values are read and discarded at this layer. */
        for (std::uint32_t i = 0u; i < book->lookupValueCount; ++i) {
            std::uint32_t v;
            if (!in.read(book->valueBits, &v)) return VorbisCodebookResult::EndOfPacket;
        }
        return VorbisCodebookResult::Ok;
    }

    /* ilog(x): number of bits needed to represent x (ilog(0) = 0). */
    static std::uint32_t ilog(std::uint32_t x) noexcept {
        std::uint32_t bits = 0u;
        while (x) { ++bits; x >>= 1; }
        return bits;
    }

    /* Largest integer v with v^dims <= entries (the lookup-1 value count). */
    static std::uint32_t quantvals(std::uint32_t entries, std::uint32_t dims) noexcept {
        std::uint32_t v = 1u;
        for (;;) {
            std::uint64_t product = 1u;
            bool exceeds = false;
            for (std::uint32_t d = 0u; d < dims; ++d) {
                product *= (v + 1u);
                if (product > entries) { exceeds = true; break; }
            }
            if (exceeds) return v;
            ++v;
        }
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_VORBIS_CODEBOOK_HPP