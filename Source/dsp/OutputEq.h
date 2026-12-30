#pragma once

#include "DecayCurve.h"

namespace emp
{

/** The two second-order sections that make up a band. The second is only used by the 24 dB/oct cuts. */
struct EqBandDesign
{
    std::array<AnaloguePrototype, 2> sections;
    int numSections;

    static EqBandDesign make (const EqBand& band) noexcept
    {
        if (band.shape == FilterShape::lowCut || band.shape == FilterShape::highCut)
        {
            // Butterworth alignment at the default Q of 0.71; higher Q adds resonance.
            const auto resonance = band.q / 0.70710678;
            return { { AnaloguePrototype::make (band.shape, 0.0, 0.54119610),
                       AnaloguePrototype::make (band.shape, 0.0, 1.30656296 * resonance) }, 2 };
        }

        const auto prototype = AnaloguePrototype::make (band.shape, band.gain, band.q);
        return { { prototype, prototype }, 1 };
    }
};

/** Response of a band in dB, as drawn by the interface and as realised by the filters. */
inline double eqBandDecibels (const EqBand& band, double frequency) noexcept
{
    if (! band.enabled)
        return 0.0;

    const auto design = EqBandDesign::make (band);
    auto power = 1.0;
    for (int s = 0; s < design.numSections; ++s)
        power *= design.sections[static_cast<std::size_t> (s)].magnitudeSquared (frequency / band.frequency);
    return 10.0 * std::log10 (std::max (power, 1.0e-12));
}

/** Six-band equaliser on the wet signal, with smoothly moving parameters. */
class OutputEq
{
public:
    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate;
        for (auto& band : bands)
        {
            band.amount.prepare (fs, 0.015f, 0.0f);
            band.logFrequency.prepare (fs, 0.03f, 10.0f);
            band.gain.prepare (fs, 0.03f, 0.0f);
            band.logQ.prepare (fs, 0.03f, 0.0f);
        }
    }

    void setBands (const EqBands& wanted, bool snap) noexcept
    {
        for (std::size_t i = 0; i < kEqBands; ++i)
        {
            auto& band = bands[i];
            band.wanted = wanted[i];
            band.logFrequency.setTarget (std::log2 (wanted[i].frequency));
            band.gain.setTarget (wanted[i].gain);
            band.logQ.setTarget (std::log2 (wanted[i].q));

            if (snap)
            {
                band.shape = wanted[i].shape;
                band.amount.snapTo (wanted[i].enabled ? 1.0f : 0.0f);
                snapParameters (band);
                band.state = {};
            }
        }
    }

    void process (StereoBlock& block, int numSamples) noexcept
    {
        for (auto& band : bands)
            processBand (band, block, numSamples);
    }

private:
    struct Band
    {
        EqBand wanted;
        FilterShape shape = FilterShape::bell;      // in use; differs from `wanted` while fading out
        SmoothedControl amount, logFrequency, gain, logQ;
        std::array<BiquadCoefficients, 2> coefficients;
        std::array<std::array<BiquadState, 2>, 2> state {};
        int numSections = 1;
        bool dirty = true;
    };

    static void snapParameters (Band& band) noexcept
    {
        for (auto* control : { &band.logFrequency, &band.gain, &band.logQ })
            control->snapTo (control->getTarget());
        band.dirty = true;
    }

    void processBand (Band& band, StereoBlock& block, int numSamples) noexcept
    {
        // Changing the shape is only possible in silence: fade the band out, switch, fade back in.
        const auto shapeChanging = band.shape != band.wanted.shape;
        band.amount.setTarget (band.wanted.enabled && ! shapeChanging ? 1.0f : 0.0f);
        band.amount.advance (numSamples);

        if (band.amount.isSettled() && band.amount.current() == 0.0f)
        {
            band.shape = band.wanted.shape;
            band.state = {};
            snapParameters (band);
            return;
        }

        for (auto* control : { &band.logFrequency, &band.gain, &band.logQ })
        {
            control->advance (numSamples);
            band.dirty = band.dirty || ! control->isSettled();
        }

        if (band.dirty)
        {
            const auto frequency = std::exp2 (band.logFrequency.current());
            const auto design = EqBandDesign::make ({ true, band.shape, frequency, band.gain.current(), std::exp2 (band.logQ.current()) });
            band.numSections = design.numSections;
            for (std::size_t s = 0; s < static_cast<std::size_t> (design.numSections); ++s)
                band.coefficients[s] = BiquadCoefficients::matched (design.sections[s], frequency, fs);
            band.dirty = false;
        }

        const auto step = (band.amount.current() - band.amount.blockStart()) / static_cast<float> (numSamples);

        for (std::size_t c = 0; c < 2; ++c)
            for (int n = 0; n < numSamples; ++n)
            {
                const auto x = block.ch[c][n];
                auto y = static_cast<double> (x);
                for (std::size_t s = 0; s < static_cast<std::size_t> (band.numSections); ++s)
                    y = band.state[c][s].process (band.coefficients[s], y);
                block.ch[c][n] = lerp (x, static_cast<float> (y), band.amount.blockStart() + step * static_cast<float> (n + 1));
            }
    }

    double fs = 48000.0;
    std::array<Band, kEqBands> bands;
};

} // namespace emp
