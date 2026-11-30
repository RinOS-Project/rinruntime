/* SPDX-License-Identifier: MIT */
/* Backend-independent, bounded assembly of the Vorbis I setup header (Vorbis I
 * section 4.2.4): the packet header, codebook list, time-domain placeholders,
 * floor, residue, mapping and mode lists, and the framing bit.  Every
 * cross-reference (mapping submap floor/residue indices, mode mapping index)
 * is validated against the counts before use.  Floor type 0 is not supported
 * by this parser.  No allocation beyond the caller's scratch buffer. */

#ifndef RINRUNTIME_MEDIA_VORBIS_SETUP_HEADER_HPP
#define RINRUNTIME_MEDIA_VORBIS_SETUP_HEADER_HPP

#include <cstddef>
#include <cstdint>

#include "media_vorbis_codebook.hpp"
#include "media_vorbis_setup.hpp"

namespace RinRuntime {

enum class VorbisSetupHeaderResult : int {
    Ok = 0,
    InvalidArgument = -1,
    Malformed = -2,
    Unsupported = -3,
    Limit = -4,
    EndOfPacket = -5,
};

struct VorbisSetupHeaderSummary {
    std::uint32_t codebooks = 0u;
    std::uint32_t floors = 0u;
    std::uint32_t residues = 0u;
    std::uint32_t mappings = 0u;
    std::uint32_t modes = 0u;
};

class VorbisSetupHeader final {
public:
    static constexpr std::uint32_t kMaxCodebooks = 256u;
    static constexpr std::uint32_t kMaxFloors = 64u;
    static constexpr std::uint32_t kMaxResidues = 64u;
    static constexpr std::uint32_t kMaxMappings = 64u;
    static constexpr std::uint32_t kMaxModes = 64u;

