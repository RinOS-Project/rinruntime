/* SPDX-License-Identifier: MIT */
/* Backend-independent symbol admission decision for ABI consumers.
 * Implements the resolution rules in docs/architecture/rin-library-abi-policy-v1.md section 5. */
#ifndef RINRUNTIME_ABI_ADMISSION_HPP
#define RINRUNTIME_ABI_ADMISSION_HPP

#include "abi_policy.hpp"
#include "abi_symbol_policy.hpp"

#include <string_view>

namespace RinRuntime {

enum class AbiAdmissionDecision : std::uint8_t {
    /* Stable or Optional symbol served by a compatible provider. */
    Resolve,
    /* Deprecated symbol: still served, the loader records the deprecation. */
    ResolveDeprecated,
    /* The provider manifest is malformed; nothing from it may be used. */
    RejectManifestInvalid,
    /* Major differs, or the provider minor is below the consumer's minimum. */
    RejectIncompatibleVersion,
    /* Symbol is absent from the manifest, so it is not public. */
    RejectUnknown,
    /* Symbol was removed; resolution fails closed. */
    RejectRemoved,
};

constexpr bool abiAdmissionResolves(AbiAdmissionDecision decision) noexcept {
    return decision == AbiAdmissionDecision::Resolve ||
           decision == AbiAdmissionDecision::ResolveDeprecated;
}

/* Rules are applied in order: manifest validity (4), version compatibility
 * (6), presence (5), then lifecycle state (1-3).  Package signature and trust
 * (7) are checked by the loader owner before a manifest reaches this point. */
inline AbiAdmissionDecision admitSymbol(const AbiSymbolPolicyManifest& provider,
                                        std::string_view symbolName,
                                        const AbiVersion& requiredMinimum) noexcept {
    if (!provider.valid())
        return AbiAdmissionDecision::RejectManifestInvalid;
    if (!abiVersionCompatible(provider.abiVersion, requiredMinimum))
        return AbiAdmissionDecision::RejectIncompatibleVersion;

    const AbiSymbolLifecycle* symbol = provider.find(symbolName);
    if (symbol == nullptr)
        return AbiAdmissionDecision::RejectUnknown;
    if (symbol->state == AbiSymbolState::Removed)
        return AbiAdmissionDecision::RejectRemoved;
    if (symbol->state == AbiSymbolState::Deprecated)
        return AbiAdmissionDecision::ResolveDeprecated;
    return AbiAdmissionDecision::Resolve;
}

} // namespace RinRuntime

#endif /* RINRUNTIME_ABI_ADMISSION_HPP */
