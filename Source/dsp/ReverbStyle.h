#pragma once

#include "Common.h"

namespace emp
{

enum class ReverbStyle { hall, room, chamber, plate, vintage };
inline constexpr int kNumStyles = 5;

/** Everything that distinguishes one algorithm from another. The network topology is shared; the
    styles differ in how it is proportioned, fed, modulated and coloured. */
struct StyleDefinition
{
    float shortestLineMs, longestLineMs;    // delay network at a size scale of 1
    float diffusionMs;                      // longest stage of the input diffuser at a size scale of 1
    float scatterMs;                        // spread of the in-loop scattering delays at full density
    float modulationMs, modulationHz;       // at full character
    float earlyLevel;
    float dampingHz, dampingOrder;          // natural decay: T60 falls to 1/2 at this frequency
    float bassOctaves;                      // decay change below 200 Hz
    float inputHighCutHz;
    float saturationBias;                   // drive that is present even with thickness at zero
    int dispersionStages;                   // all-pass chain that makes high frequencies arrive first
};

inline const StyleDefinition& styleDefinition (ReverbStyle style) noexcept
{
    static constexpr std::array<StyleDefinition, kNumStyles> styles { {
        // short  long   diff   scat  modMs modHz early  damp    ord   bass   hicut    sat   disp
        { 23.0f, 71.0f, 34.0f, 5.0f, 0.45f, 0.55f, 1.0f, 7000.0f, 1.6f,  0.25f, 20000.0f, 0.00f, 0 },   // hall
        { 11.0f, 37.0f, 15.0f, 3.0f, 0.20f, 0.40f, 1.4f, 9000.0f, 1.4f,  0.00f, 20000.0f, 0.00f, 0 },   // room
        { 15.0f, 47.0f, 27.0f, 5.5f, 0.28f, 0.70f, 0.7f, 6000.0f, 1.3f, -0.20f, 17000.0f, 0.02f, 0 },   // chamber
        {  9.0f, 33.0f, 9.0f,  7.0f, 0.18f, 0.90f, 0.0f, 9500.0f, 1.0f, -0.35f, 20000.0f, 0.03f, 24 },  // plate
        { 29.0f, 89.0f, 22.0f, 2.0f, 1.10f, 0.85f, 0.5f, 4500.0f, 1.5f,  0.35f, 10000.0f, 0.08f, 0 }    // vintage
    } };
    return styles[static_cast<std::size_t> (style)];
}

/** Octaves by which a style's natural decay departs from the mid-band time. */
inline double styleDecayOctaves (ReverbStyle style, double frequency) noexcept
{
    const auto& s = styleDefinition (style);
    const auto treble = -std::log2 (1.0 + std::pow (frequency / s.dampingHz, static_cast<double> (s.dampingOrder)));
    const auto bass = s.bassOctaves / (1.0 + (frequency / 200.0) * (frequency / 200.0));
    return treble + bass;
}

/** Maps the 0..1 space control to a scale for all time constants of the late reverb. */
inline float spaceToScale (float space) noexcept    { return 0.30f * std::pow (2.0f, 2.9f * space); }

/** Length in metres of the modelled room. */
inline float spaceToMetres (float space) noexcept   { return 4.0f * std::pow (2.0f, 4.0f * space); }

} // namespace emp
