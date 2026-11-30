/* SPDX-License-Identifier: MIT */
/* Backend-independent Vorbis I floor type 1 curve synthesis (Vorbis I spec
 * sections 7.2.4, 9.2.6 and 9.2.7, and the inverse-dB table of section 10.1).
 * Everything is integer arithmetic except the final table lookup. The caller
 * supplies posts already sorted by ascending X, and a scratch buffer of n ints.
 * Malformed input (non-ascending X, out-of-range Y, bad multiplier) fails
 * closed with false. No allocation. */

#ifndef RINRUNTIME_MEDIA_VORBIS_FLOOR1_CURVE_HPP
#define RINRUNTIME_MEDIA_VORBIS_FLOOR1_CURVE_HPP

#include <cstddef>

namespace RinRuntime {

class VorbisFloor1Curve final {
public:
    static constexpr std::size_t kMaxPosts = 65u;
    static constexpr std::size_t kMaxLength = 4096u;

    /* render_point (spec 9.2.6): the Y value on the line (x0,y0)-(x1,y1) at X,
     * solved directly. Requires x1 > x0. */
    static bool renderPoint(int x0, int y0, int x1, int y1, int X,
                            int& yOut) noexcept {
        if (x1 <= x0) return false;
        const long long dy = (long long)y1 - (long long)y0;
        const long long adx = (long long)x1 - (long long)x0;
        const long long ady = dy < 0 ? -dy : dy;
        const long long err = ady * ((long long)X - (long long)x0);
        const long long off = err / adx;  /* rounds toward zero */
        yOut = (int)(dy < 0 ? (long long)y0 - off : (long long)y0 + off);
        return true;
    }

    /* render_line (spec 9.2.7): writes v[x] for x in [x0, x1), clipped to
     * vCount, so a segment that runs past the vector is simply truncated.
     * Requires x1 > x0. */
    static bool renderLine(int x0, int y0, int x1, int y1, int* v,
                           std::size_t vCount) noexcept {
        if (v == nullptr || x1 <= x0) return false;
        const long long dy = (long long)y1 - (long long)y0;
        const long long adx = (long long)x1 - (long long)x0;
        long long ady = dy < 0 ? -dy : dy;
        const long long base = dy / adx;       /* rounds toward zero */
        const long long sy = dy < 0 ? base - 1 : base + 1;
        ady = ady - (base < 0 ? -base : base) * adx;
        if ((std::size_t)x0 >= vCount) return true;
        long long y = y0;
        long long err = 0;
        v[x0] = (int)y;
        for (long long x = (long long)x0 + 1;
             x < (long long)x1 && x < (long long)vCount; ++x) {
            err += ady;
            if (err >= adx) {
                err -= adx;
                y += sy;
            } else {
                y += base;
            }
            v[x] = (int)y;
        }
        return true;
    }

    /* Floor 1 curve synthesis (spec 7.2.4 step 2). xs, finalY and step2 are the
     * posts in ascending X order, finalY being the decoded Y values before
     * multiplication. multiplier is 1..4 and n is the floor length (at most
     * kMaxLength). scratch must hold n ints. out receives n inverse-dB gains. */
    static bool synthesize(const int* xs, const int* finalY,
                           const unsigned char* step2, std::size_t count,
                           int multiplier, std::size_t n, int* scratch,
                           double* out) noexcept {
        if (xs == nullptr || finalY == nullptr || step2 == nullptr ||
            scratch == nullptr || out == nullptr) return false;
        if (count < 2u || count > kMaxPosts) return false;
        if (multiplier < 1 || multiplier > 4) return false;
        if (n == 0u || n > kMaxLength) return false;
        static const int kRange[4] = {256, 128, 86, 64};
        const int range = kRange[multiplier - 1];

        for (std::size_t i = 0u; i < count; ++i) {
            if (xs[i] < 0) return false;
            if (i > 0u && xs[i] <= xs[i - 1u]) return false;
            if (finalY[i] < 0 || finalY[i] >= range) return false;
        }

        int hx = 0;
        int lx = 0;
        int ly = finalY[0] * multiplier;
        int hy = ly;
        for (std::size_t i = 1u; i < count; ++i) {
            if (step2[i] == 0u) continue;
            hy = finalY[i] * multiplier;
            hx = xs[i];
            if (!renderLine(lx, ly, hx, hy, scratch, n)) return false;
            lx = hx;
            ly = hy;
        }
        if (hx < (int)n) {
            if (!renderLine(hx, hy, (int)n, hy, scratch, n)) return false;
        }

        for (std::size_t x = 0u; x < n; ++x) {
            if (!inverseDb(scratch[x], out[x])) return false;
        }
        return true;
    }

