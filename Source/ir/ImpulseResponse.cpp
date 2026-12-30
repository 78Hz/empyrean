#include "ImpulseResponse.h"
#include "../dsp/Fft.h"
#include "../dsp/OutputEq.h"
#include <numeric>

namespace emp
{

namespace
{
    constexpr int kWindow = 2048;
    constexpr int kHop = kWindow / 4;
    constexpr int kBins = kWindow / 2 + 1;

    std::vector<float> hannWindow()
    {
        std::vector<float> w (kWindow);
        for (int n = 0; n < kWindow; ++n)
            w[static_cast<std::size_t> (n)] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * kPi * n / kWindow));
        return w;
    }

    bool cancelled (const ShouldCancel& c) { return c && c(); }

    /** Index of the grid point, as a real number, that a frequency corresponds to. */
    double gridPosition (double frequency) noexcept
    {
        const auto x = std::log2 (std::max (frequency, 1.0) / FrequencyGrid::lowest) * FrequencyGrid::pointsPerBand / FrequencyGrid::octavesPerBand;
        return std::clamp (x, 0.0, static_cast<double> (FrequencyGrid::points - 1));
    }

    float interpolate (const FrequencyGrid::Values& values, double frequency) noexcept
    {
        const auto x = gridPosition (frequency);
        const auto i = std::min (static_cast<std::size_t> (x), values.size() - 2);
        return lerp (values[i], values[i + 1], static_cast<float> (x - static_cast<double> (i)));
    }

    void applyFades (std::vector<float>& x, double fs, float attackMs)
    {
        const auto attack = std::min (x.size(), static_cast<std::size_t> (attackMs * 0.001 * fs));
        for (std::size_t n = 0; n < attack; ++n)
        {
            const auto t = static_cast<float> (n) / static_cast<float> (attack);
            x[n] *= t * t;
        }

        const auto release = std::min (x.size() / 8, static_cast<std::size_t> (0.05 * fs));
        for (std::size_t n = 0; n < release; ++n)
        {
            const auto t = static_cast<float> (n) / static_cast<float> (release);
            x[x.size() - 1 - n] *= t * t * (3.0f - 2.0f * t);
        }
    }

    /** Re-times the decay in the short-time Fourier domain. `slopeDecibels` holds the change in dB per
        second for each bin; time counts from the onset of the response. */
    void reshapeDecay (std::vector<float>& x, double fs, double onsetSeconds, const std::vector<float>& slopeDecibels, const ShouldCancel& cancel)
    {
        const auto window = hannWindow();
        RealFft fft (kWindow);
        AlignedBuffer time (kWindow), spectrum (kWindow);
        std::vector<float> output (x.size() + 2 * kWindow, 0.0f);

        // Hann analysis and synthesis windows at 75 % overlap sum to 1.5.
        const auto scale = 1.0f / (1.5f * kWindow);
        const auto length = static_cast<std::ptrdiff_t> (x.size());

        for (std::ptrdiff_t start = kHop - kWindow; start < length; start += kHop)
        {
            if (cancelled (cancel))
                return;

            for (std::ptrdiff_t n = 0; n < kWindow; ++n)
            {
                const auto i = start + n;
                time.data()[n] = i >= 0 && i < length ? x[static_cast<std::size_t> (i)] * window[static_cast<std::size_t> (n)] : 0.0f;
            }

            fft.forwardOrdered (time.data(), spectrum.data());

            const auto t = static_cast<float> (std::max (0.0, static_cast<double> (start + kWindow / 2) / fs - onsetSeconds));
            const auto gain = [&] (int bin) { return decibelsToGain (std::clamp (slopeDecibels[static_cast<std::size_t> (bin)] * t, -160.0f, 60.0f)); };

            spectrum.data()[0] *= gain (0);
            spectrum.data()[1] *= gain (kBins - 1);
            for (int bin = 1; bin < kBins - 1; ++bin)
            {
                const auto g = gain (bin);
                spectrum.data()[2 * bin] *= g;
                spectrum.data()[2 * bin + 1] *= g;
            }

            fft.inverseOrdered (spectrum.data(), time.data());
            for (std::ptrdiff_t n = 0; n < kWindow; ++n)
                output[static_cast<std::size_t> (start + kWindow + n)] += time.data()[n] * window[static_cast<std::size_t> (n)] * scale;
        }

        std::copy_n (output.begin() + kWindow, x.size(), x.begin());
    }

    std::size_t findOnset (const ImpulseResponse& ir)
    {
        auto peak = 0.0f;
        for (const auto& c : ir.channels)
            for (auto v : c)
                peak = std::max (peak, std::abs (v));

        for (std::size_t n = 0; n < ir.length(); ++n)
            for (const auto& c : ir.channels)
                if (std::abs (c[n]) > 0.1f * peak)
                    return n;
        return 0;
    }

    /** Slope of the backward-integrated energy, corrected for the noise floor (after ISO 3382). */
    double decayTimeFrom (const std::vector<double>& energy, double secondsPerFrame)
    {
        const auto frames = energy.size();
        if (frames < 6)
            return 0.0;

        const auto tail = std::max<std::size_t> (2, frames / 10);
        const auto noise = std::accumulate (energy.end() - static_cast<std::ptrdiff_t> (tail), energy.end(), 0.0) / static_cast<double> (tail);
        const auto peakFrame = static_cast<std::size_t> (std::max_element (energy.begin(), energy.end()) - energy.begin());

        // Integrate only the part that stands clear of the noise.
        auto last = peakFrame;
        while (last + 1 < frames && energy[last + 1] > 4.0 * noise)
            ++last;

        std::vector<double> level (last - peakFrame + 1);
        auto sum = 0.0;
        for (auto i = level.size(); i-- > 0;)
        {
            sum += std::max (0.0, energy[peakFrame + i] - noise);
            level[i] = 10.0 * std::log10 (sum + 1.0e-30);
        }

        const auto top = level.front();
        const auto regress = [&] (double from, double to)
        {
            double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
            for (std::size_t i = 0; i < level.size(); ++i)
            {
                const auto y = level[i] - top;
                if (y > from || y < to)
                    continue;
                const auto x = static_cast<double> (i) * secondsPerFrame;
                n += 1; sx += x; sy += y; sxx += x * x; sxy += x * y;
            }
            if (n < 3)
                return 0.0;
            const auto slope = (n * sxy - sx * sy) / (n * sxx - sx * sx);
            return slope < 0.0 ? -60.0 / slope : 0.0;
        };

        for (const auto range : { -30.0, -20.0, -12.0 })
            if (level.back() - top < range - 5.0)
                if (const auto t = regress (-3.0, range); t > 0.0)
                    return t;
        return regress (0.0, -60.0);
    }
}

