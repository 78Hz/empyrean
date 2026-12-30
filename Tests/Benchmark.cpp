// Load of the engine as a share of one CPU core, in blocks of 64 samples at 48 kHz.

#include "dsp/ReverbEngine.h"

#include <chrono>
#include <cstdio>
#include <functional>
#include <random>

using namespace emp;
using Clock = std::chrono::steady_clock;

int main()
{
    constexpr auto fs = 48000.0;
    constexpr int blockSize = 64, seconds = 10;

    std::mt19937 generator (1);
    std::normal_distribution<float> distribution (0.0f, 0.1f);
    const auto noise = [&] (std::size_t n) { std::vector<float> x (n); for (auto& v : x) v = distribution (generator); return x; };

    const auto run = [&] (const char* name, const std::function<void (EngineSettings&, double)>& configure, double responseSeconds = 0.0, bool animate = false)
    {
        ReverbEngine engine;
        if (responseSeconds > 0.0)
        {
            const auto n = static_cast<std::size_t> (responseSeconds * fs);
            engine.getConvolver().setKernel (std::make_shared<ConvolutionKernel> (std::vector<std::vector<float>> { noise (n), noise (n) }, 1 << 24));
        }
        engine.prepare (fs);

        EngineSettings s;
        configure (s, 0.0);
        engine.setSettings (s);
        engine.reset();

        auto left = noise (static_cast<std::size_t> (fs) * seconds), right = left;
        auto total = 0.0;
        std::vector<double> times;
        for (std::size_t i = 0; i + blockSize <= left.size(); i += blockSize)
        {
            const auto start = Clock::now();
            if (animate && i % 512 == 0)
            {
                configure (s, static_cast<double> (i) / fs);
                engine.setSettings (s);
            }
            engine.process (left.data() + i, right.data() + i, blockSize);
            times.push_back (std::chrono::duration<double> (Clock::now() - start).count());
            total += times.back();
        }

        std::nth_element (times.begin(), times.end() - static_cast<std::ptrdiff_t> (times.size() / 1000), times.end());
        const auto high = *(times.end() - static_cast<std::ptrdiff_t> (times.size() / 1000));
        std::printf ("%-34s %5.2f %%   99.9th percentile block: %4.1f %% of its deadline\n", name, 100.0 * total / seconds, 100.0 * high * fs / blockSize);
    };

    run ("Hall",                        [] (EngineSettings&, double) {});
    run ("Plate, thickness, shimmer",   [] (EngineSettings& s, double) { s.style = ReverbStyle::plate; s.thickness = 0.6f; s.shimmer = 0.5f; });
    run ("Hall, all 12 EQ bands",       [] (EngineSettings& s, double)
    {
        for (std::size_t i = 0; i < kEqBands; ++i)
        {
            s.decayEq[i] = { true, FilterShape::bell, 60.0f * std::pow (3.0f, static_cast<float> (i)), 0.5f, 1.0f };
            s.outputEq[i] = { true, FilterShape::bell, 60.0f * std::pow (3.0f, static_cast<float> (i)), 3.0f, 1.0f };
        }
    });
    run ("Convolution, 2 s stereo",     [] (EngineSettings& s, double) { s.blend = 1.0f; }, 2.0);
    run ("Convolution, 10 s stereo",    [] (EngineSettings& s, double) { s.blend = 1.0f; }, 10.0);
    run ("Hybrid, 2 s stereo",          [] (EngineSettings& s, double) { s.blend = 0.5f; }, 2.0);
    run ("Hall, everything automated",  [] (EngineSettings& s, double t)
    {
        const auto wave = static_cast<float> (std::sin (t));
        s.space = 0.5f + 0.4f * wave;
        s.decaySeconds = 2.0f + wave;
        s.decayEq[0] = { true, FilterShape::bell, 1000.0f, wave, 1.0f };
        s.outputEq[0] = { true, FilterShape::bell, 1000.0f, 6.0f * wave, 1.0f };
    }, 0.0, true);
    return 0;
}
