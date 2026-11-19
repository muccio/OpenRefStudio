#include "BiquadCascade.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace openref
{

BiquadCascade::Coefficients BiquadCascade::computeBandCoefficients(const BiquadBand& band,
                                                                   double sampleRate) noexcept
{
    Coefficients out;
    if (sampleRate <= 0.0 || !band.enabled)
        return out;

    const double nyquistLimit = 0.49 * sampleRate;
    const double fc = std::clamp(band.freqHz, 5.0, nyquistLimit);
    const double q = std::max(band.q, 0.05);

    const double w0 = 2.0 * std::numbers::pi * fc / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double alpha = sinW0 / (2.0 * q);

    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a0 = 1.0, a1 = 0.0, a2 = 0.0;

    switch (band.type)
    {
        case FilterType::Peaking:
        {
            if (std::abs(band.gainDb) < 1.0e-7)
                return out;
            const double A = std::pow(10.0, band.gainDb / 40.0);
            b0 = 1.0 + alpha * A;
            b1 = -2.0 * cosW0;
            b2 = 1.0 - alpha * A;
            a0 = 1.0 + alpha / A;
            a1 = -2.0 * cosW0;
            a2 = 1.0 - alpha / A;
            break;
        }

        case FilterType::LowShelf:
        {
            if (std::abs(band.gainDb) < 1.0e-7)
                return out;
            const double A = std::pow(10.0, band.gainDb / 40.0);
            const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0) - (A - 1.0) * cosW0 + twoSqrtAAlpha);
            b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosW0);
            b2 = A * ((A + 1.0) - (A - 1.0) * cosW0 - twoSqrtAAlpha);
            a0 = (A + 1.0) + (A - 1.0) * cosW0 + twoSqrtAAlpha;
            a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosW0);
            a2 = (A + 1.0) + (A - 1.0) * cosW0 - twoSqrtAAlpha;
            break;
        }

        case FilterType::HighShelf:
        {
            if (std::abs(band.gainDb) < 1.0e-7)
                return out;
            const double A = std::pow(10.0, band.gainDb / 40.0);
            const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0) + (A - 1.0) * cosW0 + twoSqrtAAlpha);
            b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW0);
            b2 = A * ((A + 1.0) + (A - 1.0) * cosW0 - twoSqrtAAlpha);
            a0 = (A + 1.0) - (A - 1.0) * cosW0 + twoSqrtAAlpha;
            a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosW0);
            a2 = (A + 1.0) - (A - 1.0) * cosW0 - twoSqrtAAlpha;
            break;
        }

        case FilterType::LowPass:
        {
            b0 = (1.0 - cosW0) * 0.5;
            b1 = 1.0 - cosW0;
            b2 = (1.0 - cosW0) * 0.5;
            a0 = 1.0 + alpha;
            a1 = -2.0 * cosW0;
            a2 = 1.0 - alpha;
            break;
        }

        case FilterType::HighPass:
        {
            b0 = (1.0 + cosW0) * 0.5;
            b1 = -(1.0 + cosW0);
            b2 = (1.0 + cosW0) * 0.5;
            a0 = 1.0 + alpha;
            a1 = -2.0 * cosW0;
            a2 = 1.0 - alpha;
            break;
        }
    }

    if (std::abs(a0) > 1.0e-18)
    {
        const double invA0 = 1.0 / a0;
        out.b0 = b0 * invA0;
        out.b1 = b1 * invA0;
        out.b2 = b2 * invA0;
        out.a1 = a1 * invA0;
        out.a2 = a2 * invA0;
    }

    return out;
}

double BiquadCascade::evaluateCoefficientsMagSquared(const Coefficients& c, double omegaRad) noexcept
{
    const double cos1 = std::cos(omegaRad);
    const double sin1 = std::sin(omegaRad);
    const double cos2 = std::cos(2.0 * omegaRad);
    const double sin2 = std::sin(2.0 * omegaRad);

    const double numRe = c.b0 + c.b1 * cos1 + c.b2 * cos2;
    const double numIm = -c.b1 * sin1 - c.b2 * sin2;

    const double denRe = 1.0 + c.a1 * cos1 + c.a2 * cos2;
    const double denIm = -c.a1 * sin1 - c.a2 * sin2;

    const double numMagSq = numRe * numRe + numIm * numIm;
    const double denMagSq = denRe * denRe + denIm * denIm;

    if (denMagSq <= 1.0e-30)
        return 1.0;

    return std::max(numMagSq / denMagSq, 1.0e-30);
}

