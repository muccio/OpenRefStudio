#pragma once

#include <functional>
#include <vector>

namespace openref
{

class FirSynthesizer
{
public:
    static double besselI0(double x) noexcept;

    static std::vector<float> synthesizeLinearPhase(
        const std::function<double(double freqHz)>& magDbAtFreq,
        double sampleRate,
        int numTaps = 4096,
        double kaiserBeta = 8.0);

    static std::vector<float> synthesizeMinimumPhase(
        const std::function<double(double freqHz)>& magDbAtFreq,
        double sampleRate,
        int numTaps = 4096);

    static double evaluateFirMagnitudeDb(const std::vector<float>& ir,
                                         double freqHz,
                                         double sampleRate) noexcept;
};

} // namespace openref