//==============================================================================
ImpulseResponse resample (const ImpulseResponse& ir, double ratio, double newSampleRate, const ShouldCancel& cancel)
{
    // `ratio` is output samples per input sample.
    if (std::abs (ratio - 1.0) < 1.0e-9)
        return { ir.channels, newSampleRate };

    constexpr auto halfWidth = 24;
    const auto cutoff = std::min (1.0, ratio) * 0.97;
    const auto reach = halfWidth / cutoff;

    // Blackman-Harris windowed sinc, tabulated finely enough for linear interpolation.
    constexpr auto resolution = 1024;
    std::vector<float> table (halfWidth * resolution + 2, 0.0f);
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        const auto x = static_cast<double> (i) / resolution;
        const auto w = std::min (1.0, x / halfWidth);
        const auto window = 0.35875 + 0.48829 * std::cos (kPi * w) + 0.14128 * std::cos (2.0 * kPi * w) + 0.01168 * std::cos (3.0 * kPi * w);
        table[i] = static_cast<float> ((x < 1.0e-9 ? 1.0 : std::sin (kPi * x) / (kPi * x)) * window * cutoff);
    }

    ImpulseResponse result;
    result.sampleRate = newSampleRate;
    const auto length = static_cast<std::ptrdiff_t> (ir.length());
    const auto newLength = static_cast<std::ptrdiff_t> (std::ceil (static_cast<double> (length) * ratio));

    for (const auto& channel : ir.channels)
    {
        std::vector<float> out (static_cast<std::size_t> (newLength));
        for (std::ptrdiff_t n = 0; n < newLength; ++n)
        {
            if (n % 8192 == 0 && cancelled (cancel))
                return {};

            const auto centre = static_cast<double> (n) / ratio;
            const auto first = std::max<std::ptrdiff_t> (0, static_cast<std::ptrdiff_t> (std::ceil (centre - reach)));
            const auto last = std::min (length - 1, static_cast<std::ptrdiff_t> (std::floor (centre + reach)));

            auto sum = 0.0f;
            for (auto i = first; i <= last; ++i)
            {
                const auto x = static_cast<float> (std::abs (static_cast<double> (i) - centre) * cutoff * resolution);
                const auto k = static_cast<std::size_t> (x);
                sum += channel[static_cast<std::size_t> (i)] * lerp (table[k], table[k + 1], x - static_cast<float> (k));
            }
            out[static_cast<std::size_t> (n)] = sum;
        }
        result.channels.push_back (std::move (out));
    }

    return result;
}

