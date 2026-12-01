/* SPDX-License-Identifier: MIT */
/* Backend-independent decision for automatic timezone selection.
 * The location provider, permission store and timezone database are owned by
 * services; this header only decides which source may be applied. */
#ifndef RINRUNTIME_AUTO_TIMEZONE_POLICY_HPP
#define RINRUNTIME_AUTO_TIMEZONE_POLICY_HPP

#include <cstdint>

namespace RinRuntime {

/* A location fix as reported by a provider owner.  Providers that cannot
 * authenticate their source must report trusted == false. */
struct AutoTimezoneLocationFix final {
    bool present = false;
    bool trustedProvider = false;
    std::int64_t observedAtEpochSeconds = 0;
};

struct AutoTimezonePolicyInput final {
    /* The user's own timezone choice always wins over automatic selection. */
    bool userOverride = false;
    /* Location permission grant for this user, checked by the permission owner. */
    bool locationPermissionGranted = false;
    AutoTimezoneLocationFix fix{};
    std::int64_t nowEpochSeconds = 0;
    /* Freshness bound: a fix older than this is stale. */
    std::int64_t maxFixAgeSeconds = 0;
    /* Zone derived from an earlier trusted fix and stored for offline use. */
    bool offlineCachedZonePresent = false;
};

enum class AutoTimezoneDecision : std::uint8_t {
    /* Keep the user's chosen zone; automatic selection does not run. */
    UseUserOverride,
    /* Automatic selection is off because location permission is not granted. */
    Disabled,
    /* A present, trusted, fresh fix may select the zone. */
    ApplyFreshFix,
    /* No usable fix, but an earlier trusted zone is kept for offline use. */
    UseOfflineCache,
    /* No trusted, fresh fix and no cache: do not guess a region. */
    Hold,
};

/* Future-dated fixes are rejected rather than treated as fresh. */
constexpr bool autoTimezoneFixUsable(const AutoTimezonePolicyInput& input) noexcept {
    if (!input.fix.present || !input.fix.trustedProvider) return false;
    if (input.maxFixAgeSeconds <= 0) return false;
    if (input.fix.observedAtEpochSeconds > input.nowEpochSeconds) return false;
    const std::int64_t age = input.nowEpochSeconds - input.fix.observedAtEpochSeconds;
    return age <= input.maxFixAgeSeconds;
}

constexpr AutoTimezoneDecision decideAutoTimezone(const AutoTimezonePolicyInput& input) noexcept {
    if (input.userOverride) return AutoTimezoneDecision::UseUserOverride;
    if (!input.locationPermissionGranted) return AutoTimezoneDecision::Disabled;
    if (autoTimezoneFixUsable(input)) return AutoTimezoneDecision::ApplyFreshFix;
    if (input.offlineCachedZonePresent) return AutoTimezoneDecision::UseOfflineCache;
    return AutoTimezoneDecision::Hold;
}

/* Only a fresh trusted fix may change the zone to a newly inferred one. */
constexpr bool autoTimezoneMayInferNewZone(AutoTimezoneDecision decision) noexcept {
    return decision == AutoTimezoneDecision::ApplyFreshFix;
}

} // namespace RinRuntime

#endif /* RINRUNTIME_AUTO_TIMEZONE_POLICY_HPP */
