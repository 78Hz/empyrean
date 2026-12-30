#pragma once

#include "Common.h"

namespace emp
{

/** Ducking and gating of the wet signal, both keyed by the dry input. */
class Dynamics
{
public:
    struct Settings
    {
        float duckDecibels = 0.0f;          // maximum reduction
        float duckReleaseMs = 250.0f;
        bool gateEnabled = false;
        float gateThreshold = -30.0f;       // dB
        float gateHoldMs = 200.0f;
        float gateReleaseMs = 80.0f;

        bool operator== (const Settings&) const = default;
    };

    void prepare (double sampleRate) noexcept
    {
        fs = static_cast<float> (sampleRate);
        gain.prepare (sampleRate, 0.004f, 1.0f);
        reset();
    }

    void reset() noexcept
    {
        envelope = 0.0f;
        reduction = 0.0f;
        gateGain = settings.gateEnabled ? 0.0f : 1.0f;
        holdRemaining = 0.0f;
        gain.snapTo (gateGain);
    }

    void set (const Settings& s) noexcept   { settings = s; }

    /** Follows the key signal and updates the gain for the coming block. */
    void analyse (const StereoBlock& key, int numSamples) noexcept
    {
        auto peak = 0.0f;
        for (const auto& c : key.ch)
            for (int n = 0; n < numSamples; ++n)
                peak = std::max (peak, std::abs (c[n]));

        const auto count = static_cast<float> (numSamples);
        const auto coefficient = [&] (float ms) { return 1.0f - std::exp (-count / (0.001f * ms * fs)); };

        envelope = peak > envelope ? peak : envelope + coefficient (15.0f) * (peak - envelope);
        const auto level = gainToDecibels (envelope);

        // Reduction sets in at -45 dBFS and is complete at -15 dBFS.
        const auto x = std::clamp ((level + 45.0f) / 30.0f, 0.0f, 1.0f);
        const auto wanted = settings.duckDecibels * x * x * (3.0f - 2.0f * x);
        reduction += coefficient (wanted > reduction ? 8.0f : settings.duckReleaseMs) * (wanted - reduction);

        if (! settings.gateEnabled || level > settings.gateThreshold)
        {
            holdRemaining = settings.gateHoldMs * 0.001f * fs;
            gateGain += coefficient (1.5f) * (1.0f - gateGain);
        }
        else if (holdRemaining > 0.0f)
        {
            holdRemaining -= count;
            gateGain += coefficient (1.5f) * (1.0f - gateGain);
        }
        else
        {
            gateGain -= coefficient (settings.gateReleaseMs) * gateGain;
            if (gateGain < 1.0e-5f)
                gateGain = 0.0f;
        }

        gain.setTarget (decibelsToGain (-reduction) * gateGain);
        gain.advance (numSamples);
    }

    void apply (StereoBlock& wet, int numSamples) const noexcept
    {
        for (auto& c : wet.ch)
            gain.applyGain (c, numSamples);
    }

    float currentGain() const noexcept { return gain.current(); }

private:
    float fs = 48000.0f;
    Settings settings;
    SmoothedControl gain;
    float envelope = 0.0f, reduction = 0.0f, gateGain = 1.0f, holdRemaining = 0.0f;
};

} // namespace emp
