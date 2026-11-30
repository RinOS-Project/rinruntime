/* SPDX-License-Identifier: MIT */
/* Backend-independent Vorbis I window shape (Vorbis I section 4.3.1).  The
 * window for one half of a block of size n is sin(pi/2 * sin^2((i+0.5)*pi/n))
 * for i in [0, n/2) on the rising edge, and is power complementary with its
 * mirror image: w[i]^2 + w[i + n/2]^2 = 1.  Evaluated with double precision and
 * no allocation. */

#ifndef RINRUNTIME_MEDIA_VORBIS_WINDOW_HPP
#define RINRUNTIME_MEDIA_VORBIS_WINDOW_HPP

#include <cmath>
#include <cstddef>

namespace RinRuntime {

class VorbisWindow final {
public:
    /* Returns the window value at sample i of a block of length n, where
     * 0 <= i < n.  Blocks must have an even length. */
    static double value(std::size_t i, std::size_t n) noexcept {
        const double pi = 3.14159265358979323846;
        const std::size_t half = n / 2u;
        const std::size_t k = i < half ? i : (n - 1u - i);
        const double s = std::sin(((double)k + 0.5) * pi / (double)n);
        return std::sin(0.5 * pi * s * s);
    }

    /* Fills out[0..n) with the full window; returns false for an odd or zero
     * length or a null buffer. */
    static bool fill(double* out, std::size_t n) noexcept {
        if (out == nullptr || n == 0u || (n & 1u) != 0u) return false;
        for (std::size_t i = 0u; i < n; ++i) out[i] = value(i, n);
        return true;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_VORBIS_WINDOW_HPP