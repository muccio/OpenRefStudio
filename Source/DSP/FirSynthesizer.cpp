#include "FirSynthesizer.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace openref
{

namespace
{
int nextPowerOfTwoOrder(int minSize) noexcept
{
    int order = 1;
    while ((1 << order) < minSize)
        ++order;
    return order;
}

double kaiserHalfWindow(int offset, int halfLength, double beta) noexcept
{
    if (halfLength <= 0)
        return 1.0;
    const double ratio = static_cast<double>(offset) / static_cast<double>(halfLength);
    if (ratio >= 1.0)
        return 0.0;
    const double arg = beta * std::sqrt(std::max(0.0, 1.0 - ratio * ratio));
    return FirSynthesizer::besselI0(arg) / FirSynthesizer::besselI0(beta);
}
} // namespace

double FirSynthesizer::besselI0(double x) noexcept
{
    double sum = 1.0;
    double term = 1.0;
    const double halfX = 0.5 * x;
    const double halfXSq = halfX * halfX;

    for (int k = 1; k <= 64; ++k)
    {
        term *= halfXSq / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
        if (term <= sum * 1.0e-16)
            break;
    }
    return sum;
}

std::vector<float> FirSynthesizer::synthesizeLinearPhase(
    const std::function<double(double freqHz)>& magDbAtFreq,
    double sampleRate,
    int numTaps,
    double kaiserBeta)
{
    const int taps = std::max(64, numTaps);
    const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;

    const int minFft = std::max(taps * 4, 16384);
    const int order = nextPowerOfTwoOrder(minFft);
    const int fftSize = 1 << order;

    juce::dsp::FFT fft(order);
    std::vector<juce::dsp::Complex<float>> spec(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> timeDomain(static_cast<size_t>(fftSize));

    auto evalMag = [&](double f) -> float
    {
        const double db = std::clamp(magDbAtFreq(f), -60.0, 30.0);
        return static_cast<float>(std::pow(10.0, db / 20.0));
    };

    spec[0] = { evalMag(0.0), 0.0f };
    spec[static_cast<size_t>(fftSize / 2)] = { evalMag(0.5 * sr), 0.0f };

    for (int k = 1; k < fftSize / 2; ++k)
    {
        const double freq = (static_cast<double>(k) * sr) / static_cast<double>(fftSize);
        const float mag = evalMag(freq);
        spec[static_cast<size_t>(k)] = { mag, 0.0f };
        spec[static_cast<size_t>(fftSize - k)] = { mag, 0.0f };
    }

    fft.perform(spec.data(), timeDomain.data(), true);

    std::vector<float> h(static_cast<size_t>(taps), 0.0f);
    const int center = taps / 2;
    const int maxOffset = std::min(center - 1, taps - 1 - center);

    h[static_cast<size_t>(center)] = timeDomain[0].real();
    for (int k = 1; k <= maxOffset; ++k)
    {
        const float w = static_cast<float>(kaiserHalfWindow(k, maxOffset, kaiserBeta));
        const float val = timeDomain[static_cast<size_t>(k)].real() * w;
        h[static_cast<size_t>(center - k)] = val;
        h[static_cast<size_t>(center + k)] = val;
    }

    return h;
}

std::vector<float> FirSynthesizer::synthesizeMinimumPhase(
    const std::function<double(double freqHz)>& magDbAtFreq,
    double sampleRate,
    int numTaps)
{
    const int taps = std::max(64, numTaps);
    const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;

    const int minFft = std::max(taps * 4, 16384);
    const int order = nextPowerOfTwoOrder(minFft);
    const int fftSize = 1 << order;

    juce::dsp::FFT fft(order);
    std::vector<juce::dsp::Complex<float>> logSpec(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> cepstrum(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> liftered(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> minLogSpec(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> minSpec(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> irFull(static_cast<size_t>(fftSize));

    const double ln10Over20 = std::log(10.0) / 20.0;
    auto evalLogMag = [&](double f) -> float
    {
        const double db = std::clamp(magDbAtFreq(f), -48.0, 30.0);
        return static_cast<float>(db * ln10Over20);
    };

    logSpec[0] = { evalLogMag(0.0), 0.0f };
    logSpec[static_cast<size_t>(fftSize / 2)] = { evalLogMag(0.5 * sr), 0.0f };

    for (int k = 1; k < fftSize / 2; ++k)
    {
        const double freq = (static_cast<double>(k) * sr) / static_cast<double>(fftSize);
        const float lm = evalLogMag(freq);
        logSpec[static_cast<size_t>(k)] = { lm, 0.0f };
        logSpec[static_cast<size_t>(fftSize - k)] = { lm, 0.0f };
    }

    // Step 1: Real cepstrum via IFFT
    fft.perform(logSpec.data(), cepstrum.data(), true);

    // Step 2: Causal minimum-phase lifter
    liftered[0] = { cepstrum[0].real(), 0.0f };
    for (int n = 1; n < fftSize / 2; ++n)
        liftered[static_cast<size_t>(n)] = { 2.0f * cepstrum[static_cast<size_t>(n)].real(), 0.0f };
    liftered[static_cast<size_t>(fftSize / 2)] = { cepstrum[static_cast<size_t>(fftSize / 2)].real(), 0.0f };
    for (int n = fftSize / 2 + 1; n < fftSize; ++n)
        liftered[static_cast<size_t>(n)] = { 0.0f, 0.0f };

    // Step 3: Complex log-spectrum with minimum phase
    fft.perform(liftered.data(), minLogSpec.data(), false);

    // Step 4: Complex exponential
    for (int k = 0; k < fftSize; ++k)
    {
        const double re = static_cast<double>(minLogSpec[static_cast<size_t>(k)].real());
        const double im = static_cast<double>(minLogSpec[static_cast<size_t>(k)].imag());
        const double r = std::exp(std::clamp(re, -12.0, 12.0));
        minSpec[static_cast<size_t>(k)] = {
            static_cast<float>(r * std::cos(im)),
            static_cast<float>(r * std::sin(im))
        };
    }

    // Step 5: Minimum-phase impulse response
    fft.perform(minSpec.data(), irFull.data(), true);

    std::vector<float> h(static_cast<size_t>(taps), 0.0f);
    const int taperStart = static_cast<int>(0.70 * static_cast<double>(taps));
    const int taperLen = std::max(1, taps - taperStart);

    for (int n = 0; n < taps; ++n)
    {
        double sample = static_cast<double>(irFull[static_cast<size_t>(n)].real());
        if (n >= taperStart)
        {
            const double t = static_cast<double>(n - taperStart) / static_cast<double>(taperLen);
            const double w = 0.5 * (1.0 + std::cos(std::numbers::pi * t));
            sample *= w;
        }
        h[static_cast<size_t>(n)] = static_cast<float>(sample);
    }

    return h;
}

double FirSynthesizer::evaluateFirMagnitudeDb(const std::vector<float>& ir,
                                              double freqHz,
                                              double sampleRate) noexcept
{
    if (ir.empty() || sampleRate <= 0.0)
        return 0.0;

    const double omega = 2.0 * std::numbers::pi * std::clamp(freqHz, 0.0, 0.5 * sampleRate) / sampleRate;
    const double cosW = std::cos(omega);
    const double sinW = std::sin(omega);

    // Goertzel-style / complex recurrence for exact DTFT
    double re = 0.0;
    double im = 0.0;
    double cosNW = 1.0;
    double sinNW = 0.0;

    for (size_t n = 0; n < ir.size(); ++n)
    {
        const double hn = static_cast<double>(ir[n]);
        re += hn * cosNW;
        im -= hn * sinNW;

        const double nextCos = cosNW * cosW - sinNW * sinW;
        const double nextSin = sinNW * cosW + cosNW * sinW;
        cosNW = nextCos;
        sinNW = nextSin;
    }

    const double magSq = re * re + im * im;
    return 10.0 * std::log10(std::max(magSq, 1.0e-30));
}

} // namespace openref