    /* Looks up floor1_inverse_dB_table[index] for 0 <= index < 256. */
    static bool inverseDb(int index, double& out) noexcept {
        static const double kTable[256] = {
            1.0649863e-07, 1.1341951e-07, 1.2079015e-07, 1.2863978e-07,
            1.3699951e-07, 1.4590251e-07, 1.5538408e-07, 1.6548181e-07,
            1.7623575e-07, 1.8768855e-07, 1.9988561e-07, 2.1287530e-07,
            2.2670913e-07, 2.4144197e-07, 2.5713223e-07, 2.7384213e-07,
            2.9163793e-07, 3.1059021e-07, 3.3077411e-07, 3.5226968e-07,
            3.7516214e-07, 3.9954229e-07, 4.2550680e-07, 4.5315863e-07,
            4.8260743e-07, 5.1396998e-07, 5.4737065e-07, 5.8294187e-07,
            6.2082472e-07, 6.6116941e-07, 7.0413592e-07, 7.4989464e-07,
            7.9862701e-07, 8.5052630e-07, 9.0579828e-07, 9.6466216e-07,
            1.0273513e-06, 1.0941144e-06, 1.1652161e-06, 1.2409384e-06,
            1.3215816e-06, 1.4074654e-06, 1.4989305e-06, 1.5963394e-06,
            1.7000785e-06, 1.8105592e-06, 1.9282195e-06, 2.0535261e-06,
            2.1869758e-06, 2.3290978e-06, 2.4804557e-06, 2.6416497e-06,
            2.8133190e-06, 2.9961443e-06, 3.1908506e-06, 3.3982101e-06,
            3.6190449e-06, 3.8542308e-06, 4.1047004e-06, 4.3714470e-06,
            4.6555282e-06, 4.9580707e-06, 5.2802740e-06, 5.6234160e-06,
            5.9888572e-06, 6.3780469e-06, 6.7925283e-06, 7.2339451e-06,
            7.7040476e-06, 8.2047000e-06, 8.7378876e-06, 9.3057248e-06,
            9.9104632e-06, 1.0554501e-05, 1.1240392e-05, 1.1970856e-05,
            1.2748789e-05, 1.3577278e-05, 1.4459606e-05, 1.5399272e-05,
            1.6400004e-05, 1.7465768e-05, 1.8600792e-05, 1.9809576e-05,
            2.1096914e-05, 2.2467911e-05, 2.3928002e-05, 2.5482978e-05,
            2.7139006e-05, 2.8902651e-05, 3.0780908e-05, 3.2781225e-05,
            3.4911534e-05, 3.7180282e-05, 3.9596466e-05, 4.2169667e-05,
            4.4910090e-05, 4.7828601e-05, 5.0936773e-05, 5.4246931e-05,
            5.7772202e-05, 6.1526565e-05, 6.5524908e-05, 6.9783085e-05,
            7.4317983e-05, 7.9147585e-05, 8.4291040e-05, 8.9768747e-05,
            9.5602426e-05, 0.00010181521, 0.00010843174, 0.00011547824,
            0.00012298267, 0.00013097477, 0.00013948625, 0.00014855085,
            0.00015820453, 0.00016848555, 0.00017943469, 0.00019109536,
            0.00020351382, 0.00021673929, 0.00023082423, 0.00024582449,
            0.00026179955, 0.00027881276, 0.00029693158, 0.00031622787,
            0.00033677814, 0.00035866388, 0.00038197188, 0.00040679456,
            0.00043323036, 0.00046138411, 0.00049136745, 0.00052329927,
            0.00055730621, 0.00059352311, 0.00063209358, 0.00067317058,
            0.00071691700, 0.00076350630, 0.00081312324, 0.00086596457,
            0.00092223983, 0.00098217216, 0.0010459992, 0.0011139742,
            0.0011863665, 0.0012634633, 0.0013455702, 0.0014330129,
            0.0015261382, 0.0016253153, 0.0017309374, 0.0018434235,
            0.0019632195, 0.0020908006, 0.0022266726, 0.0023713743,
            0.0025254795, 0.0026895994, 0.0028643847, 0.0030505286,
            0.0032487691, 0.0034598925, 0.0036847358, 0.0039241906,
            0.0041792066, 0.0044507950, 0.0047400328, 0.0050480668,
            0.0053761186, 0.0057254891, 0.0060975636, 0.0064938176,
            0.0069158225, 0.0073652516, 0.0078438871, 0.0083536271,
            0.0088964928, 0.009474637, 0.010090352, 0.010746080,
            0.011444421, 0.012188144, 0.012980198, 0.013823725,
            0.014722068, 0.015678791, 0.016697687, 0.017782797,
            0.018938423, 0.020169149, 0.021479854, 0.022875735,
            0.024362330, 0.025945531, 0.027631618, 0.029427276,
            0.031339626, 0.033376252, 0.035545228, 0.037855157,
            0.040315199, 0.042935108, 0.045725273, 0.048696758,
            0.051861348, 0.055231591, 0.058820850, 0.062643361,
            0.066714279, 0.071049749, 0.075666962, 0.080584227,
            0.085821044, 0.091398179, 0.097337747, 0.10366330,
            0.11039993, 0.11757434, 0.12521498, 0.13335215,
            0.14201813, 0.15124727, 0.16107617, 0.17154380,
            0.18269168, 0.19456402, 0.20720788, 0.22067342,
            0.23501402, 0.25028656, 0.26655159, 0.28387361,
            0.30232132, 0.32196786, 0.34289114, 0.36517414,
            0.38890521, 0.41417847, 0.44109412, 0.46975890,
            0.50028648, 0.53279791, 0.56742212, 0.60429640,
            0.64356699, 0.68538959, 0.72993007, 0.77736504,
            0.82788260, 0.88168307, 0.9389798, 1.0};
        if (index < 0 || index > 255) return false;
        out = kTable[index];
        return true;
    }
};

}  // namespace RinRuntime

#endif  // RINRUNTIME_MEDIA_VORBIS_FLOOR1_CURVE_HPP
