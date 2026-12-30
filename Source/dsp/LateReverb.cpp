#include "LateReverb.h"

namespace emp
{

namespace
{
    constexpr float kMaxDiffusionMs = 90.0f;
    constexpr float kMaxScatterMs = 12.0f;
    constexpr float kMaxModulationMs = 1.5f;
    constexpr float kMinLineMs = 3.0f;
    constexpr float kOutputScale = 1.0f;     // about as loud as the dry signal for programme material
}

void LateReverb::prepare (double sampleRate)
{
    fs = sampleRate;
    const auto msToSamples = 0.001 * fs;

    attenuation.prepare (fs);
    diffuser.prepare (fs, kMaxDiffusionMs);
    delayFade.prepare (fs, 0.08f);
    scatterTaps.prepare (fs, 0.08f);

    auto longest = 0.0f;
    for (int s = 0; s < kNumStyles; ++s)
        longest = std::max (longest, styleDefinition (static_cast<ReverbStyle> (s)).longestLineMs);
    longest *= spaceToScale (1.0f);

    SplitMix random (0x5245564552420001ull);

    for (std::size_t i = 0; i < kLines; ++i)
    {
        lines[i].prepare (static_cast<int> ((longest + kMaxModulationMs) * msToSamples) + 2 * kMaxBlock);
        scatterLines[i].prepare (static_cast<int> (kMaxScatterMs * msToSamples) + kMaxBlock);

        // Log-spaced lengths, jittered to avoid the regular beating of a geometric series.
        const auto jitter = i == 0 || i == kLines - 1 ? 0.0 : 0.7 * (random.nextUnit() - 0.5);
        linePosition[i] = static_cast<float> ((static_cast<double> (i) + jitter) / (kLines - 1));
        scatterPosition[i] = static_cast<float> ((static_cast<double> (i) + random.nextUnit()) / kLines);
        scatterSign[i] = random.nextUnit() < 0.5 ? -1.0f : 1.0f;
        modulationRate[i] = 0.6 + 0.8 * random.nextUnit();
        modulationPhase[i] = random.nextUnit();
    }

    for (std::size_t i = kLines - 1; i > 0; --i)
    {
        std::swap (linePosition[i], linePosition[static_cast<std::size_t> (random.nextUnit() * static_cast<double> (i + 1))]);
        std::swap (scatterPosition[i], scatterPosition[static_cast<std::size_t> (random.nextUnit() * static_cast<double> (i + 1))]);
    }

    // Two orthogonal sign patterns: the left and right outputs are uncorrelated and equally loud.
    for (std::size_t i = 0; i < kLines; ++i)
    {
        const auto common = random.nextUnit() < 0.5 ? -kOutputScale : kOutputScale;
        outputGain[0][i] = common;
        outputGain[1][i] = i % 2 == 0 ? common : -common;
    }

    for (auto& side : inputSign)
        for (auto& sign : side)
            sign = (random.nextUnit() < 0.5 ? -1.0f : 1.0f) / std::sqrt (8.0f);

    for (int k = 0; k < FrequencyGrid::points; ++k)
        readerLoss[static_cast<std::size_t> (k)] = std::max (-6.0f, reader.meanGainDecibels (std::min (0.47, FrequencyGrid::point (k) / fs)));

    modulationDepth.prepare (fs, 0.05f, 0.0f);
    modulationHz.prepare (fs, 0.05f, 0.5f);
    inputGain.prepare (fs, 0.03f, 0.0f);
    feedGain.prepare (fs, 0.03f, 1.0f);
    drive.prepare (fs, 0.03f, 0.0f);
    dispersionMix.prepare (fs, 0.03f, 0.0f);
    inputCoefficient.prepare (fs, 0.03f, 1.0f);
    liveliness.prepare (fs, 0.02f, 1.0f);

    settings.decaySeconds.fill (2.0f);
    setSettings (settings, true);
    reset();
}

void LateReverb::reset() noexcept
{
    for (auto& line : lines)
        line.clear();
    for (auto& line : scatterLines)
        line.clear();

    diffuser.reset();
    attenuation.reset();
    dispersionState = {};
    inputFilterState = {};
    setSettings (settings, true);
}

int LateReverb::longestDelay() const noexcept
{
    const auto longest = *std::max_element (wantedDelay.begin(), wantedDelay.end());
    return static_cast<int> (longest + (kMaxModulationMs + kMaxScatterMs + 2.0f * kMaxDiffusionMs) * 0.001f * static_cast<float> (fs));
}

void LateReverb::updateLayout (bool snap) noexcept
{
    const auto& style = styleDefinition (settings.style);
    const auto scale = spaceToScale (settings.space);
    const auto msToSamples = static_cast<float> (0.001 * fs);

    const auto shortest = std::max (kMinLineMs, style.shortestLineMs * scale);
    const auto ratio = style.longestLineMs / style.shortestLineMs;
    for (std::size_t i = 0; i < kLines; ++i)
        wantedDelay[i] = std::round (shortest * std::pow (ratio, linePosition[i]) * msToSamples);

    const auto density = 0.35f + 0.65f * settings.thickness;
    const auto scatterSpan = std::min (kMaxScatterMs, style.scatterMs * density * std::sqrt (scale)) * msToSamples;
    TapBank<kLines>::Delays scatter {};
    meanScatter = 0.0f;
    for (std::size_t i = 0; i < kLines; ++i)
    {
        scatter[i] = static_cast<int> (std::lround (scatterPosition[i] * scatterSpan));
        meanScatter += static_cast<float> (scatter[i]) / kLines;
    }

    scatterTaps.setTarget (scatter);
    diffuser.setLength (std::min (kMaxDiffusionMs, style.diffusionMs * scale));

    if (snap)
    {
        currentDelay = nextDelay = wantedDelay;
        delayFade.finish();
        scatterTaps.snapTo (scatter);
    }
}

void LateReverb::setSettings (const Settings& s, bool snap) noexcept
{
    const auto layoutChanged = snap || s.style != settings.style || s.space != settings.space || s.thickness != settings.thickness;
    settings = s;

    if (layoutChanged)
        updateLayout (snap);

    const auto& style = styleDefinition (s.style);

    auto midSeconds = 0.0f;
    auto midPoints = 0;
    for (int k = 0; k < FrequencyGrid::points; ++k)
    {
        const auto i = static_cast<std::size_t> (k);
        wantedLogDecay[i] = std::log2 (std::clamp (s.decaySeconds[i], kMinDecaySeconds, kMaxDecaySeconds));

        if (const auto f = FrequencyGrid::point (k); f > 250.0 && f < 4000.0)
        {
            midSeconds += s.decaySeconds[i];
            ++midPoints;
        }
    }
    midSeconds = std::max (kMinDecaySeconds, midSeconds / static_cast<float> (midPoints));

    // Normalise the energy of the tail, so that loudness does not depend on decay time or space.
    auto meanLength = meanScatter;
    for (auto d : wantedDelay)
        meanLength += d / kLines;
    const auto loss = std::pow (10.0f, -6.0f * meanLength / (static_cast<float> (fs) * midSeconds));
    inputGain.setTarget (std::sqrt (1.0f - loss));

    feedGain.setTarget (s.freeze ? 0.0f : 1.0f);
    liveliness.setTarget (s.freeze ? 0.0f : 1.0f);
    modulationDepth.setTarget (s.freeze ? 0.0f : style.modulationMs * s.character * static_cast<float> (0.001 * fs));
    modulationHz.setTarget (style.modulationHz);
    drive.setTarget (s.freeze ? 0.0f : 6.0f * (style.saturationBias + s.thickness * s.thickness));
    dispersionMix.setTarget (style.dispersionStages > 0 ? 1.0f : 0.0f);
    inputCoefficient.setTarget (style.inputHighCutHz >= 20000.0f
                                    ? 1.0f
                                    : 1.0f - std::exp (static_cast<float> (-2.0 * kPi * style.inputHighCutHz / fs)));

    if (snap)
    {
        for (auto* control : { &inputGain, &feedGain, &drive, &dispersionMix, &inputCoefficient, &liveliness, &modulationDepth, &modulationHz })
            control->snapTo (control->getTarget());
        logDecay = wantedLogDecay;
        for (std::size_t i = 0; i < kLines; ++i)
            modulationValue[i] = static_cast<float> (std::sin (2.0 * kPi * modulationPhase[i]));
        updateAttenuation (true);
    }
    else
    {
        designPending = designPending || layoutChanged || logDecay != wantedLogDecay || ! liveliness.isSettled();
    }
}

void LateReverb::updateAttenuation (bool force) noexcept
{
    if (! designPending && ! force)
        return;

    designPending = false;

    if (! force)
    {
        // Glide in the log domain, so that the decay curve morphs instead of jumping.
        const auto coefficient = 1.0f - std::exp (static_cast<float> (-kDesignInterval / (0.03 * fs)));
        for (std::size_t k = 0; k < logDecay.size(); ++k)
        {
            logDecay[k] += coefficient * (wantedLogDecay[k] - logDecay[k]);
            if (std::abs (logDecay[k] - wantedLogDecay[k]) < 1.0e-3f)
                logDecay[k] = wantedLogDecay[k];
        }

        designPending = logDecay != wantedLogDecay || ! liveliness.isSettled() || ! modulationDepth.isSettled() || delayFade.isActive();
    }

    FrequencyGrid::Values rate, loss;
    const auto readerWeight = liveliness.current() * std::min (1.0f, modulationDepth.current());
    for (std::size_t k = 0; k < rate.size(); ++k)
    {
        rate[k] = liveliness.current() * 60.0f * std::exp2 (-logDecay[k]);
        loss[k] = readerWeight * readerLoss[k];
    }

    LineDelays lengths;
    for (std::size_t i = 0; i < kLines; ++i)
        lengths[i] = meanScatter + lerp (currentDelay[i], nextDelay[i], delayFade.value());

    attenuation.design (rate, lengths, loss, force ? 0 : kDesignInterval);
}

void LateReverb::applyDispersion (StereoBlock& block, int numSamples) noexcept
{
    if (dispersionMix.isSettled() && dispersionMix.current() == 0.0f)
        return;

    // First-order all-passes delay low frequencies more than high ones, like bending waves in steel.
    constexpr auto a = -0.62f;
    const auto step = (dispersionMix.current() - dispersionMix.blockStart()) / static_cast<float> (numSamples);

    for (std::size_t c = 0; c < 2; ++c)
    {
        alignas (16) float wet[kMaxBlock];
        std::memcpy (wet, block.ch[c], sizeof (wet));

        for (auto& state : dispersionState[c])
        {
            auto s = state;
            for (int n = 0; n < numSamples; ++n)
            {
                const auto y = a * wet[n] + s;
                s = wet[n] - a * y;
                wet[n] = y;
            }
            state = s;
        }

        for (int n = 0; n < numSamples; ++n)
            block.ch[c][n] = lerp (block.ch[c][n], wet[n], dispersionMix.blockStart() + step * static_cast<float> (n));
    }
}

void LateReverb::readLines (LineBlock& block, int numSamples) noexcept
{
    if (! delayFade.isActive() && wantedDelay != currentDelay)
    {
        nextDelay = wantedDelay;
        delayFade.start();
        designPending = true;
    }

    const auto startDepth = modulationDepth.blockStart(), endDepth = modulationDepth.current();
    const auto phaseStep = modulationHz.current() * static_cast<float> (numSamples) / static_cast<float> (fs);

    for (std::size_t i = 0; i < kLines; ++i)
    {
        const auto startOffset = startDepth * modulationValue[i];
        modulationPhase[i] += phaseStep * modulationRate[i];
        modulationPhase[i] -= std::floor (modulationPhase[i]);
        modulationValue[i] = static_cast<float> (std::sin (2.0 * kPi * modulationPhase[i]));
        const auto endOffset = endDepth * modulationValue[i];

        const auto minimum = static_cast<float> (ModulatedReader::minimumDelay (numSamples));
        const auto readAt = [&] (float delay, float* destination)
        {
            reader.read (lines[i], std::max (minimum, delay + startOffset), std::max (minimum, delay + endOffset), destination, numSamples);
        };

        readAt (currentDelay[i], block.line[i]);

        if (delayFade.isActive())
        {
            alignas (16) float other[kMaxBlock];
            readAt (nextDelay[i], other);
            for (int n = 0; n < numSamples; ++n)
            {
                const auto t = std::min (1.0f, delayFade.value() + delayFade.step() * static_cast<float> (n));
                block.line[i][n] = lerp (block.line[i][n], other[n], t);
            }
        }
    }

    if (delayFade.advance (numSamples))
        currentDelay = nextDelay;
}

void LateReverb::saturate (LineBlock& block, int numSamples) noexcept
{
    if (drive.isSettled() && drive.current() == 0.0f)
        return;

    // Slope one at the origin and never expanding, so it cannot affect stability.
    const auto k = drive.current() * drive.current();
    for (auto& row : block.line)
        for (int n = 0; n < numSamples; ++n)
            row[n] /= std::sqrt (1.0f + k * row[n] * row[n]);
}

void LateReverb::process (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept
{
    for (auto* control : { &inputGain, &feedGain, &drive, &dispersionMix, &inputCoefficient, &liveliness, &modulationDepth, &modulationHz })
        control->advance (numSamples);

    if ((samplesUntilDesign -= numSamples) <= 0)
    {
        samplesUntilDesign = kDesignInterval;
        updateAttenuation (false);
    }

    auto feed = input;
    for (std::size_t c = 0; c < 2; ++c)
    {
        inputGain.applyGain (feed.ch[c], numSamples);
        feedGain.applyGain (feed.ch[c], numSamples);

        if (! inputCoefficient.isSettled() || inputCoefficient.current() != 1.0f)
        {
            const auto k = inputCoefficient.current();
            auto& [a, b] = inputFilterState[c];
            for (int n = 0; n < numSamples; ++n)
            {
                a += k * (feed.ch[c][n] - a);
                b += k * (a - b);
                feed.ch[c][n] = b;
            }
        }
    }

    applyDispersion (feed, numSamples);

    LineBlock diffused;
    for (int i = 0; i < kLines; ++i)
    {
        const auto gain = inputSign[static_cast<std::size_t> (i & 1)][static_cast<std::size_t> (i >> 1)];
        for (int n = 0; n < numSamples; ++n)
            diffused.line[i][n] = gain * feed.ch[i & 1][n];
    }
    diffuser.process (diffused, numSamples);

    LineBlock loop;
    readLines (loop, numSamples);
    attenuation.process (loop, numSamples);
    saturate (loop, numSamples);

    // The diffuser's own output fills the time before the first echoes emerge from the lines.
    output.clear();
    for (std::size_t c = 0; c < 2; ++c)
        for (std::size_t i = 0; i < kLines; ++i)
        {
            const auto gain = outputGain[c][i];
            for (int n = 0; n < numSamples; ++n)
                output.ch[c][n] += gain * (loop.line[i][n] + diffused.line[i][n]);
        }

    hadamard (loop, numSamples);
    scatterTaps.beginBlock();
    for (int i = 0; i < kLines; ++i)
    {
        const auto index = static_cast<std::size_t> (i);
        scatterLines[index].write (loop.line[i], numSamples);
        scatterTaps.read (scatterLines[index], i, loop.line[i], numSamples);

        if (scatterSign[index] < 0.0f)
            for (int n = 0; n < numSamples; ++n)
                loop.line[i][n] = -loop.line[i][n];
    }
    scatterTaps.endBlock (numSamples);
    hadamard (loop, numSamples);

    for (int i = 0; i < kLines; ++i)
    {
        for (int n = 0; n < numSamples; ++n)
            loop.line[i][n] += diffused.line[i][n];
        lines[static_cast<std::size_t> (i)].write (loop.line[i], numSamples);
    }
}

} // namespace emp
