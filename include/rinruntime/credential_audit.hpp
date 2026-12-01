/* SPDX-License-Identifier: MIT */
/* Privacy-preserving audit records for credential access decisions.
 * A record carries an event kind, a coarse reason code, and a caller-supplied
 * pseudonymous subject handle.  It never carries a name, path, secret, or
 * free text, so the log cannot leak credential material by construction. */
#ifndef RINRUNTIME_CREDENTIAL_AUDIT_HPP
#define RINRUNTIME_CREDENTIAL_AUDIT_HPP

#include <cstddef>
#include <cstdint>

namespace RinRuntime {

enum class CredentialAuditEvent : std::uint8_t {
    AccessGranted = 1,
    AccessDenied = 2,
    LockedDenied = 3,
};

enum class CredentialAuditReason : std::uint8_t {
    None = 0,
    NotAuthenticated = 1,
    PolicyForbidden = 2,
    KeyringLocked = 3,
    StaleGeneration = 4,
};

struct CredentialAuditRecord final {
    /* Monotonic per-log sequence; 0 is never used for a stored record. */
    std::uint64_t sequence = 0u;
    std::uint64_t timestampSeconds = 0u;
    /* Opaque pseudonym chosen by the caller; never a user name or path. */
    std::uint64_t subjectHandle = 0u;
    CredentialAuditEvent event = CredentialAuditEvent::AccessDenied;
    CredentialAuditReason reason = CredentialAuditReason::None;

    bool valid() const noexcept {
        if (sequence == 0u || subjectHandle == 0u) return false;
        if (event != CredentialAuditEvent::AccessGranted &&
            event != CredentialAuditEvent::AccessDenied &&
            event != CredentialAuditEvent::LockedDenied) return false;
        if (event == CredentialAuditEvent::AccessGranted)
            return reason == CredentialAuditReason::None;
        return reason != CredentialAuditReason::None;
    }
};

/* Bounded ring: the newest records are kept and the oldest are dropped.  The
 * dropped count is kept so a reader can see that the history has gaps. */
template <std::size_t Capacity>
class CredentialAuditLog final {
    static_assert(Capacity > 0u, "audit log needs storage");

public:
    /* Returns false for an invalid record; nothing is stored in that case. */
    bool append(CredentialAuditRecord record) noexcept {
        record.sequence = nextSequence_;
        if (!record.valid()) return false;
        if (count_ == Capacity) {
            ++dropped_;
        } else {
            ++count_;
        }
        records_[head_] = record;
        head_ = (head_ + 1u) % Capacity;
        ++nextSequence_;
        return true;
    }

    std::size_t size() const noexcept { return count_; }
    std::uint64_t dropped() const noexcept { return dropped_; }

    /* index 0 is the oldest retained record. */
    bool at(std::size_t index, CredentialAuditRecord& out) const noexcept {
        if (index >= count_) return false;
        const std::size_t oldest = (head_ + Capacity - count_) % Capacity;
        out = records_[(oldest + index) % Capacity];
        return true;
    }

private:
    CredentialAuditRecord records_[Capacity]{};
    std::size_t head_ = 0u;
    std::size_t count_ = 0u;
    std::uint64_t dropped_ = 0u;
    std::uint64_t nextSequence_ = 1u;
};

} // namespace RinRuntime

#endif /* RINRUNTIME_CREDENTIAL_AUDIT_HPP */
