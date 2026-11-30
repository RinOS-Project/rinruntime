/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded FLAC frame decoding (RFC 9639).  Supports
 * CONSTANT, VERBATIM, FIXED and LPC subframes, partitioned Rice residuals,
 * all four stereo decorrelation modes, and CRC-8/CRC-16 verification.  The
 * decoder writes into caller-owned storage and never allocates. */

#ifndef RINRUNTIME_MEDIA_FLAC_DECODE_HPP
#define RINRUNTIME_MEDIA_FLAC_DECODE_HPP

#include <cstddef>
#include <cstdint>

#include "media_flac.hpp"

namespace RinRuntime {

enum class FlacDecodeResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Unsupported = -3,
    Capacity = -4,
    CrcMismatch = -5,
};

class FlacFrameDecoder final {
public:
    static constexpr std::uint32_t kMaxChannels = 8u;
    static constexpr std::uint32_t kMaxBlockSize = 4096u;

    /* Decodes one frame starting at bytes[0] (its sync code).  Output is
     * interleaved signed 32-bit samples; capacity counts samples, not frames.
     * consumed receives the frame length in bytes. */
    static FlacDecodeResult decodeFrame(const std::uint8_t* bytes, std::size_t size,
                                        const FlacStreamInfo& info,
                                        std::int32_t* out, std::size_t capacity,
                                        std::uint32_t* blockSizeOut,
                                        std::size_t* consumed) noexcept {
        if (bytes == nullptr || out == nullptr || blockSizeOut == nullptr ||
            consumed == nullptr)
            return FlacDecodeResult::InvalidArgument;
        Reader in{bytes, size, 0u};
        FrameHeader fh;
        FlacDecodeResult r = parseHeader(in, info, &fh);
        if (r != FlacDecodeResult::Ok) return r;
        const std::size_t headerBytes = in.byte();
        if (!crc8Ok(bytes, headerBytes)) return FlacDecodeResult::CrcMismatch;
        if (fh.blockSize > kMaxBlockSize) return FlacDecodeResult::Unsupported;
        if ((std::size_t)fh.blockSize * fh.channels > capacity) return FlacDecodeResult::Capacity;

        std::int32_t* channel[kMaxChannels] = {};
        std::int32_t samples[kMaxChannels][kMaxBlockSize];
        for (std::uint32_t c = 0u; c < fh.channels; ++c) {
            const std::uint32_t bps = fh.bitsPerSample + (fh.side && c == fh.sideChannel ? 1u : 0u);
            r = subframe(in, fh.blockSize, bps, samples[c]);
            if (r != FlacDecodeResult::Ok) return r;
            channel[c] = samples[c];
        }
        in.alignByte();
        if (in.byte() + 2u > size) return FlacDecodeResult::Malformed;
        const std::size_t frameBytes = in.byte() + 2u;
        if (!crc16Ok(bytes, frameBytes)) return FlacDecodeResult::CrcMismatch;

        decorrelate(fh, channel);
        for (std::uint32_t s = 0u; s < fh.blockSize; ++s)
            for (std::uint32_t c = 0u; c < fh.channels; ++c)
                out[(std::size_t)s * fh.channels + c] = channel[c][s];
        *blockSizeOut = fh.blockSize;
        *consumed = frameBytes;
        return FlacDecodeResult::Ok;
    }

private:
    struct Reader {
        const std::uint8_t* data;
        std::size_t size;
        std::size_t bit;

        bool bits(std::uint32_t count, std::uint64_t* value) noexcept {
            if (count > 64u) return false;
            if (bit + count > size * 8u) return false;
            std::uint64_t v = 0u;
            for (std::uint32_t i = 0u; i < count; ++i) {
                const std::size_t pos = bit + i;
                v = (v << 1) | ((data[pos >> 3] >> (7u - (pos & 7u))) & 1u);
            }
            bit += count;
            *value = v;
            return true;
        }
        bool sbits(std::uint32_t count, std::int64_t* value) noexcept {
            std::uint64_t v;
            if (!bits(count, &v)) return false;
            if (count != 0u && count < 64u && (v & (1ull << (count - 1u))) != 0u)
                v |= ~((1ull << count) - 1u);
            *value = static_cast<std::int64_t>(v);
            return true;
        }
        std::size_t byte() const noexcept { return (bit + 7u) >> 3; }
        void alignByte() noexcept { bit = (bit + 7u) & ~static_cast<std::size_t>(7u); }
    };

