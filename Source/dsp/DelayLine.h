#pragma once

#include "Common.h"
#include <cstring>
#include <vector>

namespace emp
{

/** Power-of-two ring buffer. A mirrored guard region means that any read of up to `kGuard`
    consecutive samples is contiguous in memory, so readers never have to handle wrap-around. */
class DelayLine
{
public:
    static constexpr int kGuard = 64;

    void prepare (int maxDelaySamples)
    {
        int size = 256;
        while (size < maxDelaySamples + 2 * kGuard)
            size *= 2;

        mask = size - 1;
        buffer.assign (static_cast<std::size_t> (size + kGuard), 0.0f);
        writePosition = 0;
    }

    void clear() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); }

    /** Appends a block. After this call, a delay of `numSamples` refers to its first sample. */
    void write (const float* source, int numSamples) noexcept
    {
        for (int n = 0; n < numSamples; ++n)
        {
            const auto i = (writePosition + n) & mask;
            buffer[static_cast<std::size_t> (i)] = source[n];

            if (i < kGuard)
                buffer[static_cast<std::size_t> (i + mask + 1)] = source[n];
        }

        writePosition = (writePosition + numSamples) & mask;
    }

    /** Pointer to the sample written `delay` samples before the write position. */
    const float* at (int delay) const noexcept
    {
        return buffer.data() + static_cast<std::ptrdiff_t> ((writePosition - delay) & mask);
    }

    int capacity() const noexcept { return mask + 1 - 2 * kGuard; }

private:
    std::vector<float> buffer;
    int mask = 0, writePosition = 0;
};

/** Click-free switching between two integer delay times: the old and new taps are cross-faded. */
class CrossfadeClock
{
public:
    void prepare (double sampleRate, float seconds) noexcept
    {
        increment = 1.0f / (static_cast<float> (sampleRate) * seconds);
        position = 1.0f;
    }

    bool isActive() const noexcept  { return position < 1.0f; }
    void start() noexcept           { position = 0.0f; }
    void finish() noexcept          { position = 1.0f; }
    float value() const noexcept    { return position; }
    float step() const noexcept     { return increment; }

    /** Returns true at the moment that the fade completes. */
    bool advance (int numSamples) noexcept
    {
        if (! isActive())
            return false;

        position += increment * static_cast<float> (numSamples);
        if (position < 1.0f)
            return false;

        position = 1.0f;
        return true;
    }

private:
    float position = 1.0f, increment = 0.01f;
};

/** A bank of integer delay taps that moves to a new set of delays with one shared cross-fade. */
template <std::size_t NumTaps>
class TapBank
{
public:
    using Delays = std::array<int, NumTaps>;

    void prepare (double sampleRate, float fadeSeconds) noexcept { clock.prepare (sampleRate, fadeSeconds); }

    void snapTo (const Delays& d) noexcept
    {
        current = next = wanted = d;
        clock.finish();
    }

    void setTarget (const Delays& d) noexcept { wanted = d; }
    void snapToTarget() noexcept              { snapTo (Delays (wanted)); }

    void beginBlock() noexcept
    {
        if (! clock.isActive() && wanted != current)
        {
            next = wanted;
            clock.start();
        }
    }

    /** Reads a block whose samples have already been written to the line. */
    void read (const DelayLine& line, int tap, float* destination, int numSamples) const noexcept
    {
        const auto index = static_cast<std::size_t> (tap);
        const auto* a = line.at (current[index] + numSamples);

        if (! clock.isActive())
        {
            std::memcpy (destination, a, static_cast<std::size_t> (numSamples) * sizeof (float));
            return;
        }

        const auto* b = line.at (next[index] + numSamples);
        for (int n = 0; n < numSamples; ++n)
        {
            const auto t = std::min (1.0f, clock.value() + clock.step() * static_cast<float> (n));
            destination[n] = a[n] + (b[n] - a[n]) * t;
        }
    }

    void endBlock (int numSamples) noexcept
    {
        if (clock.advance (numSamples))
            current = next;
    }

private:
    Delays current {}, next {}, wanted {};
    CrossfadeClock clock;
};

} // namespace emp
