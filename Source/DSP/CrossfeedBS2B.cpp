#include "CrossfeedBS2B.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace openref
{

void CrossfeedBS2B::prepare(double sampleRate) noexcept
{
    if (sampleRate > 0.0)
        currentSampleRate = sampleRate;

    smoothedAmount.reset(currentSampleRate, 0.015);
    smoothedAmount.setCurrentAndTargetValue(targetAmount);
    updateCoefficients();
    reset();
}

void CrossfeedBS2B::reset() noexcept
{
    zL = 0.0;
    zR = 0.0;
}

void CrossfeedBS2B::setAmount(double amount01) noexcept
{
    targetAmount = std::clamp(amount01, 0.0, 1.0);
    smoothedAmount.setTargetValue(targetAmount);
}

void CrossfeedBS2B::updateCoefficients() noexcept
{
    constexpr double fc = 700.0;
    constexpr double feedDb = 4.5;

    const double p = std::exp(-2.0 * std::numbers::pi * fc / currentSampleRate);
    lpCoeffA1 = p;
    lpCoeffB0 = 1.0 - p;

    const double r = std::pow(10.0, -feedDb / 20.0);
    maxCrossGain = r / (1.0 + r);
}

void CrossfeedBS2B::processBlock(float* left, float* right, int numSamples) noexcept
{
    if (left == nullptr || right == nullptr || numSamples <= 0)
        return;

    if (!smoothedAmount.isSmoothing() && targetAmount <= 1.0e-6)
        return;

    for (int n = 0; n < numSamples; ++n)
    {
        const double amt = smoothedAmount.getNextValue();
        const double gc = amt * maxCrossGain;

        const double inL = static_cast<double>(left[n]);
        const double inR = static_cast<double>(right[n]);

        zL = lpCoeffB0 * inL + lpCoeffA1 * zL;
        zR = lpCoeffB0 * inR + lpCoeffA1 * zR;

        const double outL = (inL - gc * zL) + gc * zR;
        const double outR = (inR - gc * zR) + gc * zL;

        left[n] = static_cast<float>(outL);
        right[n] = static_cast<float>(outR);
    }
}

} // namespace openref
