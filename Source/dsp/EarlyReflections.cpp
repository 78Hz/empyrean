#include "EarlyReflections.h"

namespace emp
{

namespace
{
    constexpr double kSpeedOfSound = 343.0;
    constexpr double kMaxMetres = 64.0;
    constexpr double kHeadRadius = 0.09;

    struct Point { double x, y, z; };

    double travelSeconds (double metres) { return metres / kSpeedOfSound; }
}

void EarlyReflections::prepare (double sampleRate)
{
    fs = sampleRate;

    // A second-order path crosses the room at most about three times along its longest diagonal.
    const auto longest = static_cast<int> (std::ceil (fs * travelSeconds (4.0 * kMaxMetres)));
    for (auto& line : lines)
        line.prepare (longest);

    fade.prepare (fs, 0.06f);
    const auto onePole = [this] (double hz) { return static_cast<float> (1.0 - std::exp (-2.0 * kPi * hz / fs)); };
    firstCoefficient = onePole (9000.0);
    secondCoefficient = onePole (5000.0);
    reset();
}

void EarlyReflections::reset() noexcept
{
    for (auto& line : lines)
        line.clear();

    firstState = secondState = {};
    if (changePending)
        current = wanted;
    changePending = false;
    fade.finish();
}

void EarlyReflections::setRoom (float lengthMetres, float distance) noexcept
{
    const Point room { 0.79 * lengthMetres, static_cast<double> (lengthMetres), 0.38 * lengthMetres + 1.6 };
    const Point listener { 0.47 * room.x, 0.24 * room.y, 1.7 };
    const auto span = room.y * (0.12 + 0.56 * distance);
    const auto spread = 0.5 * std::min (span, 0.7 * room.x);

    auto energy = 0.0;

    for (int source = 0; source < kSources; ++source)
    {
        const auto side = source == 0 ? -1.0 : 1.0;
        const Point origin { std::clamp (listener.x + side * spread, 0.05 * room.x, 0.95 * room.x),
                             listener.y + span, 0.31 * room.z + 0.3 };

        const auto distanceTo = [&] (const Point& p)
        {
            return std::sqrt ((p.x - listener.x) * (p.x - listener.x) + (p.y - listener.y) * (p.y - listener.y)
                              + (p.z - listener.z) * (p.z - listener.z));
        };
        const auto direct = distanceTo (origin);

        std::size_t firstIndex = 0, secondIndex = 6;

        // Mirror index n: 0 is the source itself, -1 the reflection in the near wall, 1 in the far wall.
        const auto mirror = [] (int n, double position, double size)
        {
            return n % 2 == 0 ? n * size + position : (n + 1) * size - position;
        };

        for (int nx = -2; nx <= 2; ++nx)
            for (int ny = -2; ny <= 2; ++ny)
                for (int nz = -2; nz <= 2; ++nz)
                {
                    const auto order = std::abs (nx) + std::abs (ny) + std::abs (nz);
                    if (order != 1 && order != 2)
                        continue;

                    const auto index = order == 1 ? firstIndex++ : secondIndex++;
                    if (index >= kImages)
                        continue;

                    const Point image { mirror (nx, origin.x, room.x), mirror (ny, origin.y, room.y), mirror (nz, origin.z, room.z) };
                    const auto path = distanceTo (image);
                    const auto lateral = (image.x - listener.x) / path;
                    const auto level = std::pow (0.82, order) / path;

                    for (int ear = 0; ear < kEars; ++ear)
                    {
                        const auto towards = ear == 0 ? -lateral : lateral;
                        const auto seconds = travelSeconds (path - direct - kHeadRadius * towards + kHeadRadius);
                        const auto gain = level * std::sqrt (0.5 * (1.0 + 0.85 * towards));
                        auto& tap = wanted.taps[static_cast<std::size_t> (ear)][static_cast<std::size_t> (source)][index];
                        tap.delay = std::clamp (static_cast<int> (std::lround (seconds * fs)), 1, lines[0].capacity() - kMaxBlock);
                        tap.gain = static_cast<float> (gain);
                        energy += gain * gain;
                    }
                }
    }

    // Unit energy per ear, so that the control changes the pattern and not the loudness.
    const auto normalise = static_cast<float> (std::sqrt (static_cast<double> (kEars) / energy));
    for (auto& ear : wanted.taps)
        for (auto& source : ear)
            for (auto& tap : source)
                tap.gain *= normalise;

    changePending = true;
}

void EarlyReflections::render (const TapSet& set, StereoBlock& first, StereoBlock& second, int numSamples) const noexcept
{
    first.clear();
    second.clear();

    for (std::size_t ear = 0; ear < kEars; ++ear)
        for (std::size_t source = 0; source < kSources; ++source)
            for (std::size_t i = 0; i < kImages; ++i)
            {
                const auto& tap = set.taps[ear][source][i];
                const auto* x = lines[source].at (tap.delay + numSamples);
                auto* y = i < 6 ? first.ch[ear] : second.ch[ear];
                const auto gain = tap.gain;

                for (int n = 0; n < numSamples; ++n)
                    y[n] += gain * x[n];
            }
}

void EarlyReflections::process (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept
{
    for (std::size_t s = 0; s < kSources; ++s)
        lines[s].write (input.ch[s], numSamples);

    if (changePending && ! fade.isActive())
    {
        next = wanted;
        changePending = false;
        fade.start();
    }

    StereoBlock first, second;
    render (current, first, second, numSamples);

    if (fade.isActive())
    {
        StereoBlock nextFirst, nextSecond;
        render (next, nextFirst, nextSecond, numSamples);

        for (int c = 0; c < 2; ++c)
            for (int n = 0; n < numSamples; ++n)
            {
                const auto t = std::min (1.0f, fade.value() + fade.step() * static_cast<float> (n));
                first.ch[c][n] = lerp (first.ch[c][n], nextFirst.ch[c][n], t);
                second.ch[c][n] = lerp (second.ch[c][n], nextSecond.ch[c][n], t);
            }

        if (fade.advance (numSamples))
            current = next;
    }

    // Each bounce off a wall takes away some treble.
    for (std::size_t c = 0; c < 2; ++c)
    {
        auto a = firstState[c], b = secondState[c];
        for (int n = 0; n < numSamples; ++n)
        {
            a += firstCoefficient * (first.ch[c][n] - a);
            b += secondCoefficient * (second.ch[c][n] - b);
            output.ch[c][n] = a + b;
        }
        firstState[c] = a;
        secondState[c] = b;
    }
}

} // namespace emp
