#include "ModulatedReader.h"

namespace emp
{

namespace
{
    double besselI0 (double x) noexcept
    {
        auto sum = 1.0, term = 1.0;
        for (int k = 1; k < 32; ++k)
        {
            term *= (0.5 * x / k) * (0.5 * x / k);
            sum += term;
        }
        return sum;
    }
}

ModulatedReader::ModulatedReader()
{
    constexpr auto beta = 5.0;
    std::array<std::array<double, kTaps>, kPhases + 1> kernel {};

    for (int p = 0; p <= kPhases; ++p)
    {
        // `fraction` moves the read point from tap 4 (0) towards the older tap 3 (1).
        const auto fraction = static_cast<double> (p) / kPhases;
        auto& row = kernel[static_cast<std::size_t> (p)];
        auto sum = 0.0;

        for (int t = 0; t < kTaps; ++t)
        {
            const auto x = static_cast<double> (t - kTaps / 2) + fraction;
            const auto sinc = std::abs (x) < 1.0e-9 ? 1.0 : std::sin (kPi * x) / (kPi * x);
            const auto r = x / (0.5 * kTaps);
            row[static_cast<std::size_t> (t)] = sinc * besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / besselI0 (beta);
            sum += row[static_cast<std::size_t> (t)];
        }

        for (auto& value : row)
            value /= sum;
    }

    // Integer delays must be exact copies: freezing the tail relies on it.
    kernel.front() = {};
    kernel.front()[kTaps / 2] = 1.0;
    kernel.back() = {};
    kernel.back()[kTaps / 2 - 1] = 1.0;

    for (std::size_t p = 0; p <= kPhases; ++p)
        for (std::size_t t = 0; t < kTaps; ++t)
        {
            table[p].tap[t] = static_cast<float> (kernel[p][t]);
            table[p].delta[t] = p < kPhases ? static_cast<float> (kernel[p + 1][t] - kernel[p][t]) : 0.0f;
        }
}

float ModulatedReader::meanGainDecibels (double frequency) const noexcept
{
    auto sum = 0.0;
    for (std::size_t p = 0; p < kPhases; ++p)
    {
        auto re = 0.0, im = 0.0;
        for (std::size_t t = 0; t < kTaps; ++t)
        {
            const auto angle = 2.0 * kPi * frequency * static_cast<double> (t);
            re += table[p].tap[t] * std::cos (angle);
            im += table[p].tap[t] * std::sin (angle);
        }
        sum += 10.0 * std::log10 (std::max (1.0e-6, re * re + im * im));
    }
    return static_cast<float> (sum / kPhases);
}

void ModulatedReader::read (const DelayLine& line, float startDelay, float endDelay, float* destination, int numSamples) const noexcept
{
    const auto whole = static_cast<int> (startDelay);

    if (startDelay == endDelay && static_cast<float> (whole) == startDelay)
    {
        std::memcpy (destination, line.at (whole), static_cast<std::size_t> (numSamples) * sizeof (float));
        return;
    }

    // Working relative to the starting delay keeps the fraction accurate for long lines.
    const auto step = (endDelay - startDelay) / static_cast<float> (numSamples);
    const auto startFraction = startDelay - static_cast<float> (whole);

    for (int n = 0; n < numSamples; ++n)
    {
        const auto offset = startFraction + step * static_cast<float> (n) + 64.0f;
        const auto integer = static_cast<int> (offset);
        const auto scaled = (offset - static_cast<float> (integer)) * static_cast<float> (kPhases);
        const auto index = static_cast<int> (scaled);
        const auto blend = Vec4::set (scaled - static_cast<float> (index));
        const auto& phase = table[static_cast<std::size_t> (index)];
        const auto* x = line.at (whole + integer - 64 - n + kTaps / 2);

        const auto lower = Vec4::load (x)     * (Vec4::load (phase.tap)     + blend * Vec4::load (phase.delta));
        const auto upper = Vec4::load (x + 4) * (Vec4::load (phase.tap + 4) + blend * Vec4::load (phase.delta + 4));
        destination[n] = (lower + upper).sum();
    }
}

} // namespace emp