//==============================================================================
ResponseAnalysis analyse (const ImpulseResponse& ir)
{
    ResponseAnalysis result;
    if (ir.length() < static_cast<std::size_t> (kHop))
        return result;

    const auto onset = findOnset (ir);
    result.onsetSeconds = static_cast<float> (static_cast<double> (onset) / ir.sampleRate);

    const auto window = hannWindow();
    RealFft fft (kWindow);
    AlignedBuffer time (kWindow), spectrum (kWindow);

    // Energy per grid band and frame, summed over the channels.
    const auto frames = (ir.length() - onset) / kHop + 1;
    std::vector<std::vector<double>> energy (FrequencyGrid::points, std::vector<double> (frames, 0.0));
    std::array<double, FrequencyGrid::points> weightSum {};

    // Triangular bands on the grid, never narrower than the resolution of the transform.
    std::vector<std::vector<std::pair<int, double>>> bands (FrequencyGrid::points);
    const auto binWidth = ir.sampleRate / kWindow;
    for (int k = 0; k < FrequencyGrid::points; ++k)
    {
        const auto f = FrequencyGrid::point (k);
        const auto halfWidth = std::max (1.2 * binWidth, f * 0.16);
        for (int bin = 1; bin < kBins; ++bin)
        {
            const auto weight = 1.0 - std::abs (bin * binWidth - std::min (f, (kBins - 1) * binWidth)) / halfWidth;
            if (weight > 0.0)
            {
                bands[static_cast<std::size_t> (k)].push_back ({ bin, weight });
                weightSum[static_cast<std::size_t> (k)] += weight;
            }
        }
    }

    for (const auto& channel : ir.channels)
        for (std::size_t frame = 0; frame < frames; ++frame)
        {
            for (std::size_t n = 0; n < kWindow; ++n)
            {
                const auto i = onset + frame * kHop + n;
                time.data()[n] = i < channel.size() ? channel[i] * window[n] : 0.0f;
            }
            fft.forwardOrdered (time.data(), spectrum.data());
            spectrum.data()[1] = 0.0f;

            for (std::size_t k = 0; k < bands.size(); ++k)
                for (const auto& [bin, weight] : bands[k])
                    if (bin < kBins - 1)
                    {
                        const auto re = static_cast<double> (spectrum.data()[2 * bin]), im = static_cast<double> (spectrum.data()[2 * bin + 1]);
                        energy[k][frame] += weight * (re * re + im * im);
                    }
        }

    FrequencyGrid::Values raw {};
    const auto fallback = static_cast<float> (std::clamp (0.5 * ir.seconds(), 0.1, 2.0));
    for (std::size_t k = 0; k < raw.size(); ++k)
    {
        const auto t = decayTimeFrom (energy[k], kHop / ir.sampleRate);
        raw[k] = std::log2 (t > 0.0 ? std::clamp (static_cast<float> (t), kMinDecaySeconds, 30.0f) : fallback);
    }

    // Neighbouring bands of a real room do not differ wildly: smooth over about half an octave.
    auto levelMean = 0.0f;
    for (std::size_t k = 0; k < raw.size(); ++k)
    {
        const auto low = k > 0 ? k - 1 : k, high = std::min (k + 1, raw.size() - 1);
        result.decaySeconds[k] = std::exp2 (0.25f * raw[low] + 0.5f * raw[k] + 0.25f * raw[high]);

        const auto total = std::accumulate (energy[k].begin(), energy[k].end(), 0.0) / weightSum[k];
        result.levelDecibels[k] = static_cast<float> (10.0 * std::log10 (total / static_cast<double> (result.decaySeconds[k]) + 1.0e-20));
    }

    auto midLog = 0.0f;
    auto midCount = 0;
    for (std::size_t k = 0; k < raw.size(); ++k)
        if (const auto f = FrequencyGrid::point (static_cast<int> (k)); f > 400.0 && f < 2500.0)
        {
            midLog += std::log2 (result.decaySeconds[k]);
            levelMean += result.levelDecibels[k];
            ++midCount;
        }

    result.midDecaySeconds = std::exp2 (midLog / static_cast<float> (midCount));
    for (auto& level : result.levelDecibels)
        level = std::clamp (level - levelMean / static_cast<float> (midCount), -48.0f, 24.0f);

    result.valid = true;
    return result;
}