    struct FrameHeader {
        std::uint32_t blockSize = 0u;
        std::uint32_t sampleRate = 0u;
        std::uint32_t channels = 0u;
        std::uint32_t bitsPerSample = 0u;
        bool side = false;
        std::uint32_t sideChannel = 0u;
        std::uint32_t mode = 0u;
    };

    static std::uint8_t crc8(const std::uint8_t* p, std::size_t n) noexcept {
        std::uint8_t crc = 0u;
        for (std::size_t i = 0u; i < n; ++i) {
            crc ^= p[i];
            for (int b = 0; b < 8; ++b)
                crc = (crc & 0x80u) ? (std::uint8_t)((crc << 1) ^ 0x07u) : (std::uint8_t)(crc << 1);
        }
        return crc;
    }
    static std::uint16_t crc16(const std::uint8_t* p, std::size_t n) noexcept {
        std::uint16_t crc = 0u;
        for (std::size_t i = 0u; i < n; ++i) {
            crc ^= (std::uint16_t)p[i] << 8;
            for (int b = 0; b < 8; ++b)
                crc = (crc & 0x8000u) ? (std::uint16_t)((crc << 1) ^ 0x8005u) : (std::uint16_t)(crc << 1);
        }
        return crc;
    }
    static bool crc8Ok(const std::uint8_t* frame, std::size_t headerBytes) noexcept {
        /* The header CRC-8 is the last byte of the header. */
        return crc8(frame, headerBytes) == 0u;
    }
    static bool crc16Ok(const std::uint8_t* frame, std::size_t frameBytes) noexcept {
        return crc16(frame, frameBytes) == 0u;
    }

