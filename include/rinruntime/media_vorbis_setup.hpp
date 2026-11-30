/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded Vorbis I setup sub-header parsing (Vorbis I
 * sections 3.2.2 to 4.2.4): floor type 1 header, residue header (types 0..2),
 * mapping header (type 0), and mode header.  All counts are validated against
 * the caller's capacities before any array is touched.  Values are returned in
 * caller-owned structures; the parser never allocates. */

#ifndef RINRUNTIME_MEDIA_VORBIS_SETUP_HPP
#define RINRUNTIME_MEDIA_VORBIS_SETUP_HPP

#include <cstddef>
#include <cstdint>

#include "media_vorbis_codebook.hpp"

namespace RinRuntime {

enum class VorbisSetupResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Unsupported = -3,
    Limit = -4,
    EndOfPacket = -5,
};

struct VorbisFloor1Header {
    std::uint32_t partitions = 0u;
    std::uint32_t maximumClass = 0u;
    std::uint32_t multiplier = 0u;
    std::uint32_t valueCount = 0u;      /* total X list entries, including the two fixed ones */
};

struct VorbisResidueHeader {
    std::uint32_t type = 0u;
    std::uint32_t begin = 0u;
    std::uint32_t end = 0u;
    std::uint32_t partitionSize = 0u;
    std::uint32_t classifications = 0u;
    std::uint32_t classbook = 0u;
};

struct VorbisMappingHeader {
    std::uint32_t submaps = 0u;
    std::uint32_t couplingSteps = 0u;
};

struct VorbisModeHeader {
    bool blockFlag = false;
    std::uint32_t mapping = 0u;
};

class VorbisSetupParser final {
public:
    static constexpr std::uint32_t kMaxPartitions = 32u;
    static constexpr std::uint32_t kMaxClasses = 16u;
    static constexpr std::uint32_t kMaxCouplingSteps = 256u;
    static constexpr std::uint32_t kMaxSubmaps = 16u;

    /* Floor type 1.  The header is consumed; partition classes and X list
     * values are validated but not stored (the decode layer reads them). */
    static VorbisSetupResult floor1(VorbisBitReader& in, VorbisFloor1Header* out) noexcept {
        if (out == nullptr) return VorbisSetupResult::InvalidArgument;
        *out = VorbisFloor1Header{};
        std::uint32_t partitions;
        if (!in.read(5u, &partitions)) return VorbisSetupResult::EndOfPacket;
        if (partitions > kMaxPartitions) return VorbisSetupResult::Limit;
        std::uint32_t classes[kMaxPartitions];
        std::uint32_t maximum = 0u;
        for (std::uint32_t p = 0u; p < partitions; ++p) {
            if (!in.read(4u, &classes[p])) return VorbisSetupResult::EndOfPacket;
            if (classes[p] + 1u > maximum) maximum = classes[p] + 1u;
        }
        if (maximum > kMaxClasses) return VorbisSetupResult::Limit;
        std::uint32_t dimensions[kMaxClasses];
        for (std::uint32_t c = 0u; c < maximum; ++c) {
            std::uint32_t subclasses;
            if (!in.read(3u, &dimensions[c])) return VorbisSetupResult::EndOfPacket;
            dimensions[c] += 1u;
            if (!in.read(2u, &subclasses)) return VorbisSetupResult::EndOfPacket;
            if (subclasses != 0u) {
                std::uint32_t master;
                if (!in.read(8u, &master)) return VorbisSetupResult::EndOfPacket;
            }
            for (std::uint32_t j = 0u; j < (1u << subclasses); ++j) {
                std::uint32_t book;
                if (!in.read(8u, &book)) return VorbisSetupResult::EndOfPacket;
            }
        }
        std::uint32_t multiplier, rangeBits;
        if (!in.read(2u, &multiplier) || !in.read(4u, &rangeBits))
            return VorbisSetupResult::EndOfPacket;
        std::uint32_t values = 2u;
        for (std::uint32_t p = 0u; p < partitions; ++p) values += dimensions[classes[p]];
        for (std::uint32_t v = 0u; v < values; ++v) {
            std::uint32_t x;
            if (!in.read(rangeBits, &x)) return VorbisSetupResult::EndOfPacket;
        }
        out->partitions = partitions;
        out->maximumClass = maximum;
        out->multiplier = multiplier + 1u;
        out->valueCount = values;
        return VorbisSetupResult::Ok;
    }