//==============================================================================
ImpulseResponse shapeResponse (const ImpulseResponse& source, const ResponseAnalysis& analysis, const ResponseShape& shape,
                               double sampleRate, double maxSeconds, const ShouldCancel& cancel)
{
    const auto total = source.length();
    const auto begin = std::min (total, static_cast<std::size_t> (static_cast<double> (std::clamp (shape.start, 0.0f, 1.0f)) * static_cast<double> (total)));
    auto finish = std::min (total, static_cast<std::size_t> (static_cast<double> (std::clamp (shape.end, 0.0f, 1.0f)) * static_cast<double> (total)));
    if (total == 0 || finish <= begin + 16)
        return {};

    const auto stretch = static_cast<double> (std::clamp (shape.stretch, 0.25f, 4.0f));
    finish = std::min (finish, begin + static_cast<std::size_t> (maxSeconds / stretch * source.sampleRate));

    ImpulseResponse trimmed;
    trimmed.sampleRate = source.sampleRate;
    for (const auto& c : source.channels)
        trimmed.channels.emplace_back (c.begin() + static_cast<std::ptrdiff_t> (begin), c.begin() + static_cast<std::ptrdiff_t> (finish));

    auto result = resample (trimmed, stretch * sampleRate / source.sampleRate, sampleRate, cancel);
    if (cancelled (cancel))
        return {};

    // Change in decay slope per bin: 60 / T_old - 60 / T_new, in dB per second.
    std::vector<float> slope (kBins);
    auto needsReshaping = false;
    for (int bin = 0; bin < kBins; ++bin)
    {
        const auto frequency = std::max (20.0, bin * sampleRate / kWindow);
        const auto factor = static_cast<double> (shape.decay) * std::exp2 (decayEqOctaves (shape.decayEq, shape.brightness, frequency));
        const auto original = static_cast<double> (interpolate (analysis.decaySeconds, frequency * stretch)) * stretch;
        slope[static_cast<std::size_t> (bin)] = static_cast<float> (60.0 / original * (1.0 - 1.0 / factor));
        needsReshaping = needsReshaping || std::abs (factor - 1.0) > 1.0e-3;
    }

    const auto onset = std::max (0.0, static_cast<double> (analysis.onsetSeconds) - static_cast<double> (begin) / source.sampleRate) * stretch;

    for (auto& c : result.channels)
    {
        if (needsReshaping && analysis.valid)
            reshapeDecay (c, sampleRate, onset, slope, cancel);
        if (cancelled (cancel))
            return {};

        if (shape.reverse)
            std::reverse (c.begin(), c.end());
        applyFades (c, sampleRate, shape.attackMs);
    }

    // Unit energy per output for uncorrelated inputs, which matches the loudness of the algorithm.
    auto energy = 0.0;
    for (const auto& c : result.channels)
        for (auto v : c)
            energy += static_cast<double> (v) * static_cast<double> (v);

    const auto outputs = result.channels.size() == 1 ? 1.0 : 2.0;
    const auto gain = energy > 0.0 ? static_cast<float> (std::sqrt (outputs / energy)) : 0.0f;
    for (auto& c : result.channels)
        for (auto& v : c)
            v *= gain;

    return result;
}

