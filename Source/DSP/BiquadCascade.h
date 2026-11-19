#pragma once

#include "../Profiles/ProfileModels.h"

#include <array>
#include <complex>
#include <cstddef>
#include <vector>

namespace openref
{

class BiquadCascade
{
public:
    static constexpr size_t kMaxBands = 32;

    struct Coefficients
    {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
    };

    BiquadCascade() = default;

    void setSampleRate(double sampleRate) noexcept;
    void setBands(const std::vector<BiquadBand>& bands,
                  double sampleRate,
                  double wetAmount01 = 1.0,
                  double preampDb = 0.0) noexcept;

    void reset() noexcept;

    double processSample(double input, size_t channel) noexcept;
    void processBlock(float* left, float* right, int numSamples) noexcept;
    void processMonoBlock(float* samples, int numSamples, size_t channel = 0) noexcept;

    double magnitudeDbAt(double freqHz, double sampleRate) const noexcept;
    size_t getActiveBandCount() const noexcept { return activeCount; }
    double getPreampLinear() const noexcept { return preampLinear; }

    static Coefficients computeBandCoefficients(const BiquadBand& band, double sampleRate) noexcept;
    static double evaluateCoefficientsMagSquared(const Coefficients& c, double omegaRad) noexcept;
    static double evaluateBandMagnitudeDb(const BiquadBand& band, double freqHz, double sampleRate) noexcept;

private:
    struct State
    {
        double z1 = 0.0;
        double z2 = 0.0;
    };

    double currentSampleRate = 48000.0;
    double preampLinear = 1.0;
    size_t activeCount = 0;

    std::array<Coefficients, kMaxBands> coeffs {};
    std::array<std::array<State, 2>, kMaxBands> states {};
};

} // namespace openref
