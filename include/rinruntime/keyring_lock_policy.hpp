/* SPDX-License-Identifier: MIT */
/* Backend-independent lock policy for a user's keyring.  The keyring owner
 * applies the returned actions; this header decides which transitions are
 * allowed, so the rules live in one place and can be tested on the host. */
#ifndef RINRUNTIME_KEYRING_LOCK_POLICY_HPP
#define RINRUNTIME_KEYRING_LOCK_POLICY_HPP

#include <cstdint>

namespace RinRuntime {

/* Locked: key material is retained but not usable until re-authentication.
 * Closed: key material is discarded and the keyring must be opened again. */
enum class KeyringState : std::uint8_t {
    Closed = 0,
    Locked = 1,
    Unlocked = 2,
};

enum class KeyringEvent : std::uint8_t {
    LoginAuthenticated = 0,
    ManualLock = 1,
    Suspend = 2,
    ResumeWithReauthentication = 3,
    ResumeWithoutReauthentication = 4,
    HibernateRequested = 5,
    Logout = 6,
};

enum class KeyringAction : std::uint8_t {
    None = 0,
    Unlock = 1,
    Lock = 2,
    /* Zeroise and drop key material; a later login reopens the keyring. */
    Close = 3,
};

struct KeyringTransition final {
    KeyringState next = KeyringState::Closed;
    KeyringAction action = KeyringAction::None;
    /* False when the event is not valid in the current state. */
    bool accepted = false;
};

/* Policy:
 *  - A successful login unlocks the keyring, from any state.
 *  - A manual lock or suspend locks an unlocked keyring; a closed keyring stays closed.
 *  - Resume unlocks only with fresh re-authentication; otherwise it stays locked.
 *  - Hibernate closes the keyring before the image is written, so no key
 *    material reaches the hibernation image.
 *  - Logout always closes the keyring.
 */
constexpr KeyringTransition keyringTransition(KeyringState current,
                                              KeyringEvent event) noexcept {
    switch (event) {
    case KeyringEvent::LoginAuthenticated:
        return {KeyringState::Unlocked, KeyringAction::Unlock, true};
    case KeyringEvent::ManualLock:
    case KeyringEvent::Suspend:
        if (current == KeyringState::Unlocked)
            return {KeyringState::Locked, KeyringAction::Lock, true};
        return {current, KeyringAction::None, current == KeyringState::Locked};
    case KeyringEvent::ResumeWithReauthentication:
        if (current == KeyringState::Locked)
            return {KeyringState::Unlocked, KeyringAction::Unlock, true};
        return {current, KeyringAction::None, false};
    case KeyringEvent::ResumeWithoutReauthentication:
        /* Resume without fresh authentication must never leave the keyring open. */
        if (current == KeyringState::Unlocked)
            return {KeyringState::Locked, KeyringAction::Lock, true};
        if (current == KeyringState::Locked)
            return {KeyringState::Locked, KeyringAction::None, true};
        return {current, KeyringAction::None, false};
    case KeyringEvent::HibernateRequested:
        return {KeyringState::Closed, KeyringAction::Close, true};
    case KeyringEvent::Logout:
        return {KeyringState::Closed, KeyringAction::Close, true};
    }
    return {current, KeyringAction::None, false};
}

} // namespace RinRuntime

#endif /* RINRUNTIME_KEYRING_LOCK_POLICY_HPP */
