#include "Diffuser.h"

namespace emp
{

void Diffuser::prepare (double sampleRate, float maxStageMilliseconds)
{
    fs = sampleRate;
    maxLength = maxStageMilliseconds;
    SplitMix random (0x48414C4F);

    for (int s = 0; s < kStages; ++s)
    {
        auto& stage = stages[static_cast<std::size_t> (s)];
        const auto span = maxStageMilliseconds * std::pow (0.5f, static_cast<float> (s));

        for (std::size_t i = 0; i < kLines; ++i)
        {
            stage.lines[i].prepare (static_cast<int> (std::ceil (span * 0.001 * fs)) + kMaxBlock);
            // One random time in each of 16 equal segments: irregular, but without gaps or clusters.
            stage.position[i] = static_cast<float> ((static_cast<double> (i) + random.nextUnit()) / kLines);
            stage.sign[i] = random.nextUnit() < 0.5 ? -1.0f : 1.0f;
        }

        // Shuffle, so that neighbouring Hadamard inputs do not carry neighbouring times.
        for (std::size_t i = kLines - 1; i > 0; --i)
            std::swap (stage.position[i], stage.position[static_cast<std::size_t> (random.nextUnit() * static_cast<double> (i + 1))]);

        stage.taps.prepare (fs, 0.05f);
    }

    length = -1.0f;
    setLength (maxStageMilliseconds);
    reset();
}

Diffuser::Taps::Delays Diffuser::delaysFor (const Stage& stage, int stageIndex, float milliseconds) const noexcept
{
    const auto span = std::min (milliseconds, maxLength) * std::pow (0.5f, static_cast<float> (stageIndex)) * 0.001f * static_cast<float> (fs);
    Taps::Delays delays {};
    for (std::size_t i = 0; i < kLines; ++i)
        delays[i] = static_cast<int> (std::lround (stage.position[i] * span));
    return delays;
}

void Diffuser::setLength (float milliseconds) noexcept
{
    if (std::abs (milliseconds - length) < 0.005f)
        return;

    length = milliseconds;
    for (int s = 0; s < kStages; ++s)
    {
        auto& stage = stages[static_cast<std::size_t> (s)];
        stage.taps.setTarget (delaysFor (stage, s, length));
    }
}

void Diffuser::reset() noexcept
{
    for (int s = 0; s < kStages; ++s)
    {
        auto& stage = stages[static_cast<std::size_t> (s)];
        for (auto& line : stage.lines)
            line.clear();
        stage.taps.snapTo (delaysFor (stage, s, length));
    }
}

void Diffuser::process (LineBlock& block, int numSamples) noexcept
{
    for (auto& stage : stages)
    {
        stage.taps.beginBlock();

        for (int i = 0; i < kLines; ++i)
        {
            const auto index = static_cast<std::size_t> (i);
            auto* x = block.line[i];
            stage.lines[index].write (x, numSamples);
            stage.taps.read (stage.lines[index], i, x, numSamples);

            if (stage.sign[index] < 0.0f)
                for (int n = 0; n < numSamples; ++n)
                    x[n] = -x[n];
        }

        stage.taps.endBlock (numSamples);
        hadamard (block, numSamples);
    }
}

} // namespace emp
