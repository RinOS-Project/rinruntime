/* SPDX-License-Identifier: MIT */
/* Durable first-run setup state and restart decisions.  The storage owner
 * reads and writes the record atomically; this header decides what the boot
 * path may show and which transitions are legal. */
#ifndef RINRUNTIME_SETUP_STATE_HPP
#define RINRUNTIME_SETUP_STATE_HPP

#include <cstdint>

namespace RinRuntime {

/* What the durable store currently says.  `recordValid` is false when the
 * store could not be verified (torn write, checksum failure, power loss). */
struct SetupRecord final {
    bool recordValid = false;
    /* Number of administrator accounts the store has committed. */
    std::uint32_t adminCount = 0u;
    bool requiredSettingsComplete = false;
    bool setupComplete = false;

    /* Completion requires an administrator and the required settings. */
    bool consistent() const noexcept {
        if (!setupComplete)
            return adminCount <= 1u && (!requiredSettingsComplete || adminCount == 1u);
        return adminCount == 1u && requiredSettingsComplete;
    }
};

enum class SetupBootAction : std::uint8_t {
    /* Show first-run setup: no administrator exists yet. */
    CreateAdministrator = 0,
    /* Administrator exists; setup continues at the missing required step. */
    ResumeRequiredSettings = 1,
    /* Setup is complete; the desktop is shown only after login. */
    ShowLogin = 2,
    /* Setup runs from volatile live media; results cannot be made durable. */
    SetupVolatileWithWarning = 3,
    /* The store is corrupt or inconsistent.  Never show the desktop. */
    RepairRequired = 4,
};

/* Decide the boot path from the verified durable record.  `volatileMedia` is
 * true for a live image whose writes do not survive reboot. */
inline SetupBootAction decideSetupBoot(const SetupRecord& record,
                                       bool volatileMedia) noexcept {
    if (!record.recordValid || !record.consistent())
        return SetupBootAction::RepairRequired;
    if (volatileMedia) {
        /* Setup may proceed to show the flow, but nothing is persisted. */
        return record.setupComplete ? SetupBootAction::ShowLogin
                                    : SetupBootAction::SetupVolatileWithWarning;
    }
    if (record.setupComplete) return SetupBootAction::ShowLogin;
    if (record.adminCount == 0u) return SetupBootAction::CreateAdministrator;
    return SetupBootAction::ResumeRequiredSettings;
}

enum class SetupEvent : std::uint8_t {
    AdministratorCreated = 0,
    RequiredSettingsSaved = 1,
    SetupFinished = 2,
};

enum class SetupTransitionResult : std::uint8_t {
    Committed = 0,
    /* The durable write failed; the previous record remains authoritative. */
    WriteFailed = 1,
    /* The event is not legal in the current state; nothing is written. */
    Rejected = 2,
};

/* Computes the record to commit.  A failed write (writeSucceeded == false)
 * leaves `record` unchanged, so a power cut can never half-apply a step. */
inline SetupTransitionResult applySetupEvent(SetupRecord& record, SetupEvent event,
                                             bool writeSucceeded) noexcept {
    if (!record.recordValid || !record.consistent())
        return SetupTransitionResult::Rejected;
    SetupRecord next = record;
    switch (event) {
    case SetupEvent::AdministratorCreated:
        /* Only the first administrator may be created; a duplicate is refused. */
        if (record.setupComplete || record.adminCount != 0u)
            return SetupTransitionResult::Rejected;
        next.adminCount = 1u;
        break;
    case SetupEvent::RequiredSettingsSaved:
        if (record.setupComplete || record.adminCount != 1u)
            return SetupTransitionResult::Rejected;
        next.requiredSettingsComplete = true;
        break;
    case SetupEvent::SetupFinished:
        if (record.setupComplete || record.adminCount != 1u ||
            !record.requiredSettingsComplete)
            return SetupTransitionResult::Rejected;
        next.setupComplete = true;
        break;
    }
    if (!writeSucceeded) return SetupTransitionResult::WriteFailed;
    record = next;
    return SetupTransitionResult::Committed;
}

} // namespace RinRuntime

#endif /* RINRUNTIME_SETUP_STATE_HPP */