    /* Residue types 0, 1 and 2 share one header layout. */
    static VorbisSetupResult residue(VorbisBitReader& in, std::uint32_t type,
                                     VorbisResidueHeader* out) noexcept {
        if (out == nullptr) return VorbisSetupResult::InvalidArgument;
        *out = VorbisResidueHeader{};
        if (type > 2u) return VorbisSetupResult::Unsupported;
        std::uint32_t begin, end, partitionSize, classifications, classbook;
        if (!in.read(24u, &begin) || !in.read(24u, &end) || !in.read(24u, &partitionSize) ||
            !in.read(6u, &classifications) || !in.read(8u, &classbook))
            return VorbisSetupResult::EndOfPacket;
        if (end < begin) return VorbisSetupResult::Malformed;
        out->type = type;
        out->begin = begin;
        out->end = end;
        out->partitionSize = partitionSize + 1u;
        out->classifications = classifications + 1u;
        out->classbook = classbook;
        /* Cascade: one entry per class; each class carries eight book slots. */
        std::uint32_t cascade[64];
        if (out->classifications > 64u) return VorbisSetupResult::Limit;
        for (std::uint32_t c = 0u; c < out->classifications; ++c) {
            std::uint32_t low, flag, high = 0u;
            if (!in.read(3u, &low) || !in.read(1u, &flag)) return VorbisSetupResult::EndOfPacket;
            if (flag) {
                if (!in.read(5u, &high)) return VorbisSetupResult::EndOfPacket;
            }
            cascade[c] = (high << 3) | low;
        }
        for (std::uint32_t c = 0u; c < out->classifications; ++c)
            for (std::uint32_t b = 0u; b < 8u; ++b)
                if (cascade[c] & (1u << b)) {
                    std::uint32_t book;
                    if (!in.read(8u, &book)) return VorbisSetupResult::EndOfPacket;
                }
        return VorbisSetupResult::Ok;
    }

    /* Mapping type 0.  audioChannels is needed to size the coupling fields. */
    static VorbisSetupResult mapping(VorbisBitReader& in, std::uint32_t audioChannels,
                                     VorbisMappingHeader* out) noexcept {
        if (out == nullptr || audioChannels == 0u) return VorbisSetupResult::InvalidArgument;
        *out = VorbisMappingHeader{};
        std::uint32_t submapsFlag;
        if (!in.read(1u, &submapsFlag)) return VorbisSetupResult::EndOfPacket;
        std::uint32_t submaps = 1u;
        if (submapsFlag) {
            std::uint32_t value;
            if (!in.read(4u, &value)) return VorbisSetupResult::EndOfPacket;
            submaps = value + 1u;
        }
        if (submaps > kMaxSubmaps) return VorbisSetupResult::Limit;
        std::uint32_t couplingFlag;
        if (!in.read(1u, &couplingFlag)) return VorbisSetupResult::EndOfPacket;
        std::uint32_t steps = 0u;
        if (couplingFlag) {
            std::uint32_t value;
            if (!in.read(8u, &value)) return VorbisSetupResult::EndOfPacket;
            steps = value + 1u;
            if (steps > kMaxCouplingSteps) return VorbisSetupResult::Limit;
            const std::uint32_t bits = VorbisCodebookParser::ilog(audioChannels - 1u);
            for (std::uint32_t s = 0u; s < steps; ++s) {
                std::uint32_t magnitude, angle;
                if (!in.read(bits, &magnitude) || !in.read(bits, &angle))
                    return VorbisSetupResult::EndOfPacket;
                if (magnitude == angle || magnitude >= audioChannels || angle >= audioChannels)
                    return VorbisSetupResult::Malformed;
            }
        }
        std::uint32_t reserved;
        if (!in.read(2u, &reserved) || reserved != 0u) return VorbisSetupResult::Malformed;
        if (submaps > 1u) {
            for (std::uint32_t c = 0u; c < audioChannels; ++c) {
                std::uint32_t mux;
                if (!in.read(4u, &mux)) return VorbisSetupResult::EndOfPacket;
                if (mux >= submaps) return VorbisSetupResult::Malformed;
            }
        }
        for (std::uint32_t s = 0u; s < submaps; ++s) {
            std::uint32_t unused, floor, residue;
            if (!in.read(8u, &unused) || !in.read(8u, &floor) || !in.read(8u, &residue))
                return VorbisSetupResult::EndOfPacket;
        }
        out->submaps = submaps;
        out->couplingSteps = steps;
        return VorbisSetupResult::Ok;
    }

    /* Mode header: block flag, window and transform types (must be zero in
     * Vorbis I), and the mapping index. */
    static VorbisSetupResult mode(VorbisBitReader& in, VorbisModeHeader* out) noexcept {
        if (out == nullptr) return VorbisSetupResult::InvalidArgument;
        *out = VorbisModeHeader{};
        std::uint32_t blockFlag, windowType, transformType, mapping;
        if (!in.read(1u, &blockFlag) || !in.read(16u, &windowType) ||
            !in.read(16u, &transformType) || !in.read(8u, &mapping))
            return VorbisSetupResult::EndOfPacket;
        if (windowType != 0u || transformType != 0u) return VorbisSetupResult::Unsupported;
        out->blockFlag = blockFlag != 0u;
        out->mapping = mapping;
        return VorbisSetupResult::Ok;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_VORBIS_SETUP_HPP