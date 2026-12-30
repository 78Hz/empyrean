#pragma once

#include "Common.h"

namespace emp
{

enum class FilterShape { bell, lowShelf, highShelf, lowCut, highCut, notch };

/** Second-order analogue prototype, normalised to a corner frequency of 1 rad/s. */
struct AnaloguePrototype
{
    double b0, b1, b2, a0, a1, a2;   // (b2 s^2 + b1 s + b0) / (a2 s^2 + a1 s + a0)

    static AnaloguePrototype make (FilterShape shape, double gainDecibels, double q) noexcept;

    /** Squared magnitude at `ratio` times the corner frequency. */
    double magnitudeSquared (double ratio) const noexcept
    {
        const auto w2 = ratio * ratio;
        const auto square = [] (double x) { return x * x; };
        return (square (b0 - b2 * w2) + square (b1) * w2) / (square (a0 - a2 * w2) + square (a1) * w2);
    }
};

struct BiquadCoefficients
{
    // Double precision: float coefficients cannot place a 20 Hz pole accurately at high sample rates.
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

    /** Digital filter whose magnitude follows the analogue prototype up to Nyquist, without the
        cramping of the bilinear transform. Poles are impulse-invariant; zeros are solved so that the
        magnitude is exact at DC, Nyquist and the corner. After M. Vicanek, "Matched Second Order
        Digital Filters" (2016), generalised here to any second-order prototype. */
    static BiquadCoefficients matched (const AnaloguePrototype&, double frequency, double sampleRate) noexcept;

    double magnitudeSquared (double frequency, double sampleRate) const noexcept;
};

struct BiquadState
{
    double s1 = 0.0, s2 = 0.0;

    double process (const BiquadCoefficients& c, double x) noexcept
    {
        const auto y = c.b0 * x + s1;
        s1 = c.b1 * x - c.a1 * y + s2;
        s2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

} // namespace emp