double BiquadCascade::evaluateBandMagnitudeDb(const BiquadBand& band,
                                              double freqHz,
                                              double sampleRate) noexcept
{
    if (sampleRate <= 0.0 || !band.enabled)
        return 0.0;
    const auto c = computeBandCoefficients(band, sampleRate);
    const double omega = 2.0 * std::numbers::pi * std::clamp(freqHz, 1.0, 0.499 * sampleRate) / sampleRate;
    const double magSq = evaluateCoefficientsMagSquared(c, omega);
    return 10.0 * std::log10(magSq);
}

void BiquadCascade::setSampleRate(double sampleRate) noexcept
{
    if (sampleRate > 0.0)
        currentSampleRate = sampleRate;
}

void BiquadCascade::setBands(const std::vector<BiquadBand>& bands,
                             double sampleRate,
                             double wetAmount01,
                             double preampDb) noexcept
{
    if (sampleRate > 0.0)
        currentSampleRate = sampleRate;

    const double wet = std::clamp(wetAmount01, 0.0, 1.0);
    preampLinear = std::pow(10.0, (preampDb * wet) / 20.0);

    activeCount = 0;
    for (const auto& band : bands)
    {
        if (activeCount >= kMaxBands)
            break;
        if (!band.enabled)
            continue;

        BiquadBand scaled = band;
        if (scaled.type == FilterType::Peaking ||
            scaled.type == FilterType::LowShelf ||
            scaled.type == FilterType::HighShelf)
        {
            scaled.gainDb *= wet;
            if (std::abs(scaled.gainDb) < 1.0e-6)
                continue;
        }
        else if (wet < 0.001)
        {
            continue;
        }

        coeffs[activeCount++] = computeBandCoefficients(scaled, currentSampleRate);
    }
}

void BiquadCascade::reset() noexcept
{
    for (auto& chPair : states)
    {
        chPair[0] = {};
        chPair[1] = {};
    }
}

double BiquadCascade::processSample(double input, size_t channel) noexcept
{
    const size_t ch = channel < 2 ? channel : 0;
    double x = input * preampLinear;

    for (size_t i = 0; i < activeCount; ++i)
    {
        const auto& c = coeffs[i];
        auto& s = states[i][ch];
        const double y = c.b0 * x + s.z1;
        s.z1 = c.b1 * x - c.a1 * y + s.z2;
        s.z2 = c.b2 * x - c.a2 * y;
        x = y;
    }

    return x;
}

void BiquadCascade::processBlock(float* left, float* right, int numSamples) noexcept
{
    if (left == nullptr && right == nullptr)
        return;

    for (int n = 0; n < numSamples; ++n)
    {
        if (left != nullptr)
            left[n] = static_cast<float>(processSample(static_cast<double>(left[n]), 0));
        if (right != nullptr)
            right[n] = static_cast<float>(processSample(static_cast<double>(right[n]), 1));
    }
}

void BiquadCascade::processMonoBlock(float* samples, int numSamples, size_t channel) noexcept
{
    if (samples == nullptr)
        return;
    for (int n = 0; n < numSamples; ++n)
        samples[n] = static_cast<float>(processSample(static_cast<double>(samples[n]), channel));
}

double BiquadCascade::magnitudeDbAt(double freqHz, double sampleRate) const noexcept
{
    const double sr = sampleRate > 0.0 ? sampleRate : currentSampleRate;
    const double omega = 2.0 * std::numbers::pi * std::clamp(freqHz, 1.0, 0.499 * sr) / sr;

    double totalMagSq = preampLinear * preampLinear;
    for (size_t i = 0; i < activeCount; ++i)
        totalMagSq *= evaluateCoefficientsMagSquared(coeffs[i], omega);

    return 10.0 * std::log10(std::max(totalMagSq, 1.0e-30));
}

} // namespace openref
