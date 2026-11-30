/* SPDX-License-Identifier: MIT */
/* Backend-independent Vorbis I Huffman decoding (Vorbis I section 3.2.1).
 * Codewords are assigned canonically: shorter lengths first, and within a length
 * in entry order.  The first bit read from the LSB-first packet is the most
 * significant bit of the codeword.  The table is bounded by the caller's
 * entries and uses no allocation. */

#ifndef RINRUNTIME_MEDIA_VORBIS_HUFFMAN_HPP
#define RINRUNTIME_MEDIA_VORBIS_HUFFMAN_HPP

#include <cstddef>
#include <cstdint>

#include "media_vorbis_codebook.hpp"

namespace RinRuntime {

enum class VorbisHuffmanResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Incomplete = -3,
    EndOfPacket = -4,
};

class VorbisHuffman final {
public:
    static constexpr std::uint32_t kMaxLength = 32u;

    /* Assigns canonical codewords from the per-entry lengths (0 = unused).
     * codes[e] receives the codeword of used entry e; the code uses length[e]
     * bits.  Over-subscribed length sets are rejected. */
    static VorbisHuffmanResult assign(const std::uint8_t* lengths, std::uint32_t entries,
                                      std::uint32_t* codes) noexcept {
        if (lengths == nullptr || codes == nullptr || entries == 0u)
            return VorbisHuffmanResult::InvalidArgument;
        std::uint32_t count[kMaxLength + 1u] = {0};
        for (std::uint32_t e = 0u; e < entries; ++e) {
            if (lengths[e] > kMaxLength) return VorbisHuffmanResult::Malformed;
            count[lengths[e]] += 1u;
        }
        count[0] = 0u;
        /* Kraft check: the code space must not be oversubscribed. */
        std::uint64_t space = 0u;
        for (std::uint32_t len = 1u; len <= kMaxLength; ++len) {
            space += (std::uint64_t)count[len] << (kMaxLength - len);
            if (space > (1ull << kMaxLength)) return VorbisHuffmanResult::Malformed;
        }
        std::uint32_t next[kMaxLength + 2u] = {0};
        std::uint32_t code = 0u;
        for (std::uint32_t len = 1u; len <= kMaxLength; ++len) {
            code = (code + count[len - 1u]) << 1;
            next[len] = code;
        }
        for (std::uint32_t e = 0u; e < entries; ++e) {
            const std::uint32_t len = lengths[e];
            if (len == 0u) { codes[e] = 0u; continue; }
            codes[e] = next[len]++;
        }
        return VorbisHuffmanResult::Ok;
    }

    /* Decodes one symbol: reads bits LSB-first from the packet, accumulating the
     * codeword most significant bit first, and returns the entry whose
     * canonical codeword matches at its length. */
    static VorbisHuffmanResult decode(VorbisBitReader& in, const std::uint8_t* lengths,
                                      const std::uint32_t* codes, std::uint32_t entries,
                                      std::uint32_t* symbol) noexcept {
        if (lengths == nullptr || codes == nullptr || symbol == nullptr || entries == 0u)
            return VorbisHuffmanResult::InvalidArgument;
        std::uint32_t code = 0u;
        for (std::uint32_t len = 1u; len <= kMaxLength; ++len) {
            std::uint32_t bit;
            if (!in.read(1u, &bit)) return VorbisHuffmanResult::EndOfPacket;
            code = (code << 1) | bit;
            for (std::uint32_t e = 0u; e < entries; ++e) {
                if (lengths[e] == len && codes[e] == code) {
                    *symbol = e;
                    return VorbisHuffmanResult::Ok;
                }
            }
        }
        return VorbisHuffmanResult::Incomplete;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_VORBIS_HUFFMAN_HPP