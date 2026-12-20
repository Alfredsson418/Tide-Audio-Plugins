// Tide Shape — linear-phase filtering: an FIR designed from a magnitude response, applied with a
// uniformly partitioned FFT convolution. New kernels crossfade in, so moving a band never clicks.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "tide_dsp/Fft.h"

#include <algorithm>
#include <array>
#include <vector>

namespace tide::dsp
{
class LinearPhaseConvolver
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kPartitions = 32;
    static constexpr int kFadeBlocks = 4; // a new kernel fades in over this many blocks (about 21 ms)

    /** Kernel and block grow with the sample rate, so latency and low-frequency resolution stay
        the same in milliseconds and hertz. Allocates. */
    void prepare (double sampleRate)
    {
        const int ratio = sampleRate <= 50000.0 ? 1 : (sampleRate <= 100000.0 ? 2 : 4);
        block = 256 * ratio;
        length = block * kPartitions; // 8192 at 44.1/48 kHz: 5.9 Hz bins, 85 ms of kernel

        blockFft.prepare (2 * block);
        kernelFft.prepare (length);

        window.resize ((size_t) length);
        for (int i = 0; i < length; ++i)
            window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * 3.14159265358979323846 * i / length));

        for (auto& ch : channels)
        {
            ch.history.assign ((size_t) (2 * block), 0.0f);
            ch.input.assign ((size_t) block, 0.0f);
            ch.output.assign ((size_t) block, 0.0f);
            ch.fdl.assign ((size_t) (kPartitions * 2 * block), {});
            for (auto& k : ch.kernel)
                k.assign ((size_t) (kPartitions * 2 * block), {});
            ch.magnitude.assign ((size_t) (length / 2 + 1), 1.0f);
        }
        scratch.assign ((size_t) length, {});
        work.assign ((size_t) (2 * block), {});
        acc.assign ((size_t) (2 * block), {});
        accNext.assign ((size_t) (2 * block), {});

        for (int c = 0; c < kMaxChannels; ++c)
            designKernel (c, current);
        reset();
    }

    void reset() noexcept
    {
        for (auto& ch : channels)
        {
            std::fill (ch.history.begin(), ch.history.end(), 0.0f);
            std::fill (ch.input.begin(), ch.input.end(), 0.0f);
            std::fill (ch.output.begin(), ch.output.end(), 0.0f);
            std::fill (ch.fdl.begin(), ch.fdl.end(), Fft::Complex {});
        }
        position = 0;
        head = 0;
        if (fadeBlocksDone >= 0)
            finishFade();
    }

    int getLatencySamples() const noexcept { return length / 2 + block; }
    int getKernelLength() const noexcept { return length; }
    int getNumBins() const noexcept { return length / 2 + 1; }
    double binFrequency (int bin, double sampleRate) const noexcept { return bin * sampleRate / length; }

    /** The magnitude (linear gain per bin, DC to Nyquist) the next kernel for a channel is made from. */
    float* magnitude (int channel) noexcept { return channels[(size_t) channel].magnitude.data(); }

    /** False while a kernel is still fading in. */
    bool canTakeKernel() const noexcept { return fadeBlocksDone < 0; }

    /** Builds kernels from the magnitudes. Fades them in, or swaps them in at once when `immediate`
        (nothing is playing yet). Real-time safe: no allocation, roughly 0.1 ms of work. */
    void commitKernels (int numChannels, bool immediate) noexcept
    {
        const int target = immediate ? current : 1 - current;
        for (int c = 0; c < numChannels; ++c)
            designKernel (c, target);
        if (! immediate)
            fadeBlocksDone = 0;
    }

    /** Filters in place. `beforeBlock` runs before each internal block, when a new kernel can be committed. */
    template <typename BeforeBlock>
    void process (float* const* audio, int numChannels, int numSamples, BeforeBlock&& beforeBlock) noexcept
    {
        int done = 0;
        while (done < numSamples)
        {
            const int n = std::min (numSamples - done, block - position);
            for (int c = 0; c < numChannels; ++c)
            {
                auto& ch = channels[(size_t) c];
                float* io = audio[c] + done;
                for (int i = 0; i < n; ++i)
                {
                    ch.input[(size_t) (position + i)] = io[i];
                    io[i] = ch.output[(size_t) (position + i)];
                }
            }
            position += n;
            done += n;

            if (position == block)
            {
                beforeBlock();
                runBlock (numChannels);
                position = 0;
            }
        }
    }

