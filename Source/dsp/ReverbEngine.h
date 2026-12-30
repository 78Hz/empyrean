#pragma once

#include "Convolver.h"
#include "Dynamics.h"
#include "EarlyReflections.h"
#include "LateReverb.h"
#include "OutputEq.h"
#include "Shimmer.h"
#include <utility>

namespace emp
{

enum class Routing
{
    parallel,       // input feeds both engines
    serial          // the impulse response feeds the algorithm
};

struct EngineSettings
{
    // Engines
    float blend = 0.0f;                         // 0 = algorithm, 1 = impulse response
    Routing routing = Routing::parallel;

    // Algorithm
    ReverbStyle style = ReverbStyle::hall;
    float space = 0.5f;
    float decaySeconds = 2.0f;
    float brightness = 0.0f;                    // -1..1
    float distance = 0.5f;
    float character = 0.4f;
    float thickness = 0.0f;
    float shimmer = 0.0f;
    float shimmerSemitones = 12.0f;
    bool freeze = false;

    // Shared
    float preDelayMs = 0.0f;
    float width = 1.0f;                         // 0 = mono, 1 = natural, 2 = side only
    EqBands decayEq {}, outputEq {};
    Dynamics::Settings dynamics;
    float irGain = 1.0f;
    float mix = 0.3f;
    float outputGain = 1.0f;
    bool bypass = false;

    bool operator== (const EngineSettings&) const = default;
};

/** T60 of the algorithm at any frequency; used by the engine and by the display. */
inline double algorithmDecaySeconds (const EngineSettings& s, double frequency) noexcept
{
    const auto octaves = styleDecayOctaves (s.style, frequency) + decayEqOctaves (s.decayEq, s.brightness, frequency);
    return std::clamp (s.decaySeconds * std::exp2 (octaves), static_cast<double> (kMinDecaySeconds), static_cast<double> (kMaxDecaySeconds));
}

/** Values that the audio thread publishes for display. */
struct EngineMeters
{
    std::atomic<float> inputPeak { 0.0f }, outputPeak { 0.0f }, dynamicsGain { 1.0f };

    static constexpr std::size_t kTapSize = 8192;
    std::array<std::atomic<float>, kTapSize> wetTap {};
    std::atomic<std::uint32_t> wetTapPosition { 0 };
};

/** The complete reverb. Independent of any plug-in framework. */
class ReverbEngine
{
public:
    static constexpr double kMaxPreDelaySeconds = 2.0;
    static constexpr double kMaxResponseSeconds = 15.0;

    void prepare (double sampleRate);
    void reset() noexcept;
    void setSettings (const EngineSettings&) noexcept;

    /** In-place stereo processing of any number of samples. Real-time safe. */
    void process (float* left, float* right, int numSamples) noexcept;

    Convolver& getConvolver() noexcept              { return convolver; }
    EngineMeters& getMeters() noexcept                { return meters; }

    /** True while the engine skips all work because input and tail are silent. */
    bool isAsleep() const noexcept                  { return asleep; }

private:
    void processBlock (float* left, float* right, int numSamples) noexcept;
    void renderAlgorithm (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept;
    bool updateSleep (float inputPeak, float wetPeak, int numSamples) noexcept;
    void applyWidth (StereoBlock&, int numSamples) noexcept;
    void publish (const StereoBlock& wet, int numSamples) noexcept;
    std::array<SmoothedControl*, 9> controls() noexcept;

    double fs = 48000.0;
    EngineSettings settings;
    bool firstSettings = true;

    std::array<DelayLine, 2> preDelay;
    TapBank<1> preDelayTap;
    EarlyReflections early;
    LateReverb late;
    Shimmer shimmer;
    StereoBlock shimmerFeedback {};
    Convolver convolver;
    OutputEq eq;
    Dynamics dynamics;

    SmoothedControl algorithmGain, responseGain, serialAmount, earlyGain, lateGain, midGain, sideGain, dryGain, wetGain;
    bool algorithmRunning = true, convolverRunning = true;

    std::int64_t silentSamples = 0;
    bool asleep = false;
    EngineMeters meters;
};

} // namespace emp
