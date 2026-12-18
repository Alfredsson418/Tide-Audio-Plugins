// Single-producer / single-consumer sample FIFO: audio thread -> UI thread. Lock-free, wait-free, no allocation after construction.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace tide::shape
{
class AnalyzerFifo
{
public:
    explicit AnalyzerFifo (int capacity = 1 << 15) : fifo (capacity), buffer ((size_t) capacity, 0.0f) {}

    /** Audio thread. Drops what does not fit (the UI only needs recent audio). */
    void push (const float* data, int numSamples) noexcept
    {
        const auto scope = fifo.write (juce::jmin (numSamples, fifo.getFreeSpace()));
        if (scope.blockSize1 > 0) std::copy (data, data + scope.blockSize1, buffer.data() + scope.startIndex1);
        if (scope.blockSize2 > 0) std::copy (data + scope.blockSize1, data + scope.blockSize1 + scope.blockSize2, buffer.data() + scope.startIndex2);
    }

    /** UI thread. Returns the number of samples copied into dest. */
    int pull (float* dest, int maxSamples) noexcept
    {
        const auto scope = fifo.read (juce::jmin (maxSamples, fifo.getNumReady()));
        if (scope.blockSize1 > 0) std::copy (buffer.data() + scope.startIndex1, buffer.data() + scope.startIndex1 + scope.blockSize1, dest);
        if (scope.blockSize2 > 0) std::copy (buffer.data() + scope.startIndex2, buffer.data() + scope.startIndex2 + scope.blockSize2, dest + scope.blockSize1);
        return scope.blockSize1 + scope.blockSize2;
    }

private:
    juce::AbstractFifo fifo;
    std::vector<float> buffer;
};
} // namespace tide::shape