    static FlacDecodeResult parseHeader(Reader& in, const FlacStreamInfo& info,
                                        FrameHeader* fh) noexcept {
        std::uint64_t v;
        if (!in.bits(14, &v) || v != 0x3FFEu) return FlacDecodeResult::Malformed;
        if (!in.bits(1, &v) || v != 0u) return FlacDecodeResult::Malformed;
        std::uint64_t blockingStrategy;
        if (!in.bits(1, &blockingStrategy)) return FlacDecodeResult::Malformed;
        std::uint64_t blockCode, rateCode, chanCode, sizeCode;
        if (!in.bits(4, &blockCode) || !in.bits(4, &rateCode) ||
            !in.bits(4, &chanCode) || !in.bits(3, &sizeCode))
            return FlacDecodeResult::Malformed;
        if (!in.bits(1, &v) || v != 0u) return FlacDecodeResult::Malformed;
        /* Frame or sample number: UTF-8-style coded value, discarded here. */
        std::uint64_t first;
        if (!in.bits(8, &first)) return FlacDecodeResult::Malformed;
        std::uint32_t extra = 0u;
        if ((first & 0x80u) != 0u) {
            if ((first & 0xE0u) == 0xC0u) extra = 1u;
            else if ((first & 0xF0u) == 0xE0u) extra = 2u;
            else if ((first & 0xF8u) == 0xF0u) extra = 3u;
            else if ((first & 0xFCu) == 0xF8u) extra = 4u;
            else if ((first & 0xFEu) == 0xFCu) extra = 5u;
            else if (first == 0xFEu) extra = 6u;
            else return FlacDecodeResult::Malformed;
        }
        for (std::uint32_t i = 0u; i < extra; ++i)
            if (!in.bits(8, &v)) return FlacDecodeResult::Malformed;

        switch (blockCode) {
        case 0u: return FlacDecodeResult::Malformed;
        case 1u: fh->blockSize = 192u; break;
        case 2u: case 3u: case 4u: case 5u: fh->blockSize = 576u << (blockCode - 2u); break;
        case 6u: if (!in.bits(8, &v)) return FlacDecodeResult::Malformed; fh->blockSize = (std::uint32_t)v + 1u; break;
        case 7u: if (!in.bits(16, &v)) return FlacDecodeResult::Malformed; fh->blockSize = (std::uint32_t)v + 1u; break;
        default: fh->blockSize = 256u << (blockCode - 8u); break;
        }

        switch (rateCode) {
        case 0u: fh->sampleRate = info.sampleRate; break;
        case 1u: fh->sampleRate = 88200u; break;
        case 2u: fh->sampleRate = 176400u; break;
        case 3u: fh->sampleRate = 192000u; break;
        case 4u: fh->sampleRate = 8000u; break;
        case 5u: fh->sampleRate = 16000u; break;
        case 6u: fh->sampleRate = 22050u; break;
        case 7u: fh->sampleRate = 24000u; break;
        case 8u: fh->sampleRate = 32000u; break;
        case 9u: fh->sampleRate = 44100u; break;
        case 10u: fh->sampleRate = 48000u; break;
        case 11u: fh->sampleRate = 96000u; break;
        case 12u: if (!in.bits(8, &v)) return FlacDecodeResult::Malformed; fh->sampleRate = (std::uint32_t)v * 1000u; break;
        case 13u: if (!in.bits(16, &v)) return FlacDecodeResult::Malformed; fh->sampleRate = (std::uint32_t)v; break;
        case 14u: if (!in.bits(16, &v)) return FlacDecodeResult::Malformed; fh->sampleRate = (std::uint32_t)v * 10u; break;
        default: return FlacDecodeResult::Malformed;
        }
        if (fh->sampleRate == 0u) fh->sampleRate = info.sampleRate;

        if (chanCode <= 7u) {
            fh->channels = (std::uint32_t)chanCode + 1u;
            fh->mode = 0u;
        } else if (chanCode <= 10u) {
            fh->channels = 2u;
            fh->mode = (std::uint32_t)chanCode - 7u;
            fh->side = true;
        } else {
            return FlacDecodeResult::Malformed;
        }
        if (fh->mode == 1u) fh->sideChannel = 1u;   /* left/side */
        if (fh->mode == 2u) fh->sideChannel = 0u;   /* side/right */
        if (fh->mode == 3u) fh->sideChannel = 1u;   /* mid/side */

        switch (sizeCode) {
        case 0u: fh->bitsPerSample = info.bitsPerSample; break;
        case 1u: fh->bitsPerSample = 8u; break;
        case 2u: fh->bitsPerSample = 12u; break;
        case 4u: fh->bitsPerSample = 16u; break;
        case 5u: fh->bitsPerSample = 20u; break;
        case 6u: fh->bitsPerSample = 24u; break;
        case 7u: fh->bitsPerSample = 32u; break;
        default: return FlacDecodeResult::Malformed;
        }
        if (fh->bitsPerSample == 0u) return FlacDecodeResult::Malformed;
        if (fh->channels != info.channels && info.channels != 0u)
            return FlacDecodeResult::Malformed;
        std::uint64_t crcByte;
        if (!in.bits(8, &crcByte)) return FlacDecodeResult::Malformed;
        return FlacDecodeResult::Ok;
    }

