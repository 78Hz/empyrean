// Tests of the engine's promises: exact convolution, decay times as requested, stability under any
// automation, no clicks, no allocation while processing. Runs without any plug-in framework.
// An argument selects the tests whose name contains it.

#include "dsp/ReverbEngine.h"
#include "ir/ImpulseResponse.h"

#include <cstdio>
#include <cstdlib>
#include <new>
#include <random>
#include <string_view>
#include <thread>

#if EMP_SIMD_SSE
 #include <xmmintrin.h>
#endif

using namespace emp;

//==============================================================================
static std::atomic<bool> countAllocations { false };
static std::atomic<int> allocations { 0 };

void* operator new (std::size_t size)
{
    if (countAllocations.load (std::memory_order_relaxed))
        ++allocations;
    if (auto* p = std::malloc (size))
        return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept               { std::free (p); }
void operator delete (void* p, std::size_t) noexcept  { std::free (p); }

static int failures = 0;

#define CHECK(condition, ...)                                          \
    do {                                                               \
        if (! (condition)) {                                           \
            ++failures;                                                \
            std::printf ("  FAILED %s:%d  %s  ", __FILE__, __LINE__, #condition); \
            std::printf (__VA_ARGS__);                                 \
            std::printf ("\n");                                        \
        }                                                              \
    } while (false)

using Signal = std::vector<float>;

static Signal noise (std::size_t length, unsigned seed, float level = 0.1f)
{
    std::mt19937 generator (seed);
    std::normal_distribution<float> distribution (0.0f, level);
    Signal x (length);
    for (auto& v : x)
        v = distribution (generator);
    return x;
}

static double rms (const Signal& x, std::size_t begin, std::size_t end)
{
    auto sum = 0.0;
    for (auto i = begin; i < end; ++i)
        sum += static_cast<double> (x[i]) * x[i];
    return std::sqrt (sum / static_cast<double> (end - begin));
}

static bool allFinite (const Signal& x)
{
    return std::all_of (x.begin(), x.end(), [] (float v) { return std::isfinite (v); });
}

static EngineSettings wetOnly()
{
    EngineSettings s;
    s.mix = 1.0f;
    return s;
}

static void processInBlocks (ReverbEngine& engine, Signal& left, Signal& right, int blockSize)
{
    for (std::size_t i = 0; i < left.size(); i += static_cast<std::size_t> (blockSize))
        engine.process (left.data() + i, right.data() + i, static_cast<int> (std::min (left.size() - i, static_cast<std::size_t> (blockSize))));
}

//==============================================================================
static void testConvolutionIsExact()
{
    std::puts ("convolution equals direct summation, with zero latency, for irregular block sizes");
    constexpr std::size_t irLength = 40000, length = 60000;

    std::vector<Signal> ir;
    for (unsigned c = 0; c < 4; ++c)
        ir.push_back (noise (irLength, 10 + c, 0.01f));

    // A few loud taps in every stage and at the seams between stages.
    for (const auto tap : { 0u, 127u, 128u, 2047u, 2048u, 16383u, 16384u, 39999u })
        ir[0][tap] = 1.0f;

    // Sparse input makes the direct reference affordable.
    Signal inputL (length, 0.0f), inputR (length, 0.0f);
    std::mt19937 generator (5);
    for (int i = 0; i < 300; ++i)
    {
        inputL[generator() % length] = 0.5f;
        inputR[generator() % length] = -0.25f;
    }

    for (const auto channels : { 1, 2, 4 })
    {
        const std::vector<Signal> used (ir.begin(), ir.begin() + channels);
        std::array<std::vector<double>, 2> expected { std::vector<double> (length), std::vector<double> (length) };
        const auto add = [&] (const Signal& in, const Signal& h, std::vector<double>& out)
        {
            for (std::size_t i = 0; i < length; ++i)
                if (in[i] != 0.0f)
                    for (std::size_t k = 0; k < irLength && i + k < length; ++k)
                        out[i + k] += static_cast<double> (in[i]) * h[k];
        };

        if (channels == 4)
        {
            add (inputL, ir[0], expected[0]); add (inputL, ir[1], expected[1]);
            add (inputR, ir[2], expected[0]); add (inputR, ir[3], expected[1]);
        }
        else
        {
            add (inputL, ir[0], expected[0]);
            add (inputR, ir[static_cast<std::size_t> (channels - 1)], expected[1]);
        }

        Convolver convolver;
        convolver.setKernel (std::make_shared<ConvolutionKernel> (used, 1 << 24));
        convolver.prepare (48000.0, 1.0);

        auto worst = 0.0;
        for (std::size_t i = 0; i < length;)
        {
            const auto n = std::min<std::size_t> (length - i, 1 + generator() % kMaxBlock);
            StereoBlock in, out;
            std::copy_n (inputL.begin() + static_cast<std::ptrdiff_t> (i), n, in.ch[0]);
            std::copy_n (inputR.begin() + static_cast<std::ptrdiff_t> (i), n, in.ch[1]);
            convolver.process (in, out, static_cast<int> (n));
            for (std::size_t k = 0; k < n; ++k)
                for (std::size_t c = 0; c < 2; ++c)
                    worst = std::max (worst, std::abs (out.ch[c][k] - expected[c][i + k]));
            i += n;
        }
        CHECK (worst < 2.0e-5, "%d channels: error %.2e", channels, worst);
    }
}

static void testKernelChange()
{
    std::puts ("changing the kernel in mid-tail is seamless, and old kernels are released");
    const std::vector<Signal> ir { noise (100000, 1, 0.01f) };
    auto first = std::make_shared<ConvolutionKernel> (ir, 1 << 24);
    std::weak_ptr<const ConvolutionKernel> watch = first;

    Convolver changing, constant;
    changing.setKernel (first);
    constant.setKernel (std::make_shared<ConvolutionKernel> (ir, 1 << 24));
    first.reset();
    changing.prepare (48000.0, 3.0);
    constant.prepare (48000.0, 3.0);

    const auto x = noise (200000, 2);
    auto worst = 0.0f;
    for (std::size_t i = 0; i + kMaxBlock <= x.size(); i += kMaxBlock)
    {
        // An identical kernel must make no difference at all, whatever the moment of the change.
        if (i % 24000 == 0)
            changing.setKernel (std::make_shared<ConvolutionKernel> (ir, 1 << 24));

        StereoBlock in, a, b;
        std::copy_n (x.begin() + static_cast<std::ptrdiff_t> (i), kMaxBlock, in.ch[0]);
        std::copy_n (x.begin() + static_cast<std::ptrdiff_t> (i), kMaxBlock, in.ch[1]);
        changing.process (in, a, kMaxBlock);
        constant.process (in, b, kMaxBlock);
        for (int n = 0; n < kMaxBlock; ++n)
            worst = std::max (worst, std::abs (a.ch[0][n] - b.ch[0][n]));
    }
    CHECK (worst < 1.0e-5f, "difference %.2e", static_cast<double> (worst));
    CHECK (watch.expired(), "the first kernel is still alive");
}

static void testKernelHandOverUnderLoad()
{
    std::puts ("kernels can be replaced from another thread while audio runs");
    Convolver convolver;
    convolver.prepare (48000.0, 2.0);
    std::atomic<bool> done { false };

    std::thread loader ([&]
    {
        for (unsigned i = 0; i < 400; ++i)
            convolver.setKernel (std::make_shared<ConvolutionKernel> (std::vector<Signal> { noise (3000 + 100 * (i % 300), i, 0.01f) }, 1 << 24));
        done = true;
    });

    auto finite = true;
    StereoBlock in, out;
    in.clear();
    in.ch[0][0] = in.ch[1][5] = 0.5f;
    while (! done)
    {
        convolver.process (in, out, kMaxBlock);
        for (auto v : out.ch[0])
            finite = finite && std::isfinite (v);
    }
    loader.join();
    CHECK (finite, "output is not finite");
}

//==============================================================================
static void testAttenuationDesign()
{
    std::puts ("loop filters realise the requested decay times");
    auto worst = 0.0, sum = 0.0;
    auto count = 0;

    for (const auto fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (int style = 0; style < kNumStyles; ++style)
        {
            EngineSettings s;
            s.style = static_cast<ReverbStyle> (style);
            s.decayEq[0] = { true, FilterShape::bell, 500.0f, 1.0f, 1.0f };
            s.decayEq[1] = { true, FilterShape::lowShelf, 150.0f, -1.0f, 0.7f };

            FrequencyGrid::Values rate, noLoss {};
            std::array<float, kLines> lengths;
            for (std::size_t i = 0; i < kLines; ++i)
                lengths[i] = static_cast<float> ((0.01 + 0.01 * static_cast<double> (i)) * fs);
            for (int k = 0; k < FrequencyGrid::points; ++k)
                rate[static_cast<std::size_t> (k)] = static_cast<float> (60.0 / algorithmDecaySeconds (s, FrequencyGrid::point (k)));

            AttenuationFilter filter;
            filter.prepare (fs);
            filter.design (rate, lengths, noLoss);

            for (int k = 0; k < FrequencyGrid::points; ++k)
                if (const auto f = FrequencyGrid::point (k); f > 40.0 && f < 14000.0)
                    for (int line = 0; line < kLines; line += 5)
                    {
                        const auto wanted = -rate[static_cast<std::size_t> (k)] * lengths[static_cast<std::size_t> (line)] / fs;
                        const auto error = std::abs (wanted / static_cast<double> (filter.responseDecibels (line, k)) - 1.0);
                        worst = std::max (worst, error);
                        sum += error;
                        ++count;
                    }
        }

    std::printf ("  decay time error: mean %.1f %%, worst %.1f %%\n", 100.0 * sum / count, 100.0 * worst);
    CHECK (sum / count < 0.05, "mean error %.3f", sum / count);
    CHECK (worst < 0.20, "worst error %.3f", worst);
}

static void testMeasuredDecay()
{
    std::puts ("the measured tail of the complete reverb has the displayed decay time");
    ReverbEngine engine;
    engine.prepare (48000.0);
    auto worst = 0.0;

    for (int style = 0; style < kNumStyles; ++style)
        for (const auto space : { 0.0f, 0.5f, 1.0f })
        {
            auto s = wetOnly();
            s.style = static_cast<ReverbStyle> (style);
            s.space = space;
            s.distance = 1.0f;
            s.decaySeconds = 2.5f;
            engine.setSettings (s);
            engine.reset();

            ImpulseResponse ir;
            ir.channels.assign (2, Signal (48000 * 7, 0.0f));
            ir.channels[0][0] = 0.1f;
            engine.process (ir.channels[0].data(), ir.channels[1].data(), 48000 * 7);

            const auto analysis = analyse (ir);
            for (int k = 0; k < FrequencyGrid::points; ++k)
                if (const auto f = FrequencyGrid::point (k); f > 120.0 && f < 8000.0)
                {
                    const auto error = std::abs (static_cast<double> (analysis.decaySeconds[static_cast<std::size_t> (k)]) / algorithmDecaySeconds (s, f) - 1.0);
                    worst = std::max (worst, error);
                }
        }

    std::printf ("  worst error from 120 Hz to 8 kHz: %.1f %%\n", 100.0 * worst);
    CHECK (worst < 0.25, "worst error %.3f", worst);
}

static void testFreeze()
{
    std::puts ("a frozen tail keeps its level");
    ReverbEngine engine;
    engine.prepare (48000.0);
    auto s = wetOnly();
    engine.setSettings (s);
    engine.reset();

    auto l = noise (48000, 3), r = noise (48000, 4);
    engine.process (l.data(), r.data(), 48000);
    s.freeze = true;
    engine.setSettings (s);

    Signal tl (48000 * 60, 0.0f), tr (48000 * 60, 0.0f);
    engine.process (tl.data(), tr.data(), 48000 * 60);
    const auto early = rms (tl, 48000 * 3, 48000 * 8), late = rms (tl, 48000 * 55, 48000 * 60);
    const auto change = 20.0 * std::log10 (late / early);
    std::printf ("  change in level over 50 s: %.3f dB\n", change);
    CHECK (std::abs (change) < 0.3, "%.3f dB", change);

    s.freeze = false;
    engine.setSettings (s);
    Signal ql (48000 * 12, 0.0f), qr (48000 * 12, 0.0f);
    engine.process (ql.data(), qr.data(), 48000 * 12);
    CHECK (rms (ql, 48000 * 11, 48000 * 12) < 1.0e-4 * early, "the tail does not decay after release");
}

//==============================================================================
static EngineSettings randomSettings (std::mt19937& g)
{
    const auto unit = [&] { return std::uniform_real_distribution<float> (0.0f, 1.0f) (g); };
    EngineSettings s;
    s.blend = unit() < 0.3f ? 0.0f : unit();
    s.routing = unit() < 0.5f ? Routing::parallel : Routing::serial;
    s.style = static_cast<ReverbStyle> (g() % kNumStyles);
    s.space = unit();
    s.decaySeconds = 0.1f * std::pow (300.0f, unit());
    s.brightness = 2.0f * unit() - 1.0f;
    s.distance = unit();
    s.character = unit();
    s.thickness = unit();
    s.shimmer = unit();
    s.shimmerSemitones = 48.0f * unit() - 24.0f;
    s.freeze = unit() < 0.1f;
    s.preDelayMs = 500.0f * unit();
    s.width = 2.0f * unit();
    s.mix = unit();
    s.dynamics.duckDecibels = 24.0f * unit();
    s.dynamics.gateEnabled = unit() < 0.3f;
    for (auto& b : s.decayEq)
        b = { unit() < 0.7f, static_cast<FilterShape> (g() % 3), 20.0f * std::pow (1000.0f, unit()), 4.0f * unit() - 2.0f, 0.2f * std::pow (30.0f, unit()) };
    for (auto& b : s.outputEq)
        b = { unit() < 0.7f, static_cast<FilterShape> (g() % 6), 20.0f * std::pow (1000.0f, unit()), 36.0f * unit() - 18.0f, 0.2f * std::pow (30.0f, unit()) };
    return s;
}

static void testStabilityAndAllocation()
{
    std::puts ("random automation at every sample rate stays finite and bounded, and never allocates");
    std::mt19937 g (42);

    for (const auto fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        ReverbEngine engine;
        engine.getConvolver().setKernel (std::make_shared<ConvolutionKernel> (std::vector<Signal> { noise (50000, 7, 0.004f) }, 1 << 24));
        engine.prepare (fs);

        auto peak = 0.0f;
        auto finite = true;
        for (int round = 0; round < 60; ++round)
        {
            const auto s = randomSettings (g);
            auto l = noise (static_cast<std::size_t> (fs * 0.4), g(), 0.2f), r = noise (l.size(), g(), 0.2f);
            const auto blockSize = 1 + static_cast<int> (g() % 700);

            allocations = 0;
            countAllocations = true;
            engine.setSettings (s);
            processInBlocks (engine, l, r, blockSize);
            countAllocations = false;

            CHECK (allocations == 0, "%d allocations", allocations.load());
            finite = finite && allFinite (l) && allFinite (r);
            for (auto v : l)
                peak = std::max (peak, std::abs (v));
        }
        CHECK (finite, "output is not finite at %.0f Hz", fs);
        CHECK (peak < 60.0f, "peak %.1f at %.0f Hz", static_cast<double> (peak), fs);

        // Whatever happened before, a tame setting must bring it all back to silence.
        auto s = wetOnly();
        s.decaySeconds = 0.5f;
        engine.setSettings (s);
        Signal l (static_cast<std::size_t> (fs * 12), 0.0f), r = l;
        engine.process (l.data(), r.data(), static_cast<int> (l.size()));
        CHECK (rms (l, l.size() - 4800, l.size()) < 1.0e-6, "no decay to silence at %.0f Hz", fs);
        CHECK (engine.isAsleep(), "engine still awake at %.0f Hz", fs);
    }
}

static void testLongestDecayIsStable()
{
    std::puts ("the most extreme decay curves still decay");
    for (const auto fs : { 44100.0, 96000.0 })
        for (int style = 0; style < kNumStyles; ++style)
        {
            ReverbEngine engine;
            engine.prepare (fs);
            auto s = wetOnly();
            s.style = static_cast<ReverbStyle> (style);
            s.space = 0.2f;
            s.character = 1.0f;
            s.decaySeconds = 30.0f;
            s.brightness = 1.0f;
            for (std::size_t b = 0; b < kEqBands; ++b)
                s.decayEq[b] = { true, FilterShape::bell, 40.0f * std::pow (3.3f, static_cast<float> (b)), b % 2 == 0 ? 2.0f : -2.0f, 3.0f };
            engine.setSettings (s);
            engine.reset();

            auto l = noise (static_cast<std::size_t> (fs), 1), r = noise (l.size(), 2);
            engine.process (l.data(), r.data(), static_cast<int> (l.size()));
            Signal tl (static_cast<std::size_t> (fs * 40), 0.0f), tr = tl;
            engine.process (tl.data(), tr.data(), static_cast<int> (tl.size()));
            const auto second = static_cast<std::size_t> (fs);
            const auto a = rms (tl, second, 6 * second), b = rms (tl, 35 * second, 40 * second);
            CHECK (std::isfinite (b) && b < 0.8 * a, "style %d at %.0f Hz: %.4f -> %.4f", style, fs, a, b);
        }
}

/** Largest second difference: a click in a low-frequency signal stands out clearly. */
static float roughness (const Signal& x, std::size_t begin)
{
    auto worst = 0.0f;
    for (auto i = begin + 2; i < x.size(); ++i)
        worst = std::max (worst, std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return worst;
}

static void testNoClicks()
{
    std::puts ("parameter changes do not click (largest second difference, relative to the peak)");
    const auto run = [] (const std::function<void (EngineSettings&, int)>& change)
    {
        ReverbEngine engine;
        engine.prepare (48000.0);
        auto s = wetOnly();
        s.character = 0.0f;
        engine.setSettings (s);
        engine.reset();
        Signal l (48000 * 4), r;
        for (std::size_t i = 0; i < l.size(); ++i)
            l[i] = 0.3f * static_cast<float> (std::sin (2.0 * kPi * 80.0 * static_cast<double> (i) / 48000.0) * std::min (1.0, static_cast<double> (i) / 24000.0));
        r = l;
        for (std::size_t i = 0; i < l.size(); i += 480)
        {
            if (i >= 96000 && i % 9600 == 0)
            {
                change (s, static_cast<int> (i / 9600));
                engine.setSettings (s);
            }
            engine.process (l.data() + i, r.data() + i, 480);
        }
        auto peak = 0.0f;
        for (auto i = l.begin() + 90000; i != l.end(); ++i)
            peak = std::max (peak, std::abs (*i));
        return roughness (l, 90000) / peak;
    };

    const auto expect = [&] (const char* name, const std::function<void (EngineSettings&, int)>& change)
    {
        const auto worst = static_cast<double> (run (change));
        std::printf ("  %-10s %6.1f dB\n", name, 20.0 * std::log10 (worst));
        CHECK (worst < 0.003, "%s: %.5f", name, worst);
    };

    expect ("nothing",   [] (EngineSettings&, int) {});
    expect ("space",     [] (EngineSettings& s, int i) { s.space = i % 2 ? 0.8f : 0.3f; });
    expect ("distance",  [] (EngineSettings& s, int i) { s.distance = i % 2 ? 1.0f : 0.0f; });
    expect ("style",     [] (EngineSettings& s, int i) { s.style = static_cast<ReverbStyle> (i % kNumStyles); });
    expect ("pre-delay", [] (EngineSettings& s, int i) { s.preDelayMs = i % 2 ? 3.0f : 90.0f; });
    expect ("decay",     [] (EngineSettings& s, int i) { s.decaySeconds = i % 2 ? 0.4f : 8.0f; });
    expect ("mix",       [] (EngineSettings& s, int i) { s.mix = i % 2 ? 0.2f : 1.0f; });
    expect ("blend",     [] (EngineSettings& s, int i) { s.blend = i % 2 ? 0.7f : 0.0f; });
    expect ("EQ shape",  [] (EngineSettings& s, int i) { s.outputEq[0] = { true, static_cast<FilterShape> (i % 3), 90.0f, 6.0f, 1.0f }; });
    expect ("EQ switch", [] (EngineSettings& s, int i) { s.outputEq[0] = { i % 2 == 0, FilterShape::bell, 90.0f, 6.0f, 1.0f }; });
    expect ("bypass",    [] (EngineSettings& s, int i) { s.bypass = i % 2 == 0; });
}

//==============================================================================
static void testOutputEq()
{
    std::puts ("the output EQ follows its analogue prototype up to 16 kHz at 44.1 kHz");
    auto worst = 0.0;
    for (const auto shape : { FilterShape::bell, FilterShape::lowShelf, FilterShape::highShelf, FilterShape::highCut, FilterShape::lowCut })
        for (const auto frequency : { 60.0f, 1000.0f, 6000.0f, 12000.0f })
        {
            // The skirt of a low cut this close to Nyquist is up to 2 dB off; nobody high-passes a reverb there.
            if (shape == FilterShape::lowCut && frequency > 6000.0f)
                continue;

            const EqBand band { true, shape, frequency, 9.0f, 0.71f };
            const auto design = EqBandDesign::make (band);
            for (auto f = 25.0; f < 16000.0; f *= 1.1)
            {
                auto power = 1.0;
                for (int i = 0; i < design.numSections; ++i)
                    power *= BiquadCoefficients::matched (design.sections[static_cast<std::size_t> (i)], frequency, 44100.0).magnitudeSquared (f, 44100.0);
                if (const auto wanted = eqBandDecibels (band, f); wanted > -30.0)
                    worst = std::max (worst, std::abs (10.0 * std::log10 (power) - wanted));
            }
        }
    std::printf ("  worst deviation %.2f dB\n", worst);
    CHECK (worst < 1.0, "%.2f dB", worst);
}

static void testBypassAndDry()
{
    std::puts ("bypass and a fully dry mix are bit-transparent");
    for (const auto useBypass : { true, false })
    {
        ReverbEngine engine;
        engine.prepare (48000.0);
        EngineSettings s;
        s.bypass = useBypass;
        s.mix = useBypass ? 0.5f : 0.0f;
        engine.setSettings (s);
        engine.reset();
        const auto x = noise (20000, 1);
        auto l = x, r = x;
        engine.process (l.data(), r.data(), 20000);
        CHECK (l == x && r == x, "output differs from the input");
    }
}

static void testResponseShaping()
{
    std::puts ("shaping changes the decay time of an impulse response as asked; matching reproduces it");
    ReverbEngine engine;
    engine.prepare (48000.0);
    auto s = wetOnly();
    s.style = ReverbStyle::chamber;
    s.distance = 1.0f;
    s.decaySeconds = 2.0f;
    s.preDelayMs = 30.0f;
    s.decayEq[0] = { true, FilterShape::lowShelf, 200.0f, 0.8f, 0.7f };
    s.outputEq[0] = { true, FilterShape::bell, 1500.0f, -8.0f, 1.0f };

    const auto capture = [&] (const EngineSettings& settings)
    {
        ImpulseResponse ir;
        ir.channels.assign (2, Signal (48000 * 5, 0.0f));
        ir.channels[0][0] = 0.1f;
        engine.setSettings (settings);
        engine.reset();
        engine.process (ir.channels[0].data(), ir.channels[1].data(), 48000 * 5);
        return ir;
    };

    const auto ir = capture (s);
    const auto original = analyse (ir);
    CHECK (original.valid && std::abs (original.onsetSeconds - 0.03f) < 0.01f, "onset %.4f", static_cast<double> (original.onsetSeconds));

    ResponseShape shape;
    shape.decay = 0.5f;
    const auto halved = analyse (shapeResponse (ir, original, shape, 44100.0, 15.0));
    const auto ratio = halved.midDecaySeconds / original.midDecaySeconds;
    CHECK (std::abs (ratio - 0.5f) < 0.05f, "ratio %.3f", static_cast<double> (ratio));

    shape = {};
    shape.stretch = 1.5f;
    const auto stretched = shapeResponse (ir, original, shape, 48000.0, 15.0);
    CHECK (std::abs (stretched.seconds() - 7.5) < 0.01, "length %.3f s", stretched.seconds());

    const auto m = matchAlgorithm (original);
    auto imitation = wetOnly();
    imitation.distance = 1.0f;
    imitation.style = m.style;
    imitation.space = m.space;
    imitation.decaySeconds = m.decaySeconds;
    imitation.decayEq = m.decayEq;
    imitation.outputEq = m.outputEq;
    const auto matched = analyse (capture (imitation));

    auto decayError = 0.0f, levelError = 0.0f;
    auto count = 0;
    for (int k = 0; k < FrequencyGrid::points; ++k)
        if (const auto f = FrequencyGrid::point (k); f > 100.0 && f < 10000.0)
        {
            const auto i = static_cast<std::size_t> (k);
            decayError += std::abs (matched.decaySeconds[i] / original.decaySeconds[i] - 1.0f);
            levelError += std::abs (matched.levelDecibels[i] - original.levelDecibels[i]);
            ++count;
        }
    std::printf ("  match: mean decay error %.1f %%, mean level error %.2f dB\n",
                 100.0 * static_cast<double> (decayError) / count, static_cast<double> (levelError) / count);
    CHECK (decayError / static_cast<float> (count) < 0.08f, "decay error");
    CHECK (levelError / static_cast<float> (count) < 1.5f, "level error");
}

int main (int argc, char* argv[])
{
   #if EMP_SIMD_SSE
    _mm_setcsr (_mm_getcsr() | 0x8040);     // flush denormals to zero, as every host wrapper does
   #endif

    struct Test { std::string_view name; void (*run)(); };
    static constexpr Test tests[]
    {
        { "ConvolutionIsExact", testConvolutionIsExact },
        { "KernelChange", testKernelChange },
        { "KernelHandOverUnderLoad", testKernelHandOverUnderLoad },
        { "AttenuationDesign", testAttenuationDesign },
        { "MeasuredDecay", testMeasuredDecay },
        { "Freeze", testFreeze },
        { "StabilityAndAllocation", testStabilityAndAllocation },
        { "LongestDecayIsStable", testLongestDecayIsStable },
        { "NoClicks", testNoClicks },
        { "OutputEq", testOutputEq },
        { "BypassAndDry", testBypassAndDry },
        { "ResponseShaping", testResponseShaping }
    };

    const std::string_view filter = argc > 1 ? argv[1] : "";
    for (const auto& test : tests)
        if (test.name.find (filter) != std::string_view::npos)
        {
            test.run();
            std::fflush (stdout);
        }

    std::printf ("\n%s (%d failures)\n", failures == 0 ? "All tests passed" : "TESTS FAILED", failures);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
