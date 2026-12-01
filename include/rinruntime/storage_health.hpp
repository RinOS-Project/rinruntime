/* SPDX-License-Identifier: MIT */
/* Backend-independent decoders for storage health log pages.
 * Device owners read the raw pages; this header only interprets bytes.
 * Every decoder is bounded and rejects short buffers instead of guessing. */
#ifndef RINRUNTIME_STORAGE_HEALTH_HPP
#define RINRUNTIME_STORAGE_HEALTH_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

/* NVMe SMART / Health Information log page (log identifier 02h), 512 bytes,
 * NVMe base specification 1.4 section 5.14.1.2. */
struct NvmeHealthInfo final {
    static constexpr std::size_t kPageSize = 512u;

    std::uint8_t criticalWarning = 0u;
    /* Composite temperature converted from Kelvin to degrees Celsius. */
    std::int32_t temperatureCelsius = 0;
    std::uint8_t availableSparePercent = 0u;
    std::uint8_t availableSpareThresholdPercent = 0u;
    /* Vendor-estimated wear; may exceed 100 on some devices. */
    std::uint8_t percentageUsed = 0u;
    /* Data units are 1000 * 512-byte units per the specification. */
    std::uint64_t dataUnitsRead = 0u;
    std::uint64_t dataUnitsWritten = 0u;
    std::uint64_t powerOnHours = 0u;
    std::uint64_t unsafeShutdowns = 0u;
    std::uint64_t mediaAndDataIntegrityErrors = 0u;
    std::uint64_t errorInformationLogEntries = 0u;

    bool criticalSpare() const noexcept { return (criticalWarning & 0x01u) != 0u; }
    bool criticalTemperature() const noexcept { return (criticalWarning & 0x02u) != 0u; }
    bool reliabilityDegraded() const noexcept { return (criticalWarning & 0x04u) != 0u; }
    bool readOnly() const noexcept { return (criticalWarning & 0x08u) != 0u; }
    bool volatileBackupFailed() const noexcept { return (criticalWarning & 0x10u) != 0u; }
};

namespace detail {

constexpr std::uint16_t readLe16(const std::uint8_t* bytes) noexcept {
    return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
}

constexpr std::uint32_t readLe32(const std::uint8_t* bytes) noexcept {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

constexpr std::uint64_t readLe64(const std::uint8_t* bytes) noexcept {
    return static_cast<std::uint64_t>(readLe32(bytes)) |
           (static_cast<std::uint64_t>(readLe32(bytes + 4)) << 32);
}

/* A 128-bit little-endian counter is saturated at 64 bits. */
constexpr std::uint64_t readLe128Saturated(const std::uint8_t* bytes) noexcept {
    const std::uint64_t low = readLe64(bytes);
    const std::uint64_t high = readLe64(bytes + 8);
    return high != 0u ? UINT64_MAX : low;
}

} // namespace detail

/* Returns false if the buffer is too short or the composite temperature is
 * outside the range the specification can express meaningfully. */
inline bool decodeNvmeHealthInfo(const std::uint8_t* page, std::size_t size,
                                 NvmeHealthInfo& out) noexcept {
    if (page == nullptr || size < NvmeHealthInfo::kPageSize) return false;
    const std::uint16_t kelvin = detail::readLe16(page + 1);
    if (kelvin == 0u) return false;
    NvmeHealthInfo info;
    info.criticalWarning = page[0];
    info.temperatureCelsius = static_cast<std::int32_t>(kelvin) - 273;
    info.availableSparePercent = page[3];
    info.availableSpareThresholdPercent = page[4];
    info.percentageUsed = page[5];
    info.dataUnitsRead = detail::readLe128Saturated(page + 32);
    info.dataUnitsWritten = detail::readLe128Saturated(page + 48);
    info.powerOnHours = detail::readLe128Saturated(page + 128);
    info.unsafeShutdowns = detail::readLe128Saturated(page + 144);
    info.mediaAndDataIntegrityErrors = detail::readLe128Saturated(page + 160);
    info.errorInformationLogEntries = detail::readLe128Saturated(page + 176);
    out = info;
    return true;
}

/* ATA SMART attribute page as returned by SMART READ DATA: a 2-byte revision
 * followed by 30 twelve-byte entries, and 512 bytes total. */
struct AtaSmartSummary final {
    static constexpr std::size_t kPageSize = 512u;
    static constexpr std::size_t kEntryCount = 30u;

    bool temperaturePresent = false;
    std::int32_t temperatureCelsius = 0;
    bool reallocatedSectorsPresent = false;
    std::uint64_t reallocatedSectors = 0u;
    bool powerOnHoursPresent = false;
    std::uint64_t powerOnHours = 0u;
    bool pendingSectorsPresent = false;
    std::uint64_t pendingSectors = 0u;
    bool uncorrectableSectorsPresent = false;
    std::uint64_t uncorrectableSectors = 0u;
};

/* Attribute IDs per the common ATA SMART convention. Raw values are read from
 * the low 32 bits; the temperature raw value uses its low byte. */
inline bool decodeAtaSmartSummary(const std::uint8_t* page, std::size_t size,
                                  AtaSmartSummary& out) noexcept {
    if (page == nullptr || size < AtaSmartSummary::kPageSize) return false;
    AtaSmartSummary summary;
    for (std::size_t entry = 0u; entry < AtaSmartSummary::kEntryCount; ++entry) {
        const std::uint8_t* record = page + 2u + entry * 12u;
        const std::uint8_t id = record[0];
        if (id == 0u) continue;
        const std::uint64_t raw = detail::readLe32(record + 5);
        switch (id) {
        case 5:
            summary.reallocatedSectorsPresent = true;
            summary.reallocatedSectors = raw;
            break;
        case 9:
            summary.powerOnHoursPresent = true;
            summary.powerOnHours = raw;
            break;
        case 194:
        case 190:
            if (!summary.temperaturePresent) {
                summary.temperaturePresent = true;
                summary.temperatureCelsius = static_cast<std::int32_t>(record[5]);
            }
            break;
        case 197:
            summary.pendingSectorsPresent = true;
            summary.pendingSectors = raw;
            break;
        case 198:
            summary.uncorrectableSectorsPresent = true;
            summary.uncorrectableSectors = raw;
            break;
        default:
            break;
        }
    }
    out = summary;
    return true;
}

} // namespace RinRuntime

#endif /* RINRUNTIME_STORAGE_HEALTH_HPP */
