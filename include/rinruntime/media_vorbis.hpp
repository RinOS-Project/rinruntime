/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded Vorbis identification header inspection (Vorbis
 * I, packet type 1).  Setup and audio packets are not decoded here.  The
 * inspector never allocates. */

#ifndef RINRUNTIME_MEDIA_VORBIS_HPP
#define RINRUNTIME_MEDIA_VORBIS_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class VorbisResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Unsupported = -3,
};

struct VorbisIdentification {
    std::uint8_t channels = 0u;
    std::uint32_t sampleRate = 0u;
    std::int32_t bitrateMaximum = 0;
    std::int32_t bitrateNominal = 0;
    std::int32_t bitrateMinimum = 0;
    std::uint8_t blockSizeShort = 0u;
    std::uint8_t blockSizeLong = 0u;
};

class VorbisInspector final {
public:
    static VorbisResult parseIdentification(const std::uint8_t* bytes, std::size_t size,
                                            VorbisIdentification* out) noexcept {
        if (bytes == nullptr || out == nullptr) return VorbisResult::InvalidArgument;
        *out = VorbisIdentification{};
        if (size < 30u) return VorbisResult::Malformed;
        if (bytes[0] != 0x01u) return VorbisResult::Malformed;
        for (std::size_t i = 0u; i < 6u; ++i)
            if (bytes[1u + i] != (std::uint8_t)"vorbis"[i]) return VorbisResult::Malformed;
        const std::uint32_t version = read32(bytes + 7u);
        if (version != 0u) return VorbisResult::Unsupported;
        out->channels = bytes[11];
        out->sampleRate = read32(bytes + 12u);
        out->bitrateMaximum = static_cast<std::int32_t>(read32(bytes + 16u));
        out->bitrateNominal = static_cast<std::int32_t>(read32(bytes + 20u));
        out->bitrateMinimum = static_cast<std::int32_t>(read32(bytes + 24u));
        out->blockSizeShort = static_cast<std::uint8_t>(bytes[28] & 0x0Fu);
        out->blockSizeLong = static_cast<std::uint8_t>(bytes[28] >> 4);
        if (out->channels == 0u || out->sampleRate == 0u) return VorbisResult::Malformed;
        /* Block sizes are powers of two between 64 and 8192 (exponents 6..13)
         * and the long block must not be smaller than the short block. */
        if (out->blockSizeShort < 6u || out->blockSizeShort > 13u ||
            out->blockSizeLong < 6u || out->blockSizeLong > 13u ||
            out->blockSizeLong < out->blockSizeShort)
            return VorbisResult::Malformed;
        if ((bytes[29] & 0x01u) == 0u) return VorbisResult::Malformed;
        return VorbisResult::Ok;
    }

private:
    static std::uint32_t read32(const std::uint8_t* p) noexcept {
        return (std::uint32_t)p[0] | (std::uint32_t)p[1] << 8 |
               (std::uint32_t)p[2] << 16 | (std::uint32_t)p[3] << 24;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_VORBIS_HPP