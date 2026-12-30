#pragma once

#include "../dsp/DecayCurve.h"
#include "../dsp/ReverbStyle.h"
#include <functional>
#include <vector>

/** Offline processing and analysis of impulse responses. Nothing in this file is meant for the audio
    thread: everything allocates and takes milliseconds to seconds. */
namespace emp
{

struct ImpulseResponse
{
    std::vector<std::vector<float>> channels;       // 1, 2, or 4 (LL, LR, RL, RR)
    double sampleRate = 48000.0;

    std::size_t length() const noexcept  { return channels.empty() ? 0 : channels.front().size(); }
    double seconds() const noexcept      { return static_cast<double> (length()) / sampleRate; }
};

/** User-facing shaping of a loaded response. */
struct ResponseShape
{
    float start = 0.0f, end = 1.0f;     // fractions of the file
    float stretch = 1.0f;               // length factor; also shifts the resonances, like a bigger room
    float decay = 1.0f;                 // factor on the decay time
    float attackMs = 0.0f;
    bool reverse = false;
    EqBands decayEq {};
    float brightness = 0.0f;

    bool operator== (const ResponseShape&) const = default;
};

/** Decay time and spectrum of a response on the frequency grid. */
struct ResponseAnalysis
{
    FrequencyGrid::Values decaySeconds {};
    FrequencyGrid::Values levelDecibels {};     // initial level, relative to the mean
    float onsetSeconds = 0.0f;
    float midDecaySeconds = 1.0f;
    bool valid = false;
};

/** Settings for the algorithm that imitate a response. */
struct MatchedSettings
{
    ReverbStyle style = ReverbStyle::hall;
    float space = 0.5f, decaySeconds = 1.0f, preDelayMs = 0.0f;
    EqBands decayEq {}, outputEq {};
};

using ShouldCancel = std::function<bool()>;

ImpulseResponse resample (const ImpulseResponse&, double ratio, double newSampleRate, const ShouldCancel& = {});

ResponseAnalysis analyse (const ImpulseResponse&);

/** Produces the response that the convolver will play: shaped, at `sampleRate`, at unit energy. */
ImpulseResponse shapeResponse (const ImpulseResponse&, const ResponseAnalysis&, const ResponseShape&,
                               double sampleRate, double maxSeconds, const ShouldCancel& = {});

/** Fits six bands to a target curve on the frequency grid. `isDecay` selects how bands respond. */
EqBands fitBands (const FrequencyGrid::Values& target, float maxGain, bool isDecay);

MatchedSettings matchAlgorithm (const ResponseAnalysis&);

} // namespace emp
