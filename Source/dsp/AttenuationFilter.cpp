#include "AttenuationFilter.h"

namespace emp
{

namespace
{
    constexpr float kBellDamping = 1.0f / 1.45f;
    constexpr float kShelfDamping = 1.0f / 0.6f;
    constexpr int kNewtonSteps = 3;

    constexpr bool isShelfBand (int band) noexcept { return band == 0 || band == FrequencyGrid::bands - 1; }

    /** Squared magnitude of a section with amplitude `a` (the square root of its linear gain), at the
        squared, warped frequency ratio `x`. */
    float sectionPower (int band, float a, float x) noexcept
    {
        const auto square = [] (float v) { return v * v; };

        if (! isShelfBand (band))
        {
            const auto common = square (1.0f - x);
            return (common + square (a * kBellDamping) * x) / (common + square (kBellDamping / a) * x);
        }

        // Low shelf; the high shelf is its mirror image in frequency.
        const auto y = band == 0 ? x : 1.0f / x;
        const auto r = a * square (kShelfDamping) * y;
        return square (a) * (square (a - y) + r) / (square (1.0f - a * y) + r);
    }
}

double AttenuationFilter::designFrequency (int point) const noexcept
{
    const auto nyquist = 0.5 * fs;
    if (point < kGridPoints)
        return std::min (FrequencyGrid::point (point), 0.98 * nyquist);

    const auto top = std::min (FrequencyGrid::point (kGridPoints - 1), 0.98 * nyquist);
    switch (point - kGridPoints)
    {
        case 0:  return 0.0;
        case 1:  return 16.0;
        case 2:  return top + 0.33 * (nyquist - top);
        case 3:  return top + 0.67 * (nyquist - top);
        default: return nyquist;
    }
}

void AttenuationFilter::prepare (double sampleRate)
{
    fs = sampleRate;
    constexpr auto prototypeGain = 2.0f;
    interaction[0].fill (1.0);

    for (int b = 0; b < kBands; ++b)
    {
        const auto band = static_cast<std::size_t> (b);
        warped[band] = std::tan (kPi * std::min (FrequencyGrid::band (b), 0.45 * fs) / fs);

        for (int k = 0; k < kPoints; ++k)
        {
            const auto point = static_cast<std::size_t> (k);
            const auto ratio = std::tan (kPi * std::min (designFrequency (k), 0.49999 * fs) / fs) / warped[band];
            ratioSquared[band][point] = static_cast<float> (std::clamp (ratio * ratio, 1.0e-6, 1.0e6));
            interaction[band + 1][point] = 10.0 * std::log10 (sectionPower (b, std::pow (10.0f, prototypeGain / 40.0f), ratioSquared[band][point]))
                                         / prototypeGain;
        }
    }

    for (auto& row : gains)
        row.fill (0.0f);
    updateSections();
    finishGlide();
    reset();
}

void AttenuationFilter::reset() noexcept
{
    for (auto& section : sections)
    {
        std::fill (std::begin (section.s1), std::end (section.s1), 0.0f);
        std::fill (std::begin (section.s2), std::end (section.s2), 0.0f);
    }
}

/** Turns the band gains into the coefficients that the filters are to reach. */
void AttenuationFilter::updateSections() noexcept
{
    for (std::size_t i = 0; i < kLines; ++i)
        wantedBroadband[i] = decibelsToGain (gains[0][i]);

    for (int b = 0; b < kBands; ++b)
    {
        const auto band = static_cast<std::size_t> (b);
        auto& section = sections[band];
        auto& [a1, a2, a3, m0, m1, m2] = section.wanted;
        const auto g0 = static_cast<float> (warped[band]);
        section.wantedActive = false;

        for (std::size_t i = 0; i < kLines; ++i)
        {
            const auto gain = gains[band + 1][i];
            section.wantedActive = section.wantedActive || std::abs (gain) > 1.0e-4f;

            const auto a = std::exp (gain * 0.057564627f);       // 10^(gain / 40)
            auto g = g0, k = kBellDamping / a;

            if (! isShelfBand (b))
            {
                m0[i] = 1.0f;
                m1[i] = k * (a * a - 1.0f);
                m2[i] = 0.0f;
            }
            else
            {
                const auto root = std::sqrt (a);
                k = kShelfDamping;
                g = b == 0 ? g0 / root : g0 * root;
                m0[i] = b == 0 ? 1.0f : a * a;
                m1[i] = b == 0 ? k * (a - 1.0f) : k * (1.0f - a) * a;
                m2[i] = b == 0 ? a * a - 1.0f : 1.0f - a * a;
            }

            a1[i] = 1.0f / (1.0f + g * (g + k));
            a2[i] = g * a1[i];
            a3[i] = g * a2[i];
        }
    }
}

void AttenuationFilter::finishGlide() noexcept
{
    glideRemaining = 0;
    broadband = wantedBroadband;

    for (auto& section : sections)
    {
        section.now = section.wanted;
        section.active = section.wantedActive;
    }
}

void AttenuationFilter::evaluate (LineResponse& response) const noexcept
{
    std::array<std::array<float, kLines>, kBands> amplitude;
    for (std::size_t b = 0; b < kBands; ++b)
        for (std::size_t i = 0; i < kLines; ++i)
            amplitude[b][i] = std::exp (gains[b + 1][i] * 0.057564627f);

    for (std::size_t k = 0; k < kPoints; ++k)
    {
        std::array<float, kLines> product;
        product.fill (1.0f);

        for (int b = 0; b < kBands; ++b)
        {
            const auto band = static_cast<std::size_t> (b);
            if (sections[band].wantedActive)
                for (std::size_t i = 0; i < kLines; ++i)
                    product[i] *= sectionPower (b, amplitude[band][i], ratioSquared[band][k]);
        }

        for (std::size_t i = 0; i < kLines; ++i)
            response[k][i] = gains[0][i] + 4.3429448f * std::log (std::max (product[i], 1.0e-20f));
    }
}

/** Cholesky factor of the weighted normal equations, with reciprocals on the diagonal. */
AttenuationFilter::NormalMatrix AttenuationFilter::factorise (const std::array<double, kPoints>& weights) const noexcept
{
    constexpr auto ridge = 2.0e-3;      // keeps the band gains small where they hardly matter
    NormalMatrix m {};

    for (std::size_t r = 0; r < kUnknowns; ++r)
    {
        std::array<double, kPoints> weighted;
        for (std::size_t k = 0; k < kPoints; ++k)
            weighted[k] = weights[k] * interaction[r][k];

        for (std::size_t c = 0; c <= r; ++c)
        {
            auto sum = r == c && r > 0 ? ridge : 1.0e-9;
            for (std::size_t k = 0; k < kPoints; ++k)
                sum += weighted[k] * interaction[c][k];
            for (std::size_t j = 0; j < c; ++j)
                sum -= m[r][j] * m[c][j];

            m[r][c] = r == c ? 1.0 / std::sqrt (std::max (sum, 1.0e-12)) : sum * m[c][c];
        }
    }

    return m;
}

void AttenuationFilter::addCorrection (const LineResponse& error, const std::array<double, kPoints>& weights, const NormalMatrix& factor) noexcept
{
    std::array<std::array<double, kLines>, kUnknowns> x {};

    for (std::size_t r = 0; r < kUnknowns; ++r)
        for (std::size_t k = 0; k < kPoints; ++k)
        {
            const auto w = weights[k] * interaction[r][k];
            for (std::size_t i = 0; i < kLines; ++i)
                x[r][i] += w * static_cast<double> (error[k][i]);
        }

    for (std::size_t r = 0; r < kUnknowns; ++r)
    {
        for (std::size_t j = 0; j < r; ++j)
            for (std::size_t i = 0; i < kLines; ++i)
                x[r][i] -= factor[r][j] * x[j][i];
        for (auto& value : x[r])
            value *= factor[r][r];
    }

    for (std::size_t r = kUnknowns; r-- > 0;)
    {
        for (auto j = r + 1; j < kUnknowns; ++j)
            for (std::size_t i = 0; i < kLines; ++i)
                x[r][i] -= factor[j][r] * x[j][i];
        for (std::size_t i = 0; i < kLines; ++i)
        {
            x[r][i] *= factor[r][r];
            gains[r][i] = std::clamp (gains[r][i] + static_cast<float> (x[r][i]), -60.0f, 60.0f);
        }
    }
}

void AttenuationFilter::design (const FrequencyGrid::Values& decayRate,
                                const std::array<float, kLines>& lengths,
                                const FrequencyGrid::Values& readerLoss,
                                int glideSamples) noexcept
{
    LineResponse target, response;
    std::array<double, kPoints> weights;
    const auto perSample = -1.0f / static_cast<float> (fs);
    const auto slowest = *std::min_element (decayRate.begin(), decayRate.end());

    for (auto& row : gains)
        row.fill (0.0f);

    const auto startGlide = [this, glideSamples]
    {
        glideRemaining = glideSamples;
        if (glideSamples == 0)
            finishGlide();
        else
            for (auto& section : sections)
            {
                if (! section.active && section.wantedActive)
                {
                    // Start from a filter that does nothing, and from silence.
                    section.now = section.wanted;
                    section.now[3].fill (1.0f);
                    section.now[4].fill (0.0f);
                    section.now[5].fill (0.0f);
                    std::fill (std::begin (section.s1), std::end (section.s1), 0.0f);
                    std::fill (std::begin (section.s2), std::end (section.s2), 0.0f);
                }
                section.active = section.active || section.wantedActive;
            }
    };

    if (slowest <= 0.0f)
    {
        updateSections();       // lossless
        startGlide();
        return;
    }

    for (std::size_t k = 0; k < kPoints; ++k)
    {
        // The guard points continue the curve from the nearest end of the grid.
        const auto isGuard = k >= kGridPoints;
        const auto source = ! isGuard ? k : (k < kGridPoints + 2 ? 0 : static_cast<std::size_t> (kGridPoints - 1));
        const auto loss = isGuard ? 0.0f : readerLoss[source];
        const auto relative = static_cast<double> (slowest / decayRate[source]);
        weights[k] = relative * relative * (isGuard ? 0.1 : 1.0);

        for (std::size_t i = 0; i < kLines; ++i)
        {
            // Compensating the reader may never use up more than half of the loop's own loss.
            const auto ideal = decayRate[source] * perSample * lengths[i];
            target[k][i] = std::max (-60.0f, std::min (ideal - loss, 0.5f * ideal));
        }
    }

    const auto factor = factorise (weights);
    addCorrection (target, weights, factor);

    for (int step = 0; step < kNewtonSteps; ++step)
    {
        updateSections();
        evaluate (response);
        for (std::size_t k = 0; k < kPoints; ++k)
            for (std::size_t i = 0; i < kLines; ++i)
                response[k][i] = target[k][i] - response[k][i];
        addCorrection (response, weights, factor);
    }

    updateSections();
    evaluate (response);

    // Stability guarantee: from DC to Nyquist, nothing decays slower than half the rate that was
    // asked for at the slowest frequency.
    for (std::size_t i = 0; i < kLines; ++i)
    {
        auto highest = -60.0f, limit = -60.0f;
        for (std::size_t k = 0; k < kPoints; ++k)
        {
            highest = std::max (highest, response[k][i]);
            limit = std::max (limit, 0.5f * target[k][i]);
        }

        const auto excess = std::max (0.0f, highest - limit);

        gains[0][i] -= excess;
        wantedBroadband[i] = decibelsToGain (gains[0][i]);
    }

    startGlide();
}

float AttenuationFilter::responseDecibels (int line, int gridPoint) const noexcept
{
    LineResponse response;
    evaluate (response);
    return response[static_cast<std::size_t> (gridPoint)][static_cast<std::size_t> (line)];
}

template <bool isShelf, bool isGliding>
void AttenuationFilter::processSection (Section& section, float (&frames)[kMaxBlock][kLines], int numSamples, float glideStep) noexcept
{
    struct Quad
    {
        std::array<Vec4, kCoefficients> c, step;
        Vec4 s1, s2;

        Vec4 process (Vec4 x) noexcept
        {
            if constexpr (isGliding)
                for (std::size_t j = 0; j < kCoefficients; ++j)
                    c[j] = c[j] + step[j];

            const auto v3 = x - s2;
            const auto v1 = c[0] * s1 + c[1] * v3;
            const auto v2 = s2 + c[1] * s1 + c[2] * v3;
            s1 = v1 + v1 - s1;
            s2 = v2 + v2 - s2;

            if constexpr (isShelf)
                return c[3] * x + c[4] * v1 + c[5] * v2;
            else
                return x + c[4] * v1;
        }
    };

    const auto load = [&] (int i) -> Quad
    {
        Quad quad;
        for (std::size_t j = 0; j < kCoefficients; ++j)
        {
            quad.c[j] = Vec4::load (section.now[j].data() + i);
            if constexpr (isGliding)
                quad.step[j] = Vec4::set (glideStep) * (Vec4::load (section.wanted[j].data() + i) - quad.c[j]);
        }
        quad.s1 = Vec4::load (section.s1 + i);
        quad.s2 = Vec4::load (section.s2 + i);
        return quad;
    };

    const auto store = [&] (const Quad& quad, int i)
    {
        quad.s1.store (section.s1 + i);
        quad.s2.store (section.s2 + i);
        if constexpr (isGliding)
            for (std::size_t j = 0; j < kCoefficients; ++j)
                quad.c[j].store (section.now[j].data() + i);
    };

    // Two independent groups of four lines overlap in the pipeline and still fit in registers.
    for (int i = 0; i < kLines; i += 8)
    {
        auto p = load (i), q = load (i + 4);

        for (int n = 0; n < numSamples; ++n)
        {
            p.process (Vec4::load (frames[n] + i)).store (frames[n] + i);
            q.process (Vec4::load (frames[n] + i + 4)).store (frames[n] + i + 4);
        }

        store (p, i);
        store (q, i + 4);
    }
}

void AttenuationFilter::process (LineBlock& block, int numSamples) noexcept
{
    // Interleave to one row per sample, so that the recursions run in parallel across the lines.
    alignas (16) float frames[kMaxBlock][kLines];

    const auto isGliding = glideRemaining > 0;
    const auto glideStep = isGliding ? 1.0f / static_cast<float> (std::max (glideRemaining, numSamples)) : 0.0f;

    if (isGliding)
        for (std::size_t i = 0; i < kLines; ++i)
        {
            const auto step = glideStep * (wantedBroadband[i] - broadband[i]);
            for (int n = 0; n < numSamples; ++n)
                block.line[i][n] *= broadband[i] + step * static_cast<float> (n + 1);
            broadband[i] += step * static_cast<float> (numSamples);
        }

    for (int i = 0; i < kLines; i += 4)
        for (int n = 0; n < numSamples; n += 4)
        {
            auto a = Vec4::load (block.line[i] + n),     b = Vec4::load (block.line[i + 1] + n);
            auto c = Vec4::load (block.line[i + 2] + n), d = Vec4::load (block.line[i + 3] + n);
            Vec4::transpose (a, b, c, d);
            const auto gain = isGliding ? Vec4::set (1.0f) : Vec4::load (broadband.data() + i);
            (a * gain).store (frames[n] + i);
            (b * gain).store (frames[n + 1] + i);
            (c * gain).store (frames[n + 2] + i);
            (d * gain).store (frames[n + 3] + i);
        }

    for (int b = 0; b < kBands; ++b)
    {
        auto& section = sections[static_cast<std::size_t> (b)];
        if (! section.active)
            continue;

        if (isShelfBand (b))
            isGliding ? processSection<true, true> (section, frames, numSamples, glideStep)
                      : processSection<true, false> (section, frames, numSamples, 0.0f);
        else
            isGliding ? processSection<false, true> (section, frames, numSamples, glideStep)
                      : processSection<false, false> (section, frames, numSamples, 0.0f);
    }

    if (isGliding && (glideRemaining -= numSamples) <= 0)
        finishGlide();

    for (int i = 0; i < kLines; i += 4)
        for (int n = 0; n < numSamples; n += 4)
        {
            auto a = Vec4::load (frames[n] + i),     b = Vec4::load (frames[n + 1] + i);
            auto c = Vec4::load (frames[n + 2] + i), d = Vec4::load (frames[n + 3] + i);
            Vec4::transpose (a, b, c, d);
            a.store (block.line[i] + n);     b.store (block.line[i + 1] + n);
            c.store (block.line[i + 2] + n); d.store (block.line[i + 3] + n);
        }
}

} // namespace emp
