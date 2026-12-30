#pragma once

#include "AttenuationFilter.h"
#include "Diffuser.h"
#include "ModulatedReader.h"
#include "ReverbStyle.h"

namespace emp
{

/** Late reverberation: a 16-line feedback delay network.

      input -> dispersion -> diffuser --+--> [16 delay lines] -> attenuation -> soft saturation --+-> output
                                        ^                                                         |
                                        +---- Hadamard <- scattering delays <- Hadamard <---------+

    The feedback path is a paraunitary filter matrix (Schlecht & Habets, "Scattering in Feedback Delay
    Networks", 2020): the short delays between the two Hadamard transforms multiply the echo density
    on every pass, while the loop as a whole stays exactly lossless without the attenuation filters. */
class LateReverb
{
public:
    struct Settings
    {
        ReverbStyle style = ReverbStyle::hall;
        float space = 0.5f;                       // 0..1
        float character = 0.4f;                   // 0..1, modulation
        float thickness = 0.0f;                   // 0..1, density and saturation
        bool freeze = false;
        FrequencyGrid::Values decaySeconds {};    // T60 on the frequency grid
    };

    void prepare (double sampleRate);
    void reset() noexcept;
    void setSettings (const Settings&, bool snap) noexcept;
    void process (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept;

    /** Samples for which the network can hold signal before any of it reaches the output. */
    int longestDelay() const noexcept;

private:
    using LineDelays = std::array<float, kLines>;

    void updateLayout (bool snap) noexcept;
    void updateAttenuation (bool force) noexcept;
    void applyDispersion (StereoBlock&, int numSamples) noexcept;
    void readLines (LineBlock&, int numSamples) noexcept;
    void saturate (LineBlock&, int numSamples) noexcept;

    static constexpr int kMaxDispersionStages = 24;
    static constexpr int kDesignInterval = 128;

    double fs = 48000.0;
    Settings settings;

    AttenuationFilter attenuation;
    Diffuser diffuser;
    ModulatedReader reader;
    std::array<DelayLine, kLines> lines, scatterLines;
    TapBank<kLines> scatterTaps;
    std::array<float, kLines> linePosition {}, scatterPosition {}, scatterSign {};
    std::array<std::array<float, kLines>, 2> outputGain {};
    std::array<std::array<float, 8>, 2> inputSign {};

    LineDelays currentDelay {}, nextDelay {}, wantedDelay {};
    CrossfadeClock delayFade;
    float meanScatter = 0.0f;

    std::array<double, kLines> modulationPhase {}, modulationRate {};
    std::array<float, kLines> modulationValue {};
    SmoothedControl modulationDepth, modulationHz;

    FrequencyGrid::Values logDecay {}, wantedLogDecay {}, readerLoss {};
    int samplesUntilDesign = 0;
    bool designPending = true;

    SmoothedControl inputGain, feedGain, drive, dispersionMix, inputCoefficient, liveliness;
    std::array<std::array<float, kMaxDispersionStages>, 2> dispersionState {};
    std::array<std::array<float, 2>, 2> inputFilterState {};
};

} // namespace emp
