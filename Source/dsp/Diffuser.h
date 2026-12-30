#pragma once

#include "DelayLine.h"

namespace emp
{

/** Lossless multichannel input diffuser: delays, sign flips and a Hadamard mix, repeated.
    Every stage multiplies the number of echoes by 16, so four stages yield 65536 echoes per impulse. */
class Diffuser
{
public:
    static constexpr int kStages = 4;

    void prepare (double sampleRate, float maxStageMilliseconds);
    void reset() noexcept;
    void setLength (float longestStageMilliseconds) noexcept;
    void process (LineBlock& block, int numSamples) noexcept;

private:
    using Taps = TapBank<kLines>;

    struct Stage
    {
        std::array<DelayLine, kLines> lines;
        std::array<float, kLines> position {};      // 0..1 within the stage's time span
        std::array<float, kLines> sign {};
        Taps taps;
    };

    Taps::Delays delaysFor (const Stage&, int stageIndex, float milliseconds) const noexcept;

    double fs = 48000.0;
    float maxLength = 1.0f, length = -1.0f;
    std::array<Stage, kStages> stages;
};

} // namespace emp
