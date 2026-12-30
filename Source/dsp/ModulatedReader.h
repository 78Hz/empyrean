#pragma once

#include "DelayLine.h"
#include "Simd.h"

namespace emp
{

/** Band-limited reads at fractional, moving delays.

    An 8-tap Kaiser-windowed sinc with linearly interpolated phases. Interpolation error in a feedback
    loop accumulates with every pass, so linear or cubic interpolation would audibly dull the tail. The
    mean loss that remains near Nyquist is known, and the attenuation filters compensate for it. */
class ModulatedReader
{
public:
    static constexpr int kTaps = 8, kPhases = 128;

    /** Smallest delay that may be read before a block of `numSamples` has been written. */
    static constexpr int minimumDelay (int numSamples) noexcept { return numSamples + kTaps / 2 + 1; }

    ModulatedReader();

    /** Reads `numSamples` at a delay moving linearly from `startDelay` to `endDelay`, before the
        block has been written to the line. */
    void read (const DelayLine& line, float startDelay, float endDelay, float* destination, int numSamples) const noexcept;

    /** Gain in dB at a normalised frequency (cycles per sample), averaged over all phases. */
    float meanGainDecibels (double frequency) const noexcept;

private:
    struct alignas (16) Phase { float tap[kTaps], delta[kTaps]; };
    std::array<Phase, kPhases + 1> table {};
};

} // namespace emp