private:
    struct Channel
    {
        std::vector<float> history, input, output, magnitude;
        std::vector<Fft::Complex> fdl;        // spectra of the last kPartitions input blocks
        std::array<std::vector<Fft::Complex>, 2> kernel; // partition spectra: current and fading-in
    };

    void finishFade() noexcept
    {
        current = 1 - current;
        fadeBlocksDone = -1;
    }

    void designKernel (int c, int slot) noexcept
    {
        auto& ch = channels[(size_t) c];
        const int half = length / 2;

        // Zero-phase spectrum: real and symmetric, so the impulse response is real and symmetric about 0.
        for (int k = 0; k <= half; ++k)
            scratch[(size_t) k] = { ch.magnitude[(size_t) k], 0.0f };
        for (int k = 1; k < half; ++k)
            scratch[(size_t) (length - k)] = scratch[(size_t) k];
        kernelFft.inverse (scratch.data());

        // Centre it (the half-length delay that makes it causal) and window it.
        auto tap = [&] (int i) { return scratch[(size_t) ((i + half) % length)].real() * window[(size_t) i]; };

        auto& dest = ch.kernel[(size_t) slot];
        for (int p = 0; p < kPartitions; ++p)
        {
            for (int i = 0; i < block; ++i)
                work[(size_t) i] = { tap (p * block + i), 0.0f };
            std::fill (work.begin() + block, work.end(), Fft::Complex {});
            blockFft.forward (work.data());
            std::copy (work.begin(), work.end(), dest.begin() + (ptrdiff_t) p * 2 * block);
        }
    }

    void runBlock (int numChannels) noexcept
    {
        const int size = 2 * block;
        const bool fading = fadeBlocksDone >= 0;

        for (int c = 0; c < numChannels; ++c)
        {
            auto& ch = channels[(size_t) c];

            // Overlap-save: transform the last two blocks of input.
            std::copy (ch.history.begin() + block, ch.history.end(), ch.history.begin());
            std::copy (ch.input.begin(), ch.input.end(), ch.history.begin() + block);
            for (int i = 0; i < size; ++i)
                work[(size_t) i] = { ch.history[(size_t) i], 0.0f };
            blockFft.forward (work.data());
            std::copy (work.begin(), work.end(), ch.fdl.begin() + (ptrdiff_t) head * size);

            multiplyAccumulate (ch, ch.kernel[(size_t) current], acc);
            blockFft.inverse (acc.data());

            if (! fading)
            {
                for (int i = 0; i < block; ++i)
                    ch.output[(size_t) i] = acc[(size_t) (block + i)].real();
                continue;
            }

            multiplyAccumulate (ch, ch.kernel[(size_t) (1 - current)], accNext);
            blockFft.inverse (accNext.data());
            const float span = (float) (kFadeBlocks * block);
            for (int i = 0; i < block; ++i)
            {
                const float t = (float) (fadeBlocksDone * block + i + 1) / span;
                const float a = acc[(size_t) (block + i)].real(), b = accNext[(size_t) (block + i)].real();
                ch.output[(size_t) i] = a + t * (b - a);
            }
        }

        head = (head + 1) % kPartitions;
        if (fading && ++fadeBlocksDone >= kFadeBlocks)
            finishFade();
    }

    void multiplyAccumulate (const Channel& ch, const std::vector<Fft::Complex>& kernel, std::vector<Fft::Complex>& out) const noexcept
    {
        const int size = 2 * block;
        std::fill (out.begin(), out.end(), Fft::Complex {});
        for (int p = 0; p < kPartitions; ++p)
        {
            const auto* x = ch.fdl.data() + (size_t) (((head - p + kPartitions) % kPartitions) * size);
            const auto* h = kernel.data() + (size_t) (p * size);
            auto* y = out.data();
            for (int i = 0; i < size; ++i)
            {
                const float xr = x[i].real(), xi = x[i].imag(), hr = h[i].real(), hi = h[i].imag();
                y[i] += Fft::Complex (xr * hr - xi * hi, xr * hi + xi * hr);
            }
        }
    }

    int block = 256, length = 8192;
    Fft blockFft, kernelFft;
    std::vector<float> window;
    std::array<Channel, kMaxChannels> channels;
    std::vector<Fft::Complex> scratch, work, acc, accNext;
    int position = 0, head = 0;
    int current = 0, fadeBlocksDone = -1;
};
} // namespace tide::dsp