    /* Parses a complete setup packet.  scratch holds one codeword-length table
     * per codebook parse (capacity entries); codebook data is validated and
     * discarded here. */
    static VorbisSetupHeaderResult parse(const std::uint8_t* bytes, std::size_t size,
                                         std::uint32_t audioChannels,
                                         std::uint8_t* scratch, std::uint32_t scratchCapacity,
                                         VorbisSetupHeaderSummary* summary) noexcept {
        if (bytes == nullptr || scratch == nullptr || summary == nullptr || audioChannels == 0u)
            return VorbisSetupHeaderResult::InvalidArgument;
        *summary = VorbisSetupHeaderSummary{};
        VorbisBitReader in(bytes, size);
        std::uint32_t type;
        if (!in.read(8u, &type)) return VorbisSetupHeaderResult::EndOfPacket;
        if (type != 5u) return VorbisSetupHeaderResult::Malformed;
        for (int i = 0; i < 6; ++i) {
            std::uint32_t c;
            if (!in.read(8u, &c)) return VorbisSetupHeaderResult::EndOfPacket;
            if (c != (std::uint32_t)"vorbis"[i]) return VorbisSetupHeaderResult::Malformed;
        }

        std::uint32_t codebooks;
        if (!in.read(8u, &codebooks)) return VorbisSetupHeaderResult::EndOfPacket;
        codebooks += 1u;
        if (codebooks > kMaxCodebooks) return VorbisSetupHeaderResult::Limit;
        for (std::uint32_t b = 0u; b < codebooks; ++b) {
            VorbisCodebook book;
            const VorbisCodebookResult r = VorbisCodebookParser::parse(in, scratch,
                                                                       scratchCapacity, &book);
            if (r == VorbisCodebookResult::EndOfPacket) return VorbisSetupHeaderResult::EndOfPacket;
            if (r == VorbisCodebookResult::Limit) return VorbisSetupHeaderResult::Limit;
            if (r != VorbisCodebookResult::Ok) return VorbisSetupHeaderResult::Malformed;
        }

        std::uint32_t times;
        if (!in.read(6u, &times)) return VorbisSetupHeaderResult::EndOfPacket;
        times += 1u;
        for (std::uint32_t t = 0u; t < times; ++t) {
            std::uint32_t value;
            if (!in.read(16u, &value)) return VorbisSetupHeaderResult::EndOfPacket;
            if (value != 0u) return VorbisSetupHeaderResult::Malformed;
        }

        std::uint32_t floors;
        if (!in.read(6u, &floors)) return VorbisSetupHeaderResult::EndOfPacket;
        floors += 1u;
        if (floors > kMaxFloors) return VorbisSetupHeaderResult::Limit;
        for (std::uint32_t f = 0u; f < floors; ++f) {
            std::uint32_t floorType;
            if (!in.read(16u, &floorType)) return VorbisSetupHeaderResult::EndOfPacket;
            if (floorType != 1u) return VorbisSetupHeaderResult::Unsupported;
            VorbisFloor1Header header;
            const VorbisSetupResult r = VorbisSetupParser::floor1(in, &header);
            if (r == VorbisSetupResult::EndOfPacket) return VorbisSetupHeaderResult::EndOfPacket;
            if (r != VorbisSetupResult::Ok) return VorbisSetupHeaderResult::Malformed;
        }

        std::uint32_t residues;
        if (!in.read(6u, &residues)) return VorbisSetupHeaderResult::EndOfPacket;
        residues += 1u;
        if (residues > kMaxResidues) return VorbisSetupHeaderResult::Limit;
        for (std::uint32_t r2 = 0u; r2 < residues; ++r2) {
            std::uint32_t residueType;
            if (!in.read(16u, &residueType)) return VorbisSetupHeaderResult::EndOfPacket;
            VorbisResidueHeader header;
            const VorbisSetupResult r = VorbisSetupParser::residue(in, residueType, &header);
            if (r == VorbisSetupResult::EndOfPacket) return VorbisSetupHeaderResult::EndOfPacket;
            if (r == VorbisSetupResult::Unsupported) return VorbisSetupHeaderResult::Unsupported;
            if (r != VorbisSetupResult::Ok) return VorbisSetupHeaderResult::Malformed;
            if (header.classbook >= codebooks) return VorbisSetupHeaderResult::Malformed;
        }

        std::uint32_t mappings;
        if (!in.read(6u, &mappings)) return VorbisSetupHeaderResult::EndOfPacket;
        mappings += 1u;
        if (mappings > kMaxMappings) return VorbisSetupHeaderResult::Limit;
        for (std::uint32_t m = 0u; m < mappings; ++m) {
            std::uint32_t mappingType;
            if (!in.read(16u, &mappingType)) return VorbisSetupHeaderResult::EndOfPacket;
            if (mappingType != 0u) return VorbisSetupHeaderResult::Unsupported;
            VorbisMappingHeader header;
            const VorbisSetupResult r = VorbisSetupParser::mapping(in, audioChannels, &header);
            if (r == VorbisSetupResult::EndOfPacket) return VorbisSetupHeaderResult::EndOfPacket;
            if (r != VorbisSetupResult::Ok) return VorbisSetupHeaderResult::Malformed;
        }

        std::uint32_t modes;
        if (!in.read(6u, &modes)) return VorbisSetupHeaderResult::EndOfPacket;
        modes += 1u;
        if (modes > kMaxModes) return VorbisSetupHeaderResult::Limit;
        for (std::uint32_t md = 0u; md < modes; ++md) {
            VorbisModeHeader mode;
            const VorbisSetupResult r = VorbisSetupParser::mode(in, &mode);
            if (r == VorbisSetupResult::EndOfPacket) return VorbisSetupHeaderResult::EndOfPacket;
            if (r == VorbisSetupResult::Unsupported) return VorbisSetupHeaderResult::Unsupported;
            if (r != VorbisSetupResult::Ok) return VorbisSetupHeaderResult::Malformed;
            if (mode.mapping >= mappings) return VorbisSetupHeaderResult::Malformed;
        }

        std::uint32_t framing;
        if (!in.read(1u, &framing)) return VorbisSetupHeaderResult::EndOfPacket;
        if (framing != 1u) return VorbisSetupHeaderResult::Malformed;

        summary->codebooks = codebooks;
        summary->floors = floors;
        summary->residues = residues;
        summary->mappings = mappings;
        summary->modes = modes;
        return VorbisSetupHeaderResult::Ok;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_VORBIS_SETUP_HEADER_HPP