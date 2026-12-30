#pragma once

#include "DelayLine.h"
#include "ReverbStyle.h"

namespace emp
{

/** First- and second-order reflections of a rectangular room, from the image-source method.

    A stereo pair of sources plays into the room, and every image reaches the two ears with its own
    delay, distance loss and level difference. Moving the space or distance control recomputes the
    geometry, and the old and new tap sets are cross-faded. */
class EarlyReflections
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void setRoom (float lengthMetres, float distance) noexcept;
    void process (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept;

private:
    static constexpr int kSources = 2, kEars = 2, kImages = 24;

    struct Tap { int delay; float gain; };
    struct TapSet
    {
        // Indexed by [ear][source][image]. The first six images are first-order reflections.
        std::array<std::array<std::array<Tap, kImages>, kSources>, kEars> taps {};
    };

    void render (const TapSet&, StereoBlock& first, StereoBlock& second, int numSamples) const noexcept;

    double fs = 48000.0;
    std::array<DelayLine, kSources> lines;
    TapSet current, next, wanted;
    bool changePending = false;
    CrossfadeClock fade;
    float firstCoefficient = 0.5f, secondCoefficient = 0.3f;
    std::array<float, 2> firstState {}, secondState {};
};

} // namespace emp
