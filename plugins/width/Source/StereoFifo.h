// Single-producer / single-consumer FIFO of stereo frames: audio thread -> UI thread. Lock-free,
// wait-free, no allocation after construction. Frames keep left and right together, so the map
// never pairs samples from different moments.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace tide::width
{
struct Frame
{
    float l = 0.0f, r = 0.0f;
};

class StereoFifo
{
public:
    explicit StereoFifo (int capacity = 1 << 15) : fifo (capacity), buffer ((size_t) capacity) {}

    /** Audio thread. Drops what does not fit (the UI only needs recent audio). */
    void push (const float* left, const float* right, int numSamples) noexcept
    {
        const auto scope = fifo.write (juce::jmin (numSamples, fifo.getFreeSpace()));
        auto copy = [&] (int start, int size, int from) {
            for (int i = 0; i < size; ++i)
                buffer[(size_t) (start + i)] = { left[from + i], right[from + i] };
        };
        copy (scope.startIndex1, scope.blockSize1, 0);
        copy (scope.startIndex2, scope.blockSize2, scope.blockSize1);
    }

    /** UI thread. Returns the number of frames copied into dest. */
    int pull (Frame* dest, int maxFrames) noexcept
    {
        const auto scope = fifo.read (juce::jmin (maxFrames, fifo.getNumReady()));
        std::copy_n (buffer.data() + scope.startIndex1, scope.blockSize1, dest);
        std::copy_n (buffer.data() + scope.startIndex2, scope.blockSize2, dest + scope.blockSize1);
        return scope.blockSize1 + scope.blockSize2;
    }

private:
    juce::AbstractFifo fifo;
    std::vector<Frame> buffer;
};
} // namespace tide::width