//==============================================================================
EqBands fitBands (const FrequencyGrid::Values& target, float maxGain, bool isDecay)
{
    const auto response = [isDecay] (const EqBand& band, int k)
    {
        const auto f = FrequencyGrid::point (k);
        return static_cast<float> (isDecay ? decayBandOctaves (band, f) : eqBandDecibels (band, f));
    };

    const auto initial = [&] (FilterShape shape, float frequency, float gain, float q) -> EqBand
    {
        return { true, shape, frequency, std::clamp (gain, -maxGain, maxGain), q };
    };

    EqBands bands;
    bands[0] = initial (FilterShape::lowShelf, 120.0f, 0.5f * (target[2] + target[8]), 0.7f);
    bands[5] = initial (FilterShape::highShelf, 5000.0f, 0.5f * (target[37] + target[42]), 0.7f);
    const float centres[] { 250.0f, 700.0f, 1800.0f, 9000.0f };
    for (std::size_t i = 0; i < 4; ++i)
        bands[i + 1] = initial (FilterShape::bell, centres[i], 0.0f, 0.9f);

    std::array<FrequencyGrid::Values, kEqBands> curves;
    for (std::size_t b = 0; b < bands.size(); ++b)
        for (int k = 0; k < FrequencyGrid::points; ++k)
            curves[b][static_cast<std::size_t> (k)] = response (bands[b], k);

    // The extremes of the grid are the least reliable part of a measurement.
    const auto weight = [] (std::size_t k) { return k < 3 || k > 42 ? 0.3f : 1.0f; };

    // Cyclic coordinate search with a shrinking step: six bands are far too few to need more.
    auto step = 1.0f;
    for (int round = 0; round < 60; ++round, step *= 0.93f)
        for (std::size_t b = 0; b < bands.size(); ++b)
        {
            FrequencyGrid::Values rest = target;
            for (std::size_t other = 0; other < bands.size(); ++other)
                if (other != b)
                    for (std::size_t k = 0; k < rest.size(); ++k)
                        rest[k] -= curves[other][k];

            const auto evaluate = [&] (const EqBand& band, FrequencyGrid::Values& curve)
            {
                auto cost = 0.002f * band.gain * band.gain / (maxGain * maxGain);
                for (int k = 0; k < FrequencyGrid::points; ++k)
                {
                    const auto i = static_cast<std::size_t> (k);
                    curve[i] = response (band, k);
                    cost += weight (i) * (rest[i] - curve[i]) * (rest[i] - curve[i]);
                }
                return cost;
            };

            FrequencyGrid::Values trial;
            auto best = evaluate (bands[b], curves[b]);
            const auto consider = [&] (EqBand candidate)
            {
                candidate.frequency = std::clamp (candidate.frequency, 30.0f, 18000.0f);
                candidate.gain = std::clamp (candidate.gain, -maxGain, maxGain);
                candidate.q = std::clamp (candidate.q, 0.4f, candidate.shape == FilterShape::bell ? 4.0f : 1.0f);
                if (const auto cost = evaluate (candidate, trial); cost < best)
                {
                    best = cost;
                    bands[b] = candidate;
                    curves[b] = trial;
                }
            };

            for (const auto direction : { -1.0f, 1.0f })
            {
                auto c = bands[b]; c.gain += direction * 0.25f * step * maxGain;       consider (c);
                c = bands[b]; c.frequency *= std::exp2 (direction * 0.8f * step);      consider (c);
                c = bands[b]; c.q *= std::exp2 (direction * 0.8f * step);              consider (c);
            }
        }

    for (auto& band : bands)
        if (std::abs (band.gain) < 0.015f * maxGain)
            band.enabled = false;

    return bands;
}

MatchedSettings matchAlgorithm (const ResponseAnalysis& a)
{
    MatchedSettings m;
    const auto t = a.midDecaySeconds;
    m.style = t > 1.3f ? ReverbStyle::hall : (t > 0.7f ? ReverbStyle::chamber : ReverbStyle::room);

    // A response does not reveal the size of its room; long decays usually come from large ones.
    m.space = std::clamp (0.45f + 0.18f * std::log2 (t), 0.08f, 0.95f);
    m.decaySeconds = std::clamp (t, 0.1f, 30.0f);
    m.preDelayMs = std::clamp (a.onsetSeconds * 1000.0f, 0.0f, 250.0f);

    FrequencyGrid::Values decay, level;
    for (std::size_t k = 0; k < decay.size(); ++k)
    {
        decay[k] = std::log2 (a.decaySeconds[k] / t) - static_cast<float> (styleDecayOctaves (m.style, FrequencyGrid::point (static_cast<int> (k))));
        level[k] = a.levelDecibels[k];
    }

    m.decayEq = fitBands (decay, 2.0f, true);
    m.outputEq = fitBands (level, 18.0f, false);
    return m;
}

} // namespace emp
