/* SPDX-License-Identifier: MIT */
/* Decision model for migrating System A/B from legacy slot sizes to the
 * 2 GiB layout.  The installer owner supplies verified facts; this header
 * chooses the single safe path or refuses.  It never touches a disk. */
#ifndef RINRUNTIME_SYSTEM_LAYOUT_MIGRATION_HPP
#define RINRUNTIME_SYSTEM_LAYOUT_MIGRATION_HPP

#include <cstdint>

namespace RinRuntime {

constexpr std::uint64_t kSystemSlotTargetBytes = std::uint64_t{2} * 1024u * 1024u * 1024u;

struct SystemLayoutMigrationFacts final {
    std::uint64_t currentSlotBytes = 0u;
    /* Contiguous free bytes directly after the data partition. */
    std::uint64_t contiguousFreeBytes = 0u;
    /* A power-loss-safe journal covers the grow operation. */
    bool journalAvailable = false;
    /* The new System image passed signature verification. */
    bool newImageSignatureValid = false;
    /* Verified user-data backup on device-registered, independent media.
     * Self-declared GPT GUIDs or virtual media must be reported as false. */
    bool verifiedIndependentBackup = false;
    bool oldBootloaderCompatible = false;
};

enum class SystemLayoutMigrationPlan : std::uint8_t {
    AlreadyCurrent = 0,
    /* Grow the slots in place, keeping the old slot live until validated. */
    GrowInPlace = 1,
    /* Explicit reinstall; user data is restored from the verified backup. */
    ReinstallWithBackup = 2,
    /* Refuse: keep the existing system untouched. */
    Refuse = 3,
};

enum class SystemLayoutRefusal : std::uint8_t {
    None = 0,
    SignatureInvalid = 1,
    BootloaderIncompatible = 2,
    NoJournalForInPlace = 3,
    InsufficientSpaceNoBackup = 4,
};

struct SystemLayoutMigrationDecision final {
    SystemLayoutMigrationPlan plan = SystemLayoutMigrationPlan::Refuse;
    SystemLayoutRefusal refusal = SystemLayoutRefusal::None;
    /* The old slot stays bootable until the new slot is validated. */
    bool keepOldSlotUntilValidated = true;
};

inline std::uint64_t systemLayoutGrowthRequired(std::uint64_t currentSlotBytes) noexcept {
    if (currentSlotBytes >= kSystemSlotTargetBytes) return 0u;
    /* Two slots must both reach the target size. */
    return 2u * (kSystemSlotTargetBytes - currentSlotBytes);
}

inline SystemLayoutMigrationDecision decideSystemLayoutMigration(
    const SystemLayoutMigrationFacts& facts) noexcept {
    SystemLayoutMigrationDecision decision;
    /* Never act on an unsigned image, whatever the layout. */
    if (!facts.newImageSignatureValid) {
        decision.refusal = SystemLayoutRefusal::SignatureInvalid;
        return decision;
    }
    if (facts.currentSlotBytes >= kSystemSlotTargetBytes) {
        decision.plan = SystemLayoutMigrationPlan::AlreadyCurrent;
        decision.keepOldSlotUntilValidated = false;
        return decision;
    }
    if (!facts.oldBootloaderCompatible) {
        decision.refusal = SystemLayoutRefusal::BootloaderIncompatible;
        return decision;
    }
    const std::uint64_t needed = systemLayoutGrowthRequired(facts.currentSlotBytes);
    if (facts.contiguousFreeBytes >= needed) {
        if (!facts.journalAvailable) {
            /* Without a journal a power cut mid-grow could lose the old slot. */
            if (facts.verifiedIndependentBackup) {
                decision.plan = SystemLayoutMigrationPlan::ReinstallWithBackup;
                return decision;
            }
            decision.refusal = SystemLayoutRefusal::NoJournalForInPlace;
            return decision;
        }
        decision.plan = SystemLayoutMigrationPlan::GrowInPlace;
        return decision;
    }
    if (facts.verifiedIndependentBackup) {
        decision.plan = SystemLayoutMigrationPlan::ReinstallWithBackup;
        return decision;
    }
    decision.refusal = SystemLayoutRefusal::InsufficientSpaceNoBackup;
    return decision;
}

} // namespace RinRuntime

#endif /* RINRUNTIME_SYSTEM_LAYOUT_MIGRATION_HPP */
