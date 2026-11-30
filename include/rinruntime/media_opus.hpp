/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded Opus identification header (OpusHead, RFC 7845)
 * inspection.  Audio packets are not decoded here.  The inspector never
 * allocates and validates the header length and version before use. */

#ifndef RINRUNTIME_MEDIA_OPUS_HPP
#define RINRUNTIME_MEDIA_OPUS_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class OpusResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Unsupported = -3,
};

struct OpusHead {
    std::uint8_t version = 0u;
    std::uint8_t channels = 0u;
    std::uint16_t preSkip = 0u;
    std::uint32_t inputSampleRate = 0u;
    std::int16_t outputGain = 0;
    std::uint8_t mappingFamily = 0u;
};

class OpusInspector final {
public:
    static OpusResult parseHead(const std::uint8_t* bytes, std::size_t size,
                                OpusHead* head) noexcept {
        if (bytes == nullptr || head == nullptr) return OpusResult::InvalidArgument;
        *head = OpusHead{};
        if (size < 19u) return OpusResult::Malformed;
        for (std::size_t i = 0u; i < 8u; ++i)
            if (bytes[i] != (std::uint8_t)"OpusHead"[i]) return OpusResult::Malformed;
        head->version = bytes[8];
        /* Version 1 is reserved for compatibility with version 0. */
        if ((head->version & 0xF0u) != 0u) return OpusResult::Unsupported;
        head->channels = bytes[9];
        if (head->channels == 0u) return OpusResult::Malformed;
        head->preSkip = static_cast<std::uint16_t>(bytes[10] | bytes[11] << 8);
        head->inputSampleRate = (std::uint32_t)bytes[12] | (std::uint32_t)bytes[13] << 8 |
                                (std::uint32_t)bytes[14] << 16 | (std::uint32_t)bytes[15] << 24;
        head->outputGain = static_cast<std::int16_t>(bytes[16] | bytes[17] << 8);
        head->mappingFamily = bytes[18];
        if (head->mappingFamily == 0u) {
            if (head->channels > 2u) return OpusResult::Malformed;
            if (size != 19u) return OpusResult::Malformed;
        } else {
            /* Mapping family > 0 carries a channel map of channels bytes plus
             * stream count, coupled count and channel mapping. */
            if (size < 21u + head->channels) return OpusResult::Malformed;
        }
        return OpusResult::Ok;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_OPUS_HPP