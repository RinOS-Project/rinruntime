/* SPDX-License-Identifier: MIT */
/* Backend-independent precedence model for user, administrator and hardware
 * controlled settings.  Storage and privileged mutation belong to the
 * privileged settings service; this header decides what a value means. */
#ifndef RINRUNTIME_SETTING_AUTHORITY_HPP
#define RINRUNTIME_SETTING_AUTHORITY_HPP

#include <cstdint>
#include <optional>

namespace RinRuntime {

/* Strongest authority first.  A hardware-enforced state cannot be overridden
 * by policy or by the user, because the device reports it as forced. */
enum class SettingAuthority : std::uint8_t {
    UserChoice = 0,
    AdminPolicy = 1,
    HardwareEnforced = 2,
};

template <typename T>
struct SettingLayers final {
    /* The user's stored choice, if any. */
    std::optional<T> userChoice;
    /* A value set by an administrator policy, if any.  Locked policy values
     * are not editable by the user. */
    std::optional<T> adminPolicy;
    /* A forced value reported by hardware or firmware, if any. */
    std::optional<T> hardwareForced;
    T defaultValue{};
};

template <typename T>
struct EffectiveSetting final {
    T value{};
    SettingAuthority source = SettingAuthority::UserChoice;
    /* True when a user-level write is allowed to change the effective value.
     * A user write is still stored, but takes effect only when nothing above
     * the user layer is in force. */
    bool userEditable = true;
};

/* Precedence: hardware forced, then administrator policy, then user choice,
 * then the default.  Lower layers are kept so a removed policy restores the
 * user's own choice. */
template <typename T>
EffectiveSetting<T> resolveSetting(const SettingLayers<T>& layers) noexcept {
    EffectiveSetting<T> result;
    if (layers.hardwareForced) {
        result.value = *layers.hardwareForced;
        result.source = SettingAuthority::HardwareEnforced;
        result.userEditable = false;
        return result;
    }
    if (layers.adminPolicy) {
        result.value = *layers.adminPolicy;
        result.source = SettingAuthority::AdminPolicy;
        result.userEditable = false;
        return result;
    }
    if (layers.userChoice) {
        result.value = *layers.userChoice;
        result.source = SettingAuthority::UserChoice;
        result.userEditable = true;
        return result;
    }
    result.value = layers.defaultValue;
    result.source = SettingAuthority::UserChoice;
    result.userEditable = true;
    return result;
}

enum class SettingWriteDecision : std::uint8_t {
    /* The user may store the choice and it will take effect now. */
    Apply,
    /* The user may store the choice, but a higher layer keeps the effective value. */
    StoredButOverridden,
    /* Only a privileged administrator may change this layer. */
    RequiresAdministrator,
    /* Hardware forces the value; no software layer can change it. */
    Forbidden,
};

/* Decide what a write from the given caller does.  `callerIsAdministrator`
 * must come from the authenticated privileged session, not from the GUI. */
template <typename T>
SettingWriteDecision decideSettingWrite(const SettingLayers<T>& layers,
                                        bool callerIsAdministrator,
                                        bool targetsAdminLayer) noexcept {
    if (layers.hardwareForced)
        return SettingWriteDecision::Forbidden;
    if (targetsAdminLayer)
        return callerIsAdministrator ? SettingWriteDecision::Apply
                                     : SettingWriteDecision::RequiresAdministrator;
    if (layers.adminPolicy)
        return SettingWriteDecision::StoredButOverridden;
    return SettingWriteDecision::Apply;
}

} // namespace RinRuntime

#endif /* RINRUNTIME_SETTING_AUTHORITY_HPP */
