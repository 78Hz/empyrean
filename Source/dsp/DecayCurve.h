#pragma once

#include "Biquad.h"

namespace emp
{

/** Frequencies at which decay times are specified and verified: three per attenuation band,
    log-spaced from 31.5 Hz to about 20 kHz. */
struct FrequencyGrid
{
    static constexpr int bands = 16;
    static constexpr int pointsPerBand = 3;
    static constexpr int points = (bands - 1) * pointsPerBand + 1;
    static constexpr double lowest = 31.5;
    static constexpr double octavesPerBand = 0.62;

    static double point (int i) noexcept { return lowest * std::pow (2.0, octavesPerBand * i / pointsPerBand); }
    static double band (int i) noexcept  { return point (i * pointsPerBand); }

    using Values = std::array<float, points>;
};

inline constexpr int kEqBands = 6;

struct EqBand
{
    bool enabled = false;
    FilterShape shape = FilterShape::bell;
    float frequency = 1000.0f;
    float gain = 0.0f;              // dB for the output EQ, octaves of decay time for the decay EQ
    float q = 1.0f;

    bool operator== (const EqBand&) const = default;
};

using EqBands = std::array<EqBand, kEqBands>;

inline constexpr float kMinDecaySeconds = 0.05f;
inline constexpr float kMaxDecaySeconds = 120.0f;

/** Change of decay time, in octaves, that a decay EQ band makes at a frequency. */
inline double decayBandOctaves (const EqBand& band, double frequency) noexcept
{
    if (! band.enabled || std::abs (band.gain) < 1.0e-4f)
        return 0.0;

    // Take the shape of a 12 dB filter and rescale it: only the shape matters here.
    constexpr auto reference = 12.0;
    const auto shape = band.shape == FilterShape::lowShelf || band.shape == FilterShape::highShelf ? band.shape : FilterShape::bell;
    const auto prototype = AnaloguePrototype::make (shape, reference, band.q);
    return band.gain * (10.0 * std::log10 (prototype.magnitudeSquared (frequency / band.frequency)) / reference);
}

/** `brightness` in -1..1 shifts the decay time of the treble by up to 1.5 octaves. */
inline double brightnessOctaves (float brightness, double frequency) noexcept
{
    const auto x = (frequency / 2500.0) * (frequency / 2500.0);
    return 1.5 * brightness * x / (1.0 + x);
}

inline double decayEqOctaves (const EqBands& bands, float brightness, double frequency) noexcept
{
    auto octaves = brightnessOctaves (brightness, frequency);
    for (const auto& band : bands)
        octaves += decayBandOctaves (band, frequency);
    return octaves;
}

} // namespace emp
