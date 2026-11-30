/* SPDX-License-Identifier: MIT */
/* Backend-independent Vorbis I inverse MDCT (naive reference form).  For a
 * block with N spectral coefficients X[k] (N a power of two, 4 <= N <= 4096),
 * the 2N output samples are
 *
 *     y[n] = (2 / N) * sum_{k=0}^{N-1} X[k] * cos(pi/N * (n + 1/2 + N/2) * (k + 1/2))
 *
 * for n in [0, 2N).  The 2/N factor is the scale at which the windowed
 * overlap-add of consecutive blocks (window power complementary per
 * VorbisWindow) reconstructs the input exactly.  This is the O(N^2) reference;
 * it allocates nothing and bounds its work by kMaxCoefficients.  A fast
 * transform can replace it later, but must produce the same values. */

#ifndef RINRUNTIME_MEDIA_VORBIS_IMDCT_HPP
#define RINRUNTIME_MEDIA_VORBIS_IMDCT_HPP

#include <cmath>
#include <cstddef>

namespace RinRuntime {

class VorbisImdct final {
public:
    static constexpr std::size_t kMinCoefficients = 4u;
    static constexpr std::size_t kMaxCoefficients = 4096u;

    /* Writes 2 * coeffCount samples to out.  Returns false for a null buffer,
     * a coefficient count that is not a power of two within the bounds, or an
     * output buffer shorter than 2 * coeffCount. */
    static bool inverse(const double* coeffs, std::size_t coeffCount,
                        double* out, std::size_t outCapacity) noexcept {
        if (coeffs == nullptr || out == nullptr) return false;
        if (coeffCount < kMinCoefficients || coeffCount > kMaxCoefficients) return false;
        if ((coeffCount & (coeffCount - 1u)) != 0u) return false;
        if (outCapacity < 2u * coeffCount) return false;

        const double pi = 3.14159265358979323846;
        const double n_d = (double)coeffCount;
        const double scale = 2.0 / n_d;
        const double half = n_d / 2.0;
        const std::size_t samples = 2u * coeffCount;
        for (std::size_t n = 0u; n < samples; ++n) {
            const double phase_n = (double)n + 0.5 + half;
            double acc = 0.0;
            for (std::size_t k = 0u; k < coeffCount; ++k) {
                acc += coeffs[k] *
                       std::cos(pi / n_d * phase_n * ((double)k + 0.5));
            }
            out[n] = scale * acc;
        }
        return true;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_VORBIS_IMDCT_HPP
