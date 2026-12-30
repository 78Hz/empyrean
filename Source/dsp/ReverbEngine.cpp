#include "ReverbEngine.h"

namespace emp
{

namespace
{
    constexpr float kSilence = 1.0e-7f;      // -140 dBFS

    float peakOf (const StereoBlock& block, int numSamples) noexcept
    {
        auto peak = 0.0f;
        for (const auto& c : block.ch)
            for (int n = 0; n < numSamples; ++n)
                peak = std::max (peak, std::abs (c[n]));
        return peak;
    }

    bool isOff (const SmoothedControl& control) noexcept { return control.isSettled() && control.current() == 0.0f; }

    float quarterSine (float x) noexcept { return x >= 1.0f ? 1.0f : std::sin (x * static_cast<float> (0.5 * kPi)); }
}

std::array<SmoothedControl*, 9> ReverbEngine::controls() noexcept
{
    return { &algorithmGain, &responseGain, &serialAmount, &earlyGain, &lateGain, &midGain, &sideGain, &dryGain, &wetGain };
}

void ReverbEngine::prepare (double sampleRate)
{
    fs = sampleRate;

    for (auto& line : preDelay)
        line.prepare (static_cast<int> (kMaxPreDelaySeconds * fs) + kMaxBlock);
    preDelayTap.prepare (fs, 0.05f);

    early.prepare (fs);
    late.prepare (fs);
    shimmer.prepare (fs);
    convolver.prepare (fs, kMaxResponseSeconds);
    eq.prepare (fs);
    dynamics.prepare (fs);

    for (auto* control : controls())
        control->prepare (fs, 0.02f, 0.0f);

    firstSettings = true;
    setSettings (settings);
    reset();
}

void ReverbEngine::reset() noexcept
{
    for (auto& line : preDelay)
        line.clear();
    preDelayTap.snapToTarget();

    early.reset();
    late.reset();
    shimmer.reset();
    shimmerFeedback.clear();
    convolver.reset();
    dynamics.reset();
    eq.setBands (settings.outputEq, true);

    for (auto* control : controls())
        control->snapTo (control->getTarget());

    algorithmRunning = convolverRunning = true;
    silentSamples = 0;
    asleep = false;
}

void ReverbEngine::setSettings (const EngineSettings& s) noexcept
{
    const auto snap = std::exchange (firstSettings, false);
    const auto roomChanged = snap || s.space != settings.space || s.distance != settings.distance;
    settings = s;

    LateReverb::Settings l;
    l.style = s.style;
    l.space = s.space;
    l.character = s.character;
    l.thickness = s.thickness;
    l.freeze = s.freeze;
    for (int k = 0; k < FrequencyGrid::points; ++k)
        l.decaySeconds[static_cast<std::size_t> (k)] = static_cast<float> (algorithmDecaySeconds (s, FrequencyGrid::point (k)));
    late.setSettings (l, snap);

    if (roomChanged)
        early.setRoom (spaceToMetres (s.space), s.distance);

    shimmer.set (s.freeze ? 0.0f : 0.95f * s.shimmer, s.shimmerSemitones);
    eq.setBands (s.outputEq, snap);
    dynamics.set (s.dynamics);

    const TapBank<1>::Delays delay { static_cast<int> (std::lround (std::clamp (s.preDelayMs * 0.001 * fs, 0.0, kMaxPreDelaySeconds * fs))) };
    if (snap)
        preDelayTap.snapTo (delay);
    else
        preDelayTap.setTarget (delay);

    algorithmGain.setTarget (s.blend >= 1.0f ? 0.0f : quarterSine (1.0f - s.blend));
    responseGain.setTarget (s.irGain * quarterSine (s.blend));
    serialAmount.setTarget (s.routing == Routing::serial ? 1.0f : 0.0f);

    // From up close, reflections and direct sound dominate; from afar, the diffuse field does.
    const auto proximity = 1.0f - s.distance;
    earlyGain.setTarget (styleDefinition (s.style).earlyLevel * (0.15f + 0.85f * proximity) * 0.7f);
    lateGain.setTarget (0.45f + 0.55f * quarterSine (s.distance));

    midGain.setTarget (s.width <= 1.0f ? 1.0f : 2.0f - s.width);
    sideGain.setTarget (std::min (s.width, 1.0f + 0.4142f * std::max (0.0f, s.width - 1.0f)));

    dryGain.setTarget (s.bypass ? 1.0f : (s.mix >= 1.0f ? 0.0f : quarterSine (1.0f - s.mix)) * s.outputGain);
    wetGain.setTarget (s.bypass ? 0.0f : quarterSine (s.mix) * s.outputGain);

    if (snap)
        for (auto* control : controls())
            control->snapTo (control->getTarget());
}

void ReverbEngine::process (float* left, float* right, int numSamples) noexcept
{
    for (int start = 0; start < numSamples; start += kMaxBlock)
        processBlock (left + start, right + start, std::min (kMaxBlock, numSamples - start));
}

bool ReverbEngine::updateSleep (float inputPeak, float wetPeak, int numSamples) noexcept
{
    if (inputPeak > kSilence)
    {
        silentSamples = 0;
        return asleep = false;
    }

    if (asleep || settings.freeze)
        return asleep;

    if (wetPeak > kSilence)
        silentSamples = 0;
    else
        silentSamples += numSamples;

    // Signal can be hidden in delay lines for this long without being heard at the output.
    const auto hidden = static_cast<std::int64_t> (kMaxPreDelaySeconds * fs) + late.longestDelay()
                      + convolver.activeLength() + 2 * PartitionLayout::stages.back().partition;
    return asleep = silentSamples > hidden;
}

void ReverbEngine::renderAlgorithm (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept
{
    StereoBlock reflections;
    early.process (input, reflections, numSamples);

    auto feed = input;
    for (int c = 0; c < 2; ++c)
        for (int n = 0; n < numSamples; ++n)
            feed.ch[c][n] += shimmerFeedback.ch[c][n];

    late.process (feed, output, numSamples);
    shimmer.process (output, shimmerFeedback, numSamples);

    for (int c = 0; c < 2; ++c)
    {
        earlyGain.applyGain (reflections.ch[c], numSamples);
        lateGain.applyGain (output.ch[c], numSamples);
        for (int n = 0; n < numSamples; ++n)
            output.ch[c][n] += reflections.ch[c][n];
    }
}

void ReverbEngine::applyWidth (StereoBlock& wet, int numSamples) noexcept
{
    if (midGain.isSettled() && sideGain.isSettled() && midGain.current() == 1.0f && sideGain.current() == 1.0f)
        return;

    alignas (16) float mid[kMaxBlock], side[kMaxBlock];
    for (int n = 0; n < numSamples; ++n)
    {
        mid[n] = 0.5f * (wet.ch[0][n] + wet.ch[1][n]);
        side[n] = 0.5f * (wet.ch[0][n] - wet.ch[1][n]);
    }

    midGain.applyGain (mid, numSamples);
    sideGain.applyGain (side, numSamples);

    for (int n = 0; n < numSamples; ++n)
    {
        wet.ch[0][n] = mid[n] + side[n];
        wet.ch[1][n] = mid[n] - side[n];
    }
}

void ReverbEngine::publish (const StereoBlock& wet, int numSamples) noexcept
{
    auto position = meters.wetTapPosition.load (std::memory_order_relaxed);
    for (int n = 0; n < numSamples; ++n)
        meters.wetTap[position++ % EngineMeters::kTapSize].store (0.5f * (wet.ch[0][n] + wet.ch[1][n]), std::memory_order_relaxed);
    meters.wetTapPosition.store (position, std::memory_order_release);
}

void ReverbEngine::processBlock (float* left, float* right, int numSamples) noexcept
{
    float* channels[] { left, right };
    StereoBlock dry, delayed, wet;
    dry.clear();
    wet.clear();

    for (int c = 0; c < 2; ++c)
        std::copy_n (channels[c], numSamples, dry.ch[c]);

    for (auto* control : controls())
        control->advance (numSamples);

    const auto inputPeak = peakOf (dry, numSamples);

    if (! (asleep && inputPeak <= kSilence))
    {
        preDelayTap.beginBlock();
        for (std::size_t c = 0; c < 2; ++c)
        {
            preDelay[c].write (dry.ch[c], numSamples);
            preDelayTap.read (preDelay[c], 0, delayed.ch[c], numSamples);
        }
        preDelayTap.endBlock (numSamples);

        // An engine that cannot be heard does not run, and starts again from silence.
        const auto algorithmNeeded = ! isOff (algorithmGain);
        const auto convolverNeeded = ! isOff (responseGain) || ! isOff (serialAmount);

        if (algorithmRunning && ! algorithmNeeded)
        {
            early.reset();
            late.reset();
            shimmer.reset();
            shimmerFeedback.clear();
        }
        if (convolverRunning && ! convolverNeeded)
            convolver.reset();

        algorithmRunning = algorithmNeeded;
        convolverRunning = convolverNeeded;

        StereoBlock response;
        if (convolverNeeded)
            convolver.process (delayed, response, numSamples);
        else
            response.clear();

        if (algorithmNeeded)
        {
            auto feed = delayed;
            if (! isOff (serialAmount))
            {
                const auto from = serialAmount.blockStart();
                const auto step = (serialAmount.current() - from) / static_cast<float> (numSamples);
                for (int c = 0; c < 2; ++c)
                    for (int n = 0; n < numSamples; ++n)
                        feed.ch[c][n] = lerp (feed.ch[c][n], response.ch[c][n], from + step * static_cast<float> (n));
            }

            renderAlgorithm (feed, wet, numSamples);
        }

        for (int c = 0; c < 2; ++c)
        {
            algorithmGain.applyGain (wet.ch[c], numSamples);
            responseGain.applyGain (response.ch[c], numSamples);
            for (int n = 0; n < numSamples; ++n)
                wet.ch[c][n] += response.ch[c][n];
        }

        const auto wetPeak = peakOf (wet, numSamples);
        eq.process (wet, numSamples);
        applyWidth (wet, numSamples);
        updateSleep (inputPeak, wetPeak, numSamples);
    }

    dynamics.analyse (dry, numSamples);
    dynamics.apply (wet, numSamples);

    for (int c = 0; c < 2; ++c)
    {
        wetGain.applyGain (wet.ch[c], numSamples);
        dryGain.applyGain (dry.ch[c], numSamples);
        for (int n = 0; n < numSamples; ++n)
            channels[c][n] = dry.ch[c][n] + wet.ch[c][n];
    }

    publish (wet, numSamples);

    const auto hold = [] (std::atomic<float>& meter, float value)
    {
        if (value > meter.load (std::memory_order_relaxed))
            meter.store (value, std::memory_order_relaxed);
    };
    hold (meters.inputPeak, inputPeak);
    hold (meters.outputPeak, std::max (peakOf (dry, numSamples), peakOf (wet, numSamples)));
    meters.dynamicsGain.store (dynamics.currentGain(), std::memory_order_relaxed);
}

} // namespace emp