    static FlacDecodeResult subframe(Reader& in, std::uint32_t blockSize,
                                     std::uint32_t bps, std::int32_t* out) noexcept {
        std::uint64_t pad, type, wasted = 0u;
        if (!in.bits(1, &pad) || pad != 0u) return FlacDecodeResult::Malformed;
        if (!in.bits(6, &type)) return FlacDecodeResult::Malformed;
        std::uint64_t hasWasted;
        if (!in.bits(1, &hasWasted)) return FlacDecodeResult::Malformed;
        if (hasWasted) {
            std::uint64_t zeros = 0u, bit;
            do {
                if (!in.bits(1, &bit)) return FlacDecodeResult::Malformed;
                if (!bit) ++zeros;
            } while (!bit && zeros < 32u);
            wasted = zeros + 1u;
            if (wasted >= bps) return FlacDecodeResult::Malformed;
        }
        const std::uint32_t effective = bps - (std::uint32_t)wasted;
        FlacDecodeResult r = FlacDecodeResult::Ok;
        if (type == 0u) {
            std::int64_t value;
            if (!in.sbits(effective, &value)) return FlacDecodeResult::Malformed;
            for (std::uint32_t i = 0u; i < blockSize; ++i) out[i] = (std::int32_t)value;
        } else if (type == 1u) {
            for (std::uint32_t i = 0u; i < blockSize; ++i) {
                std::int64_t value;
                if (!in.sbits(effective, &value)) return FlacDecodeResult::Malformed;
                out[i] = (std::int32_t)value;
            }
        } else if ((type & 0x38u) == 0x08u && (type & 0x07u) <= 4u) {
            const std::uint32_t order = (std::uint32_t)(type & 0x07u);
            r = fixed(in, blockSize, effective, order, out);
        } else if ((type & 0x20u) != 0u) {
            r = lpc(in, blockSize, effective, (std::uint32_t)(type & 0x1Fu) + 1u, out);
        } else {
            return FlacDecodeResult::Unsupported;
        }
        if (r != FlacDecodeResult::Ok) return r;
        if (wasted != 0u)
            for (std::uint32_t i = 0u; i < blockSize; ++i)
                out[i] = (std::int32_t)((std::uint32_t)out[i] << wasted);
        return FlacDecodeResult::Ok;
    }

    static FlacDecodeResult fixed(Reader& in, std::uint32_t blockSize, std::uint32_t bps,
                                  std::uint32_t order, std::int32_t* out) noexcept {
        if (order > blockSize) return FlacDecodeResult::Malformed;
        for (std::uint32_t i = 0u; i < order; ++i) {
            std::int64_t value;
            if (!in.sbits(bps, &value)) return FlacDecodeResult::Malformed;
            out[i] = (std::int32_t)value;
        }
        if (!residual(in, blockSize, order, out)) return FlacDecodeResult::Malformed;
        for (std::uint32_t i = order; i < blockSize; ++i) {
            const std::int64_t s1 = out[i - 1u];
            const std::int64_t s2 = order >= 2u ? out[i - 2u] : 0;
            const std::int64_t s3 = order >= 3u ? out[i - 3u] : 0;
            const std::int64_t s4 = order >= 4u ? out[i - 4u] : 0;
            std::int64_t prediction = 0;
            switch (order) {
            case 0u: prediction = 0; break;
            case 1u: prediction = s1; break;
            case 2u: prediction = 2 * s1 - s2; break;
            case 3u: prediction = 3 * s1 - 3 * s2 + s3; break;
            default: prediction = 4 * s1 - 6 * s2 + 4 * s3 - s4; break;
            }
            out[i] = (std::int32_t)(static_cast<std::int64_t>(out[i]) + prediction);
        }
        return FlacDecodeResult::Ok;
    }

