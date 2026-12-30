#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstddef>
#include <cstdint>

namespace emp
{

/** Every processor in the engine works on sub-blocks of at most this many samples. */
inline constexpr int kMaxBlock = 32;

/** Order of the feedback delay network. */
inline constexpr int kLines = 16;

inline constexpr double kPi = 3.14159265358979323846;

/** Channel data for the delay network, one row per line. */
struct alignas (16) LineBlock
{
    float line[kLines][kMaxBlock];
};

struct alignas (16) StereoBlock
{
    float ch[2][kMaxBlock];

    void clear() noexcept
    {
        for (auto& c : ch)
            std::fill (std::begin (c), std::end (c), 0.0f);
    }
};

inline float decibelsToGain (float dB) noexcept   { return std::pow (10.0f, dB * 0.05f); }
inline float gainToDecibels (float g) noexcept    { return 20.0f * std::log10 (std::max (g, 1.0e-9f)); }
inline float lerp (float a, float b, float t) noexcept { return a + (b - a) * t; }

/** One-pole smoothed control value, advanced once per sub-block and applied as a linear ramp. */
class SmoothedControl
{
public:
    void prepare (double sampleRate, float timeSeconds, float initial) noexcept
    {
        samplesPerTime = static_cast<float> (sampleRate) * timeSeconds;
        fullBlockCoefficient = coefficientFor (kMaxBlock);
        snapTo (initial);
    }

    void snapTo (float value) noexcept          { start = end = target = value; }
    void setTarget (float value) noexcept       { target = value; }

    void advance (int numSamples) noexcept
    {
        start = end;

        if (end != target)
        {
            end += (target - end) * (numSamples == kMaxBlock ? fullBlockCoefficient : coefficientFor (numSamples));

            // Land exactly on the target, so that settled processors can take their fast paths.
            if (std::abs (end - target) <= 1.0e-5f * (1.0f + std::abs (target)))
                end = target;
        }
    }

    float current() const noexcept              { return end; }
    float blockStart() const noexcept           { return start; }
    float getTarget() const noexcept            { return target; }
    bool isSettled() const noexcept             { return start == target && end == target; }

    void applyGain (float* data, int numSamples) const noexcept
    {
        if (start == end)
        {
            if (end != 1.0f)
                for (int n = 0; n < numSamples; ++n)
                    data[n] *= end;
            return;
        }

        const auto step = (end - start) / static_cast<float> (numSamples);
        for (int n = 0; n < numSamples; ++n)
            data[n] *= start + step * static_cast<float> (n + 1);
    }

private:
    float coefficientFor (int numSamples) const noexcept
    {
        return 1.0f - std::exp (-static_cast<float> (numSamples) / samplesPerTime);
    }

    float samplesPerTime = 1.0f, fullBlockCoefficient = 1.0f;
    float start = 0.0f, end = 0.0f, target = 0.0f;
};

/** Small deterministic generator: layouts must be identical in every instance and session. */
class SplitMix
{
public:
    explicit SplitMix (std::uint64_t seed) noexcept : state (seed) {}

    double nextUnit() noexcept
    {
        auto z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return static_cast<double> ((z ^ (z >> 31)) >> 11) * 0x1.0p-53;
    }

private:
    std::uint64_t state;
};

/** In-place orthonormal 16-point Hadamard transform across the lines. */
inline void hadamard (LineBlock& x, int numSamples) noexcept
{
    for (int stride = 1; stride < kLines; stride *= 2)
        for (int base = 0; base < kLines; base += 2 * stride)
            for (int i = base; i < base + stride; ++i)
            {
                auto* a = x.line[i];
                auto* b = x.line[i + stride];

                for (int n = 0; n < numSamples; ++n)
                {
                    const auto p = a[n], q = b[n];
                    a[n] = p + q;
                    b[n] = p - q;
                }
            }

    for (auto& row : x.line)
        for (int n = 0; n < numSamples; ++n)
            row[n] *= 0.25f;
}

} // namespace emp
