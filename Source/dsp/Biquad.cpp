#include "Biquad.h"

namespace emp
{

AnaloguePrototype AnaloguePrototype::make (FilterShape shape, double gainDecibels, double q) noexcept
{
    const auto a = std::pow (10.0, gainDecibels / 40.0);
    const auto r = 1.0 / q;

    switch (shape)
    {
        case FilterShape::bell:      return { 1.0, a * r, 1.0, 1.0, r / a, 1.0 };
        case FilterShape::lowShelf:
        {
            const auto s = std::sqrt (a);
            return { a * a, a * s * r, a, 1.0, s * r, a };
        }
        case FilterShape::highShelf:
        {
            const auto s = std::sqrt (a);
            return { a, a * s * r, a * a, a, s * r, 1.0 };
        }
        case FilterShape::lowCut:    return { 0.0, 0.0, 1.0, 1.0, r, 1.0 };
        case FilterShape::highCut:   return { 1.0, 0.0, 0.0, 1.0, r, 1.0 };
        case FilterShape::notch:     return { 1.0, 0.0, 1.0, 1.0, r, 1.0 };
    }

    return { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
}

BiquadCoefficients BiquadCoefficients::matched (const AnaloguePrototype& p, double frequency, double sampleRate) noexcept
{
    const auto w0 = 2.0 * kPi * frequency / sampleRate;

    // Impulse-invariant poles of the prototype scaled to w0.
    const auto sigma = 0.5 * w0 * p.a1 / p.a2;
    const auto omegaSquared = w0 * w0 * p.a0 / p.a2;
    const auto discriminant = omegaSquared - sigma * sigma;
    const auto decay = std::exp (-sigma);
    const auto a1 = discriminant >= 0.0
                        ? -2.0 * decay * std::cos (std::sqrt (discriminant))
                        : -(std::exp (-sigma + std::sqrt (-discriminant)) + std::exp (-sigma - std::sqrt (-discriminant)));
    const auto a2 = decay * decay;

    const auto square = [] (double x) { return x * x; };
    const auto da0 = square (1.0 + a1 + a2), da1 = square (1.0 - a1 + a2), da2 = -4.0 * a2;

    // Match the magnitude at DC, Nyquist, and the corner (or below Nyquist if the corner is too high).
    const auto wm = std::min (w0, 0.8 * kPi);
    const auto phi1 = square (std::sin (0.5 * wm)), phi0 = 1.0 - phi1, phi2 = 4.0 * phi0 * phi1;
    const auto db0 = p.magnitudeSquared (0.0) * da0;
    const auto db1 = p.magnitudeSquared (kPi / w0) * da1;
    const auto db2 = (p.magnitudeSquared (wm / w0) * (da0 * phi0 + da1 * phi1 + da2 * phi2) - db0 * phi0 - db1 * phi1) / phi2;

    const auto root0 = std::sqrt (db0), root1 = std::sqrt (db1);
    const auto w = 0.5 * (root0 + root1);
    const auto b0 = 0.5 * (w + std::sqrt (std::max (0.0, w * w + db2)));
    const auto b1 = 0.5 * (root0 - root1);
    const auto b2 = b0 > 1.0e-12 ? -db2 / (4.0 * b0) : 0.0;

    return { b0, b1, b2, a1, a2 };
}

double BiquadCoefficients::magnitudeSquared (double frequency, double sampleRate) const noexcept
{
    const auto w = 2.0 * kPi * std::min (frequency, 0.4999 * sampleRate) / sampleRate;
    const auto phi1 = std::sin (0.5 * w) * std::sin (0.5 * w), phi0 = 1.0 - phi1, phi2 = 4.0 * phi0 * phi1;
    const auto power = [&] (double c0, double c1, double c2)
    {
        const auto dc = c0 + c1 + c2, nyquist = c0 - c1 + c2;
        return dc * dc * phi0 + nyquist * nyquist * phi1 - 4.0 * c0 * c2 * phi2;
    };
    return std::max (0.0, power (b0, b1, b2)) / std::max (1.0e-30, power (1.0, a1, a2));
}

} // namespace emp
