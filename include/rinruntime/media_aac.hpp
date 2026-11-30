/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded AAC ADTS frame header inspection.  Raw AAC frame
 * payloads are not decoded here.  The inspector never allocates. */

#ifndef RINRUNTIME_MEDIA_AAC_HPP
#define RINRUNTIME_MEDIA_AAC_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class AacResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Unsupported = -3,
};

struct AdtsHeader {
    std::uint8_t profile = 0u;            /* audio object type minus one */
    std::uint32_t sampleRate = 0u;
    std::uint8_t channels = 0u;
    std::uint16_t frameLength = 0u;       /* header + payload bytes */
    bool protectionAbsent = true;
};

class AacInspector final {
public:
    static constexpr std::size_t kHeaderSize = 7u;

    static AacResult parseAdtsHeader(const std::uint8_t* bytes, std::size_t size,
                                     AdtsHeader* header) noexcept {
        if (bytes == nullptr || header == nullptr) return AacResult::InvalidArgument;
        *header = AdtsHeader{};
        if (size < kHeaderSize) return AacResult::Malformed;
        /* Syncword 0xFFF, MPEG-4 ID bit ignored, layer must be 00. */
        if (bytes[0] != 0xFFu || (bytes[1] & 0xF6u) != 0xF0u)
            return AacResult::Malformed;
        header->protectionAbsent = (bytes[1] & 0x01u) != 0u;
        header->profile = static_cast<std::uint8_t>(bytes[2] >> 6);
        const std::uint8_t samplingIndex = static_cast<std::uint8_t>((bytes[2] >> 2) & 0x0Fu);
        if (samplingIndex > 12u) return AacResult::Unsupported;
        header->sampleRate = kSampleRates[samplingIndex];
        header->channels = static_cast<std::uint8_t>(((bytes[2] & 0x01u) << 2) |
                                                     (bytes[3] >> 6));
        if (header->channels == 0u) return AacResult::Unsupported;
        header->frameLength = static_cast<std::uint16_t>(((bytes[3] & 0x03u) << 11) |
                                                         (bytes[4] << 3) |
                                                         (bytes[5] >> 5));
        if (header->frameLength < kHeaderSize) return AacResult::Malformed;
        return AacResult::Ok;
    }

private:
    static constexpr std::uint32_t kSampleRates[13] = {
        96000u, 88200u, 64000u, 48000u, 44100u, 32000u, 24000u,
        22050u, 16000u, 12000u, 11025u, 8000u, 7350u,
    };
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_AAC_HPP