    static FlacDecodeResult lpc(Reader& in, std::uint32_t blockSize, std::uint32_t bps,
                                std::uint32_t order, std::int32_t* out) noexcept {
        if (order > blockSize) return FlacDecodeResult::Malformed;
        for (std::uint32_t i = 0u; i < order; ++i) {
            std::int64_t value;
            if (!in.sbits(bps, &value)) return FlacDecodeResult::Malformed;
            out[i] = (std::int32_t)value;
        }
        std::uint64_t precisionCode;
        if (!in.bits(4, &precisionCode) || precisionCode == 0xFu) return FlacDecodeResult::Malformed;
        const std::uint32_t precision = (std::uint32_t)precisionCode + 1u;
        std::int64_t shift;
        if (!in.sbits(5, &shift) || shift < 0) return FlacDecodeResult::Unsupported;
        std::int64_t coefficients[32];
        for (std::uint32_t j = 0u; j < order; ++j)
            if (!in.sbits(precision, &coefficients[j])) return FlacDecodeResult::Malformed;
        if (!residual(in, blockSize, order, out)) return FlacDecodeResult::Malformed;
        for (std::uint32_t i = order; i < blockSize; ++i) {
            std::int64_t sum = 0;
            for (std::uint32_t j = 0u; j < order; ++j)
                sum += coefficients[j] * static_cast<std::int64_t>(out[i - 1u - j]);
            out[i] = (std::int32_t)(static_cast<std::int64_t>(out[i]) + (sum >> shift));
        }
        return FlacDecodeResult::Ok;
    }

    /* Reads the partitioned Rice residual for samples [warmup, blockSize) into
     * out[warmup..].  The residual is stored in place before prediction. */
    static bool residual(Reader& in, std::uint32_t blockSize, std::uint32_t warmup,
                         std::int32_t* out) noexcept {
        std::uint64_t method, order;
        if (!in.bits(2, &method) || method > 1u) return false;
        if (!in.bits(4, &order)) return false;
        const std::uint32_t partitions = 1u << order;
        if (blockSize % partitions != 0u) return false;
        const std::uint32_t paramBits = method == 0u ? 4u : 5u;
        const std::uint64_t escape = method == 0u ? 0xFu : 0x1Fu;
        std::uint32_t index = warmup;
        for (std::uint32_t p = 0u; p < partitions; ++p) {
            const std::uint32_t count = (blockSize >> order) - (p == 0u ? warmup : 0u);
            if (p == 0u && warmup > (blockSize >> order)) return false;
            std::uint64_t param;
            if (!in.bits(paramBits, &param)) return false;
            if (param == escape) {
                std::uint64_t raw;
                if (!in.bits(5, &raw)) return false;
                for (std::uint32_t i = 0u; i < count; ++i) {
                    std::int64_t value;
                    if (!in.sbits((std::uint32_t)raw, &value)) return false;
                    out[index++] = (std::int32_t)value;
                }
            } else {
                for (std::uint32_t i = 0u; i < count; ++i) {
                    std::uint64_t q = 0u;
                    std::uint64_t bit;
                    do {
                        if (!in.bits(1, &bit)) return false;
                        if (!bit) ++q;
                    } while (!bit && q < (1u << 24));
                    if (q >= (1u << 24)) return false;
                    std::uint64_t low = 0u;
                    if (param != 0u && !in.bits((std::uint32_t)param, &low)) return false;
                    const std::uint64_t u = (q << param) | low;
                    const std::int64_t value = static_cast<std::int64_t>(u >> 1) ^
                                               -static_cast<std::int64_t>(u & 1u);
                    out[index++] = (std::int32_t)value;
                }
            }
        }
        return true;
    }

    static void decorrelate(const FrameHeader& fh, std::int32_t* channel[kMaxChannels]) noexcept {
        if (fh.mode == 0u) return;
        const std::uint32_t n = fh.blockSize;
        for (std::uint32_t i = 0u; i < n; ++i) {
            std::int64_t a = channel[0][i];
            std::int64_t b = channel[1][i];
            std::int64_t left = 0, right = 0;
            if (fh.mode == 1u) {            /* left/side */
                left = a; right = a - b;
            } else if (fh.mode == 2u) {     /* side/right */
                left = a + b; right = b;
            } else {                        /* mid/side */
                const std::int64_t mid = (a << 1) | (b & 1);
                left = (mid + b) >> 1;
                right = (mid - b) >> 1;
            }
            channel[0][i] = (std::int32_t)left;
            channel[1][i] = (std::int32_t)right;
        }
    }

};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_FLAC_DECODE_HPP