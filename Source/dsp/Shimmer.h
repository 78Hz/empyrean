#pragma once

#include "DelayLine.h"

namespace emp
{

/** Pitch-shifted feedback around the late reverb: two overlapping grains per channel, band-limited,
    and soft-clipped so that the outer loop is bounded whatever the settings. */
class Shimmer
{
public:
    void prepare (double sampleRate)
    {
        fs = sampleRate;
        grain = static_cast<float> (0.09 * fs);
        for (auto& line : lines)
            line.prepare (static_cast<int> (grain) + 4 * kMaxBlock);
        amount.prepare (fs, 0.03f, 0.0f);
        lowPass = 1.0f - std::exp (static_cast<float> (-2.0 * kPi * 5500.0 / fs));
        highPass = 1.0f - std::exp (static_cast<float> (-2.0 * kPi * 180.0 / fs));
        reset();
    }

    void reset() noexcept
    {
        for (auto& line : lines)
            line.clear();
        filters = {};
        phase = 0.0f;
        amount.snapTo (amount.getTarget());
    }

    void set (float level, float semitones) noexcept
    {
        amount.setTarget (level);
        rate = 1.0f - std::exp2 (semitones / 12.0f);        // change of delay per sample
    }

    /** Turns the late output into the signal to be fed back into its input. */
    void process (const StereoBlock& late, StereoBlock& feedback, int numSamples) noexcept
    {
        amount.advance (numSamples);

        for (std::size_t c = 0; c < 2; ++c)
            lines[c].write (late.ch[c], numSamples);

        if (amount.isSettled() && amount.current() == 0.0f)
        {
            feedback.clear();
            return;
        }

        const auto step = rate / grain;
        const auto base = static_cast<float> (numSamples + 2);

        for (int n = 0; n < numSamples; ++n)
        {
            phase += step;
            phase -= std::floor (phase);

            const auto other = phase >= 0.5f ? phase - 0.5f : phase + 0.5f;
            const auto window = grainWindow (phase);

            for (std::size_t c = 0; c < 2; ++c)
                feedback.ch[c][n] = window * readLinear (lines[c], base + phase * grain - static_cast<float> (n))
                                  + (1.0f - window) * readLinear (lines[c], base + other * grain - static_cast<float> (n));
        }

        for (std::size_t c = 0; c < 2; ++c)
        {
            auto& [low1, low2, high] = filters[c];
            for (int n = 0; n < numSamples; ++n)
            {
                low1 += lowPass * (feedback.ch[c][n] - low1);
                low2 += lowPass * (low1 - low2);
                high += highPass * (low2 - high);
                const auto x = low2 - high;
                feedback.ch[c][n] = x / std::sqrt (1.0f + x * x);
            }
            amount.applyGain (feedback.ch[c], numSamples);
        }
    }

private:
    /** Smoothstep window: grains half a period apart always sum to one. */
    static float grainWindow (float p) noexcept
    {
        const auto x = p < 0.5f ? 2.0f * p : 2.0f - 2.0f * p;
        return x * x * (3.0f - 2.0f * x);
    }

    static float readLinear (const DelayLine& line, float delay) noexcept
    {
        const auto whole = static_cast<int> (delay);
        const auto* x = line.at (whole + 1);
        return lerp (x[1], x[0], delay - static_cast<float> (whole));
    }

    double fs = 48000.0;
    float grain = 1.0f, rate = -1.0f, phase = 0.0f, lowPass = 1.0f, highPass = 0.0f;
    std::array<DelayLine, 2> lines;
    std::array<std::array<float, 3>, 2> filters {};
    SmoothedControl amount;
};

} // namespace emp
