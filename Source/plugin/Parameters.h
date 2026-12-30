#pragma once

#include "../dsp/ReverbEngine.h"
#include "../ir/ImpulseResponse.h"
#include <juce_audio_processors/juce_audio_processors.h>

/** Identifiers, ranges and value formatting of every host-visible parameter. */
namespace param
{
    inline constexpr auto blend = "blend", routing = "routing", style = "style", space = "space", decay = "decay",
                          brightness = "brightness", distance = "distance", character = "character", thickness = "thickness",
                          shimmer = "shimmer", shimmerPitch = "shimmerPitch", freeze = "freeze",
                          preDelay = "preDelay", preDelaySync = "preDelaySync", width = "width", mix = "mix", output = "output", bypass = "bypass",
                          duck = "duck", duckRelease = "duckRelease",
                          gate = "gate", gateThreshold = "gateThreshold", gateHold = "gateHold", gateHoldSync = "gateHoldSync", gateRelease = "gateRelease",
                          irGain = "irGain", irStart = "irStart", irEnd = "irEnd", irStretch = "irStretch",
                          irDecay = "irDecay", irAttack = "irAttack", irReverse = "irReverse";

    enum class Curve { decayEq, outputEq };

    struct BandIds
    {
        juce::String enabled, shape, frequency, gain, q;
    };

    /** `band` counts from zero. */
    BandIds bandIds (Curve, int band);

    juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    /** Note length of a tempo-sync choice in quarter notes; zero means "not synced". */
    double syncQuarterNotes (int choice);

    juce::String formatSeconds (float seconds);
    juce::String formatFrequency (float hertz);
}

/** Cached access to all parameter values, for use on the audio thread. */
class ParameterReader
{
public:
    explicit ParameterReader (juce::AudioProcessorValueTreeState&);

    emp::EngineSettings engineSettings (double beatsPerMinute) const;
    emp::ResponseShape responseShape() const;

private:
    using Value = const std::atomic<float>*;

    struct Band { Value enabled, shape, frequency, gain, q; };
    using Bands = std::array<Band, emp::kEqBands>;

    static emp::EqBands read (const Bands&);

    Value blend, routing, style, space, decay, brightness, distance, character, thickness, shimmer, shimmerPitch, freeze,
          preDelay, preDelaySync, width, mix, output, bypass, duck, duckRelease, gate, gateThreshold, gateHold, gateHoldSync, gateRelease,
          irGain, irStart, irEnd, irStretch, irDecay, irAttack, irReverse;
    Bands decayEq, outputEq;
};
