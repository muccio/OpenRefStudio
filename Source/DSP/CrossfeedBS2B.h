#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace openref
{

class CrossfeedBS2B
{
public:
    CrossfeedBS2B() = default;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    void setAmount(double amount01) noexcept;
    double getAmount() const noexcept { return targetAmount; }

    void processBlock(float* left, float* right, int numSamples) noexcept;

private:
    void updateCoefficients() noexcept;

    double currentSampleRate = 48000.0;
    double targetAmount = 0.0;
    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear> smoothedAmount;

    double lpCoeffA1 = 0.0;
    double lpCoeffB0 = 1.0;
    double maxCrossGain = 0.3736;

    double zL = 0.0;
    double zR = 0.0;
};

} // namespace openref
