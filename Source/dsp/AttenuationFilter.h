#pragma once

#include "DecayCurve.h"
#include "Simd.h"

namespace emp
{

/** The per-line loop filters that give the delay network its frequency-dependent decay time.

    To decay by 60 dB in T60(f) seconds, a line of L samples needs a loop gain of
    -60 L / (T60(f) fs) dB at every frequency. Each line therefore gets its own graphic equaliser
    (broadband gain, 14 bells and two shelves).

    The band gains come from a least-squares fit in which errors are weighted by the inverse of the
    target. This minimises the relative error of the decay time, which is what the ear judges, rather
    than the error in dB: 0.1 dB is negligible where a line loses 10 dB per pass, and doubles the decay
    time where it loses 0.1 dB. Newton steps against the true response take care of the nonlinearity.

    After every design, the response is evaluated from DC to Nyquist, and the broadband gain is lowered
    where needed so that no line can approach unity gain: the network is stable for any curve.

    The sections are trapezoidal state-variable filters, which stay accurate in single precision at
    low frequencies and high sample rates, and tolerate coefficient changes while running. */
class AttenuationFilter
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;

    /** @param decayRate      60 / T60 at each grid point (dB per second); zero means "never decay"
        @param lengths        loop length of each line in samples
        @param readerLoss     mean gain in dB of the interpolating reader, which the design compensates
        @param glideSamples   time over which the filters move to the new design; zero to jump */
    void design (const FrequencyGrid::Values& decayRate,
                 const std::array<float, kLines>& lengths,
                 const FrequencyGrid::Values& readerLoss,
                 int glideSamples = 0) noexcept;

    void process (LineBlock& block, int numSamples) noexcept;

    /** Response of a line's filter at a grid point in dB, for tests. */
    float responseDecibels (int line, int gridPoint) const noexcept;

private:
    static constexpr int kBands = FrequencyGrid::bands;
    static constexpr int kGridPoints = FrequencyGrid::points;

    // Beyond the grid: DC and 16 Hz, then three points up to Nyquist. A filter that is only
    // constrained where the user can hear it may well exceed unity gain where they cannot.
    static constexpr int kGuardPoints = 5;
    static constexpr int kPoints = kGridPoints + kGuardPoints;
    static constexpr int kUnknowns = kBands + 1;

    /** Response in dB, indexed by [point][line]. */
    using LineResponse = std::array<std::array<float, kLines>, kPoints>;
    using NormalMatrix = std::array<std::array<double, kUnknowns>, kUnknowns>;

    /** a1, a2, a3 for the state update, then m0, m1, m2 for the output mix. */
    static constexpr int kCoefficients = 6;
    using Coefficients = std::array<std::array<float, kLines>, kCoefficients>;

    struct alignas (16) Section
    {
        Coefficients now, wanted;
        float s1[kLines], s2[kLines];
        bool active, wantedActive;
    };

    double designFrequency (int point) const noexcept;
    NormalMatrix factorise (const std::array<double, kPoints>& weights) const noexcept;
    void addCorrection (const LineResponse& error, const std::array<double, kPoints>& weights, const NormalMatrix& factor) noexcept;
    void updateSections() noexcept;
    void finishGlide() noexcept;
    void evaluate (LineResponse&) const noexcept;

    template <bool isShelf, bool isGliding>
    static void processSection (Section&, float (&frames)[kMaxBlock][kLines], int numSamples, float glideStep) noexcept;

    double fs = 48000.0;
    std::array<double, kBands> warped {};                                   // tan (w / 2) of each centre
    std::array<std::array<float, kPoints>, kBands> ratioSquared {};         // warped (f / centre)^2
    std::array<std::array<double, kPoints>, kUnknowns> interaction {};      // dB per dB of gain

    // Row 0 is the broadband gain, the others are the bands. All in dB.
    std::array<std::array<float, kLines>, kUnknowns> gains {};
    alignas (16) std::array<float, kLines> broadband {}, wantedBroadband {};
    std::array<Section, kBands> sections {};
    int glideRemaining = 0;
};

} // namespace emp
