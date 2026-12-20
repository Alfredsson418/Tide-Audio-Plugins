// Tide suite — radix-2 complex FFT. Tables are built in prepare(); transforms never allocate.
// Used by Tone's linear-phase EQ and Digital's MDCT.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cmath>
#include <complex>
#include <vector>

namespace tide::dsp
{
class Fft
{
public:
    using Complex = std::complex<float>;

    /** size must be a power of two. Allocates. */
    void prepare (int size)
    {
        n = size;
        bits = 0;
        while ((1 << bits) < n)
            ++bits;

        reversed.assign ((size_t) n, 0);
        for (int i = 0; i < n; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                r |= ((i >> b) & 1) << (bits - 1 - b);
            reversed[(size_t) i] = r;
        }

        // Twiddles in double, then rounded: keeps long transforms accurate.
        twiddles.resize ((size_t) (n / 2));
        for (int k = 0; k < n / 2; ++k)
        {
            const double a = -2.0 * 3.14159265358979323846 * k / n;
            twiddles[(size_t) k] = Complex ((float) std::cos (a), (float) std::sin (a));
        }
    }

    int size() const noexcept { return n; }

    /** In place, unscaled. */
    void forward (Complex* data) const noexcept { transform (data, false); }

    /** In place, scaled by 1/size, so inverse (forward (x)) == x. */
    void inverse (Complex* data) const noexcept
    {
        transform (data, true);
        const float scale = 1.0f / (float) n;
        for (int i = 0; i < n; ++i)
            data[i] *= scale;
    }

private:
    void transform (Complex* data, bool inv) const noexcept
    {
        for (int i = 0; i < n; ++i)
            if (const int r = reversed[(size_t) i]; r > i)
                std::swap (data[i], data[r]);

        for (int len = 2; len <= n; len <<= 1)
        {
            const int half = len >> 1, stride = n / len;
            for (int start = 0; start < n; start += len)
                for (int k = 0; k < half; ++k)
                {
                    auto w = twiddles[(size_t) (k * stride)];
                    if (inv)
                        w = std::conj (w);
                    auto& a = data[start + k];
                    auto& b = data[start + k + half];
                    const auto t = Complex (w.real() * b.real() - w.imag() * b.imag(), w.real() * b.imag() + w.imag() * b.real());
                    b = a - t;
                    a += t;
                }
        }
    }

    int n = 0, bits = 0;
    std::vector<int> reversed;
    std::vector<Complex> twiddles;
};
} // namespace tide::dsp
