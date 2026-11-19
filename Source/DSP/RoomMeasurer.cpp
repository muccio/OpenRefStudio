#include "RoomMeasurer.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace openref
{

namespace
{
double computeSweepTimeConstant(const RoomMeasurer::SweepConfig& cfg, double& outEndFreq) noexcept
{
    const double sr = cfg.sampleRate > 0.0 ? cfg.sampleRate : 48000.0;
    const double f1 = std::max(10.0, cfg.startFreqHz);
    const double f2 = std::min(cfg.endFreqHz, 0.45 * sr);
    outEndFreq = std::max(f1 * 1.1, f2);
    const double dur = std::clamp(cfg.durationSec, 0.5, 10.0);
    return dur / std::log(outEndFreq / f1);
}
} // namespace

int RoomMeasurer::nextPowerOfTwoOrder(int minSize) noexcept
{
    int order = 1;
    while ((1 << order) < minSize)
        ++order;
    return order;
}

std::vector<float> RoomMeasurer::generateLogSweep(const SweepConfig& cfg)
{
    const double sr = cfg.sampleRate > 0.0 ? cfg.sampleRate : 48000.0;
    const double dur = std::clamp(cfg.durationSec, 0.5, 10.0);
    const int numSamples = std::max(64, static_cast<int>(std::round(dur * sr)));

    const double f1 = std::max(10.0, cfg.startFreqHz);
    double f2 = 20000.0;
    const double L = computeSweepTimeConstant(cfg, f2);
    const double K = 2.0 * std::numbers::pi * f1 * L;
    const double amp = std::pow(10.0, std::clamp(cfg.levelDbFS, -60.0, 0.0) / 20.0);

    std::vector<float> sweep(static_cast<size_t>(numSamples), 0.0f);
    const int fadeSamples = std::min(numSamples / 10,
                                     static_cast<int>(std::round(0.050 * sr)));

    for (int n = 0; n < numSamples; ++n)
    {
        const double t = static_cast<double>(n) / sr;
        const double phase = K * (std::exp(t / L) - 1.0);
        double env = 1.0;

        if (n < fadeSamples)
        {
            const double x = static_cast<double>(n) / static_cast<double>(std::max(1, fadeSamples));
            env = 0.5 * (1.0 - std::cos(std::numbers::pi * x));
        }
        else if (n >= numSamples - fadeSamples)
        {
            const double x = static_cast<double>(numSamples - 1 - n)
                             / static_cast<double>(std::max(1, fadeSamples));
            env = 0.5 * (1.0 - std::cos(std::numbers::pi * x));
        }

        sweep[static_cast<size_t>(n)] = static_cast<float>(amp * env * std::sin(phase));
    }

    return sweep;
}

std::vector<float> RoomMeasurer::generateInverseSweep(const SweepConfig& cfg)
{
    auto rawSweep = generateLogSweep(cfg);
    if (rawSweep.empty())
        return {};

    const double sr = cfg.sampleRate > 0.0 ? cfg.sampleRate : 48000.0;
    double f2 = 20000.0;
    const double L = computeSweepTimeConstant(cfg, f2);
    const int N = static_cast<int>(rawSweep.size());

    std::vector<float> inv(static_cast<size_t>(N), 0.0f);
    for (int n = 0; n < N; ++n)
    {
        const double t = static_cast<double>(n) / sr;
        const double weight = std::exp(-t / L);
        inv[static_cast<size_t>(n)] = rawSweep[static_cast<size_t>(N - 1 - n)]
                                      * static_cast<float>(weight);
    }

    // Calibrate overall inverse filter gain against self-deconvolution at 1 kHz
    const int convLen = 2 * N - 1;
    const int order = nextPowerOfTwoOrder(convLen);
    const int fftSize = 1 << order;

    juce::dsp::FFT fft(order);
    std::vector<juce::dsp::Complex<float>> specA(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> specB(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> timeA(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> timeB(static_cast<size_t>(fftSize));

    for (int i = 0; i < N; ++i)
    {
        timeA[static_cast<size_t>(i)] = { rawSweep[static_cast<size_t>(i)], 0.0f };
        timeB[static_cast<size_t>(i)] = { inv[static_cast<size_t>(i)], 0.0f };
    }

    fft.perform(timeA.data(), specA.data(), false);
    fft.perform(timeB.data(), specB.data(), false);

    // Measure average self-deconvolution magnitude across 400 Hz - 4000 Hz
    const int binLow = std::max(1, static_cast<int>(std::round(400.0 * fftSize / sr)));
    const int binHigh = std::min(fftSize / 2 - 1, static_cast<int>(std::round(4000.0 * fftSize / sr)));
    double magSum = 0.0;
    int magCount = 0;
    for (int k = binLow; k <= binHigh; ++k)
    {
        const auto prod = specA[static_cast<size_t>(k)] * specB[static_cast<size_t>(k)];
        magSum += std::hypot(static_cast<double>(prod.real()), static_cast<double>(prod.imag()));
        ++magCount;
    }

    if (magCount > 0 && magSum > 1.0e-12)
    {
        const float normScale = static_cast<float>(static_cast<double>(magCount) / magSum);
        for (int k = 0; k < fftSize; ++k)
            specB[static_cast<size_t>(k)] *= normScale;

        // Equalize inverse filter against the asymmetric (-5ms pre, +200ms post) windowed
        // self-deconvolution to remove low-frequency Gibbs truncation droop (e.g. 60 Hz)
        std::vector<juce::dsp::Complex<float>> specSelf(static_cast<size_t>(fftSize));
        std::vector<juce::dsp::Complex<float>> selfIR(static_cast<size_t>(fftSize));
        for (int k = 0; k < fftSize; ++k)
            specSelf[static_cast<size_t>(k)] = specA[static_cast<size_t>(k)] * specB[static_cast<size_t>(k)];

        fft.perform(specSelf.data(), selfIR.data(), true);

        const int peakIdx = N - 1;
        const int preSamples = std::max(8, static_cast<int>(std::round(0.005 * sr)));
        const int postSamples = std::max(64, static_cast<int>(std::round(0.200 * sr)));
        const int winStart = std::max(0, peakIdx - preSamples);
        const int winEnd = std::min(convLen, peakIdx + postSamples);
        const int winLen = std::max(1, winEnd - winStart);
        const int preFade = std::min(preSamples / 2, static_cast<int>(std::round(0.0015 * sr)));
        const int postFade = std::min(postSamples / 2, static_cast<int>(std::round(0.020 * sr)));

        std::vector<juce::dsp::Complex<float>> winSelfTime(static_cast<size_t>(fftSize), { 0.0f, 0.0f });
        for (int i = 0; i < winLen; ++i)
        {
            double w = 1.0;
            if (i < preFade)
            {
                const double x = static_cast<double>(i) / static_cast<double>(std::max(1, preFade));
                w = 0.5 * (1.0 - std::cos(std::numbers::pi * x));
            }
            else if (i >= winLen - postFade)
            {
                const double x = static_cast<double>(winLen - 1 - i)
                                 / static_cast<double>(std::max(1, postFade));
                w = 0.5 * (1.0 - std::cos(std::numbers::pi * x));
            }
            winSelfTime[static_cast<size_t>(i)] = {
                selfIR[static_cast<size_t>(winStart + i)].real() * static_cast<float>(w),
                0.0f
            };
        }

        std::vector<juce::dsp::Complex<float>> winSelfSpec(static_cast<size_t>(fftSize));
        fft.perform(winSelfTime.data(), winSelfSpec.data(), false);

        const double highLimit = 0.90 * f2;
        for (int k = 0; k <= fftSize / 2; ++k)
        {
            const double freq = (static_cast<double>(k) * sr) / static_cast<double>(fftSize);
            double corrGain = 1.0;
            if (freq >= 25.0 && freq <= highLimit)
            {
                const double selfMag = std::hypot(
                    static_cast<double>(winSelfSpec[static_cast<size_t>(k)].real()),
                    static_cast<double>(winSelfSpec[static_cast<size_t>(k)].imag()));
                if (selfMag > 1.0e-6)
                    corrGain = std::clamp(1.0 / selfMag, 0.7, 1.5);

                // Smooth taper at band edges (25..35 Hz and 0.80*f2..0.90*f2)
                double blend = 1.0;
                if (freq < 35.0)
                    blend = 0.5 * (1.0 - std::cos(std::numbers::pi * (freq - 25.0) / 10.0));
                else if (freq > 0.80 * f2)
                    blend = 0.5 * (1.0 + std::cos(std::numbers::pi * (freq - 0.80 * f2) / (0.10 * f2)));
                corrGain = 1.0 + blend * (corrGain - 1.0);
            }

            const float g = static_cast<float>(corrGain);
            specB[static_cast<size_t>(k)] *= g;
            if (k > 0 && k < fftSize / 2)
                specB[static_cast<size_t>(fftSize - k)] *= g;
        }

        std::vector<juce::dsp::Complex<float>> eqInvTime(static_cast<size_t>(fftSize));
        fft.perform(specB.data(), eqInvTime.data(), true);
        for (int i = 0; i < N; ++i)
            inv[static_cast<size_t>(i)] = eqInvTime[static_cast<size_t>(i)].real();
    }

    return inv;
}

std::vector<float> RoomMeasurer::deconvolveToImpulse(const std::vector<float>& recorded,
                                                     const SweepConfig& cfg,
                                                     int* outPeakIndex)
{
    auto inv = generateInverseSweep(cfg);
    if (recorded.empty() || inv.empty())
        return {};

    const double sr = cfg.sampleRate > 0.0 ? cfg.sampleRate : 48000.0;
    const int M = static_cast<int>(recorded.size());
    const int N = static_cast<int>(inv.size());
    const int convLen = M + N - 1;
    const int order = nextPowerOfTwoOrder(convLen);
    const int fftSize = 1 << order;

    juce::dsp::FFT fft(order);
    std::vector<juce::dsp::Complex<float>> timeRec(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> timeInv(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> specRec(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> specInv(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> specProd(static_cast<size_t>(fftSize));
    std::vector<juce::dsp::Complex<float>> irFull(static_cast<size_t>(fftSize));

    for (int i = 0; i < M; ++i)
        timeRec[static_cast<size_t>(i)] = { recorded[static_cast<size_t>(i)], 0.0f };
    for (int i = 0; i < N; ++i)
        timeInv[static_cast<size_t>(i)] = { inv[static_cast<size_t>(i)], 0.0f };

    fft.perform(timeRec.data(), specRec.data(), false);
    fft.perform(timeInv.data(), specInv.data(), false);

    for (int k = 0; k < fftSize; ++k)
        specProd[static_cast<size_t>(k)] = specRec[static_cast<size_t>(k)] * specInv[static_cast<size_t>(k)];

    fft.perform(specProd.data(), irFull.data(), true);

    // Search for direct impulse peak starting after harmonic distortion region
    // For Farina sweep, linear response starts around index N - 1
    const int searchStart = std::max(0, N - 1 - static_cast<int>(0.02 * sr));
    const int searchEnd = std::min(convLen - 1, M + N - 1);

    int peakIdx = N - 1;
    float maxAbs = -1.0f;
    for (int i = searchStart; i <= searchEnd; ++i)
    {
        const float a = std::abs(irFull[static_cast<size_t>(i)].real());
        if (a > maxAbs)
        {
            maxAbs = a;
            peakIdx = i;
        }
    }

    if (outPeakIndex != nullptr)
        *outPeakIndex = peakIdx;

    // Asymmetric window: -5 ms pre, +200 ms post
    const int preSamples = std::max(8, static_cast<int>(std::round(0.005 * sr)));
    const int postSamples = std::max(64, static_cast<int>(std::round(0.200 * sr)));
    const int winStart = std::max(0, peakIdx - preSamples);
    const int winEnd = std::min(convLen, peakIdx + postSamples);
    const int winLen = std::max(1, winEnd - winStart);

    const int preFade = std::min(preSamples / 2, static_cast<int>(std::round(0.0015 * sr)));
    const int postFade = std::min(postSamples / 2, static_cast<int>(std::round(0.020 * sr)));

    std::vector<float> windowed(static_cast<size_t>(winLen), 0.0f);
    for (int i = 0; i < winLen; ++i)
    {
        double w = 1.0;
        if (i < preFade)
        {
            const double x = static_cast<double>(i) / static_cast<double>(std::max(1, preFade));
            w = 0.5 * (1.0 - std::cos(std::numbers::pi * x));
        }
        else if (i >= winLen - postFade)
        {
            const double x = static_cast<double>(winLen - 1 - i)
                             / static_cast<double>(std::max(1, postFade));
            w = 0.5 * (1.0 - std::cos(std::numbers::pi * x));
        }
        windowed[static_cast<size_t>(i)] = irFull[static_cast<size_t>(winStart + i)].real()
                                           * static_cast<float>(w);
    }

    return windowed;
}

std::vector<FreqPoint> RoomMeasurer::computeMagnitudeResponse(const std::vector<float>& ir,
                                                              double sampleRate,
                                                              int numGridPoints)
{
    const auto freqs = buildLogFrequencyGrid(numGridPoints, 20.0, 20000.0);
    std::vector<FreqPoint> out;
    out.reserve(freqs.size());

    if (ir.empty() || sampleRate <= 0.0)
    {
        for (double f : freqs)
            out.push_back({ f, 0.0, 0.0 });
        return out;
    }

    const int minFft = std::max(static_cast<int>(ir.size()), 32768);
    const int order = nextPowerOfTwoOrder(minFft);
    const int fftSize = 1 << order;

    juce::dsp::FFT fft(order);
    std::vector<float> buf(static_cast<size_t>(fftSize * 2), 0.0f);
    const size_t copyCount = std::min(ir.size(), static_cast<size_t>(fftSize));
    std::copy_n(ir.data(), copyCount, buf.data());

    fft.performFrequencyOnlyForwardTransform(buf.data(), true);

    const int maxBin = fftSize / 2;
    const double binHz = sampleRate / static_cast<double>(fftSize);

    for (double f : freqs)
    {
        const double clampedF = std::clamp(f, 1.0, 0.495 * sampleRate);
        const double fracBin = clampedF / binHz;
        const int b0 = std::clamp(static_cast<int>(std::floor(fracBin)), 0, maxBin - 1);
        const int b1 = std::min(b0 + 1, maxBin);
        const double alpha = fracBin - static_cast<double>(b0);

        const double m0 = static_cast<double>(buf[static_cast<size_t>(b0)]);
        const double m1 = static_cast<double>(buf[static_cast<size_t>(b1)]);
        const double mag = std::max(m0 + alpha * (m1 - m0), 1.0e-12);

        out.push_back({ f, 20.0 * std::log10(mag), 0.0 });
    }

    return out;
}

std::vector<FreqPoint> RoomMeasurer::averageSpectraRms(
    const std::vector<std::vector<FreqPoint>>& takes)
{
    if (takes.empty())
        return {};
    if (takes.size() == 1)
        return takes.front();

    const size_t numPts = takes.front().size();
    std::vector<FreqPoint> out;
    out.reserve(numPts);

    for (size_t i = 0; i < numPts; ++i)
    {
        const double freq = takes.front()[i].freqHz;
        double powerSum = 0.0;
        for (const auto& take : takes)
        {
            const double db = (i < take.size() && std::abs(take[i].freqHz - freq) < 0.01)
                                  ? take[i].db
                                  : interpolateCurveLogFreq(take, freq);
            powerSum += std::pow(10.0, db / 10.0);
        }
        const double avgPower = std::max(powerSum / static_cast<double>(takes.size()), 1.0e-15);
        out.push_back({ freq, 10.0 * std::log10(avgPower), 0.0 });
    }

    return out;
}

std::vector<FreqPoint> RoomMeasurer::applyFractionalOctaveSmoothing(
    const std::vector<FreqPoint>& curve,
    SmoothingMode mode)
{
    if (curve.size() < 3)
        return curve;

    std::vector<double> logFreqs(curve.size());
    std::vector<double> linPower(curve.size());
    for (size_t i = 0; i < curve.size(); ++i)
    {
        logFreqs[i] = std::log2(std::max(curve[i].freqHz, 1.0));
        linPower[i] = std::pow(10.0, curve[i].db / 10.0);
    }

    std::vector<FreqPoint> out(curve.size());
    for (size_t i = 0; i < curve.size(); ++i)
    {
        const double octWidth = (mode == SmoothingMode::Psychoacoustic)
                                    ? (curve[i].freqHz >= 1000.0 ? (1.0 / 3.0) : (1.0 / 6.0))
                                    : (1.0 / 6.0);
        const double halfOct = 0.5 * octWidth;

        double weightSum = 0.0;
        double valSum = 0.0;
        for (size_t j = 0; j < curve.size(); ++j)
        {
            const double dist = std::abs(logFreqs[j] - logFreqs[i]);
            if (dist <= halfOct)
            {
                const double w = 0.5 * (1.0 + std::cos(std::numbers::pi * dist / halfOct));
                weightSum += w;
                valSum += w * linPower[j];
            }
        }

        const double avgPow = weightSum > 1.0e-12 ? (valSum / weightSum) : linPower[i];
        out[i] = { curve[i].freqHz, 10.0 * std::log10(std::max(avgPow, 1.0e-15)), 0.0 };
    }

    return out;
}

std::vector<BiquadBand> RoomMeasurer::fitParametricEQ(const std::vector<FreqPoint>& targetCurve,
                                                      int maxBands,
                                                      double sampleRate,
                                                      double minGainDb,
                                                      double maxGainDb,
                                                      double fMinFitHz,
                                                      double fMaxFitHz)
{
    if (targetCurve.empty() || maxBands <= 0)
        return {};

    const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
    const double fitLow = std::clamp(fMinFitHz, 20.0, 18000.0);
    const double fitHigh = std::clamp(fMaxFitHz, fitLow * 1.1, std::min(20000.0, 0.45 * sr));

    constexpr int kGridN = 96;
    const auto freqs = buildLogFrequencyGrid(kGridN, 20.0, 20000.0);

    std::vector<double> target(static_cast<size_t>(kGridN), 0.0);
    std::vector<double> weights(static_cast<size_t>(kGridN), 1.0);
    for (int i = 0; i < kGridN; ++i)
    {
        target[static_cast<size_t>(i)] = interpolateCurveLogFreq(targetCurve, freqs[static_cast<size_t>(i)]);
        if (freqs[static_cast<size_t>(i)] < fitLow * 0.8 || freqs[static_cast<size_t>(i)] > fitHigh * 1.2)
            weights[static_cast<size_t>(i)] = 0.25;
    }

    std::vector<double> currentModel(static_cast<size_t>(kGridN), 0.0);
    std::vector<BiquadBand> bands;
    bands.reserve(static_cast<size_t>(maxBands));

    auto evalBandOnGrid = [&](const BiquadBand& b, std::vector<double>& outDb)
    {
        for (int i = 0; i < kGridN; ++i)
            outDb[static_cast<size_t>(i)] = BiquadCascade::evaluateBandMagnitudeDb(b, freqs[static_cast<size_t>(i)], sr);
    };

    auto solveOptimalGain = [&](const BiquadBand& prototype,
                                const std::vector<double>& residual,
                                std::vector<double>& scratchShape) -> double
    {
        BiquadBand unit = prototype;
        const double refGain = residual[0] >= 0.0 ? 1.0 : -1.0; // Direction hint overridden below
        (void) refGain;
        unit.gainDb = 1.0;
        evalBandOnGrid(unit, scratchShape);

        double num = 0.0;
        double den = 0.0;
        for (int i = 0; i < kGridN; ++i)
        {
            const double w = weights[static_cast<size_t>(i)];
            num += w * residual[static_cast<size_t>(i)] * scratchShape[static_cast<size_t>(i)];
            den += w * scratchShape[static_cast<size_t>(i)] * scratchShape[static_cast<size_t>(i)];
        }
        if (den <= 1.0e-12)
            return 0.0;
        return std::clamp(num / den, minGainDb, maxGainDb);
    };

    auto computeMse = [&](const std::vector<double>& residual, const std::vector<double>& candidate) -> double
    {
        double mse = 0.0;
        for (int i = 0; i < kGridN; ++i)
        {
            const double diff = residual[static_cast<size_t>(i)] - candidate[static_cast<size_t>(i)];
            mse += weights[static_cast<size_t>(i)] * diff * diff;
        }
        return mse;
    };

    std::vector<double> residual(static_cast<size_t>(kGridN));
    std::vector<double> shapeBuf(static_cast<size_t>(kGridN));
    std::vector<double> bestBuf(static_cast<size_t>(kGridN));

    const std::array<double, 9> qCandidates = { 0.5, 0.7, 1.0, 1.4, 2.0, 2.8, 4.0, 6.0, 8.0 };

    // Stage 1: Greedy band allocation
    for (int bIdx = 0; bIdx < maxBands; ++bIdx)
    {
        int peakIdx = -1;
        double maxAbsErr = 0.0;
        for (int i = 0; i < kGridN; ++i)
        {
            residual[static_cast<size_t>(i)] = target[static_cast<size_t>(i)] - currentModel[static_cast<size_t>(i)];
            if (freqs[static_cast<size_t>(i)] >= fitLow && freqs[static_cast<size_t>(i)] <= fitHigh)
            {
                const double absErr = std::abs(residual[static_cast<size_t>(i)]);
                if (absErr > maxAbsErr)
                {
                    maxAbsErr = absErr;
                    peakIdx = i;
                }
            }
        }

        if (peakIdx < 0 || maxAbsErr < 0.15)
            break;

        BiquadBand bestBand;
        bestBand.type = FilterType::Peaking;
        bestBand.freqHz = freqs[static_cast<size_t>(peakIdx)];
        bestBand.q = 1.4;
        bestBand.gainDb = 0.0;

        double bestMse = computeMse(residual, std::vector<double>(static_cast<size_t>(kGridN), 0.0));
        std::fill(bestBuf.begin(), bestBuf.end(), 0.0);

        const int fStart = std::max(0, peakIdx - 4);
        const int fEnd = std::min(kGridN - 1, peakIdx + 4);

        for (int fi = fStart; fi <= fEnd; ++fi)
        {
            if (freqs[static_cast<size_t>(fi)] < fitLow || freqs[static_cast<size_t>(fi)] > fitHigh)
                continue;

            for (double q : qCandidates)
            {
                BiquadBand cand { FilterType::Peaking, freqs[static_cast<size_t>(fi)], 1.0, q, true };
                const double optGain = solveOptimalGain(cand, residual, shapeBuf);
                cand.gainDb = optGain;

                // Evaluate exact nonlinear RBJ curve at optGain and do 1 fine gain adjustment
                evalBandOnGrid(cand, shapeBuf);
                const double mse = computeMse(residual, shapeBuf);
                if (mse < bestMse)
                {
                    bestMse = mse;
                    bestBand = cand;
                    bestBuf = shapeBuf;
                }
            }
        }

        if (std::abs(bestBand.gainDb) < 0.15)
            break;

        bands.push_back(bestBand);
        for (int i = 0; i < kGridN; ++i)
            currentModel[static_cast<size_t>(i)] += bestBuf[static_cast<size_t>(i)];
    }

    // Stage 2: Joint coordinate refinement passes
    const std::array<double, 7> freqMults = { 0.78, 0.89, 0.95, 1.0, 1.05, 1.12, 1.28 };
    const std::array<double, 5> qMults = { 0.65, 0.82, 1.0, 1.22, 1.55 };

    for (int pass = 0; pass < 3 && !bands.empty(); ++pass)
    {
        for (size_t b = 0; b < bands.size(); ++b)
        {
            // Remove band b from currentModel
            evalBandOnGrid(bands[b], shapeBuf);
            for (int i = 0; i < kGridN; ++i)
            {
                currentModel[static_cast<size_t>(i)] -= shapeBuf[static_cast<size_t>(i)];
                residual[static_cast<size_t>(i)] = target[static_cast<size_t>(i)] - currentModel[static_cast<size_t>(i)];
            }

            BiquadBand bestBand = bands[b];
            evalBandOnGrid(bestBand, bestBuf);
            double bestMse = computeMse(residual, bestBuf);

            for (double fm : freqMults)
            {
                const double candF = std::clamp(bands[b].freqHz * fm, fitLow, fitHigh);
                for (double qm : qMults)
                {
                    const double candQ = std::clamp(bands[b].q * qm, 0.45, 9.0);
                    BiquadBand cand { FilterType::Peaking, candF, 1.0, candQ, true };
                    cand.gainDb = solveOptimalGain(cand, residual, shapeBuf);

                    evalBandOnGrid(cand, shapeBuf);
                    const double mse = computeMse(residual, shapeBuf);
                    if (mse < bestMse)
                    {
                        bestMse = mse;
                        bestBand = cand;
                        bestBuf = shapeBuf;
                    }
                }
            }

            bands[b] = bestBand;
            for (int i = 0; i < kGridN; ++i)
                currentModel[static_cast<size_t>(i)] += bestBuf[static_cast<size_t>(i)];
        }
    }

    // Prune negligible bands and sort ascending by frequency
    bands.erase(
        std::remove_if(bands.begin(), bands.end(),
                       [](const BiquadBand& b) { return std::abs(b.gainDb) < 0.15; }),
        bands.end());

    std::sort(bands.begin(), bands.end(),
              [](const BiquadBand& a, const BiquadBand& b) { return a.freqHz < b.freqHz; });

    return bands;
}

RoomMeasurer::AnalysisResult RoomMeasurer::analyzeTakes(
    const std::vector<std::vector<float>>& recordedTakes,
    const SweepConfig& sweepCfg,
    const CorrectionConfig& corrCfg)
{
    AnalysisResult res;
    if (recordedTakes.empty())
    {
        res.error = "No recorded takes provided.";
        return res;
    }

    const double sr = sweepCfg.sampleRate > 0.0 ? sweepCfg.sampleRate : 48000.0;
    std::vector<std::vector<FreqPoint>> rawSpectra;
    rawSpectra.reserve(recordedTakes.size());

    for (size_t t = 0; t < recordedTakes.size(); ++t)
    {
        if (recordedTakes[t].empty())
            continue;

        int peakIdx = 0;
        auto ir = deconvolveToImpulse(recordedTakes[t], sweepCfg, &peakIdx);
        if (ir.empty())
            continue;

        if (t == 0)
        {
            res.windowedIR = ir;
            res.peakSampleIndex = peakIdx;
            float maxAbs = 0.0f;
            for (float s : ir)
                maxAbs = std::max(maxAbs, std::abs(s));
            res.peakImpulseDb = 20.0 * std::log10(std::max(static_cast<double>(maxAbs), 1.0e-12));
        }

        rawSpectra.push_back(computeMagnitudeResponse(ir, sr, kDisplayGridSize));
    }

    if (rawSpectra.empty())
    {
        res.error = "Failed to deconvolve any valid sweep take.";
        return res;
    }

    res.rawMeasuredDb = averageSpectraRms(rawSpectra);

    // Subtract selected Mic Compensation LUT
    res.micCompensatedDb.reserve(res.rawMeasuredDb.size());
    for (const auto& pt : res.rawMeasuredDb)
    {
        const double micDb = corrCfg.micProfile.evaluateDb(pt.freqHz);
        res.micCompensatedDb.push_back({ pt.freqHz, pt.db - micDb, 0.0 });
    }

    // Apply fractional-octave smoothing
    res.smoothedDb = applyFractionalOctaveSmoothing(res.micCompensatedDb, corrCfg.smoothingMode);

    // Level-align midband reference over [max(fMin, 300), min(fMax, 3000)]
    const double fMin = std::clamp(corrCfg.fMinHz, 20.0, 18000.0);
    const double fMax = std::clamp(corrCfg.fMaxHz, fMin * 1.2, 20000.0);
    const double refLow = std::max(fMin, 300.0);
    const double refHigh = std::min(fMax, 3000.0);

    double midSum = 0.0;
    int midCount = 0;
    for (const auto& pt : res.smoothedDb)
    {
        if (pt.freqHz >= refLow && pt.freqHz <= refHigh)
        {
            midSum += pt.db;
            ++midCount;
        }
    }
    if (midCount == 0)
    {
        for (const auto& pt : res.smoothedDb)
        {
            if (pt.freqHz >= fMin && pt.freqHz <= fMax)
            {
                midSum += pt.db;
                ++midCount;
            }
        }
    }
    const double refLevelDb = midCount > 0 ? (midSum / static_cast<double>(midCount)) : 0.0;

    // Normalize smoothed response for display & correction
    for (auto& pt : res.smoothedDb)
        pt.db -= refLevelDb;
    for (auto& pt : res.rawMeasuredDb)
        pt.db -= refLevelDb;
    for (auto& pt : res.micCompensatedDb)
        pt.db -= refLevelDb;

    // Build target curve & clamped inverse correction
    res.targetCurveDb.reserve(res.smoothedDb.size());
    res.correctionDb.reserve(res.smoothedDb.size());

    const double taperOctaves = 0.25;
    const double logFMin = std::log2(fMin);
    const double logFMax = std::log2(fMax);

    for (const auto& pt : res.smoothedDb)
    {
        double targetDb = 0.0;
        if (corrCfg.targetMode == TargetCurveMode::RoomTilt)
        {
            // -0.8 dB/octave referenced to 1000 Hz, flattened below 100 Hz
            const double fTilt = std::max(pt.freqHz, 100.0);
            targetDb = -0.8 * std::log2(fTilt / 1000.0);
        }

        double rawCorr = std::clamp(targetDb - pt.db, corrCfg.maxCutDb, corrCfg.maxBoostDb);

        // Smooth taper outside [fMin, fMax]
        const double logF = std::log2(std::max(pt.freqHz, 1.0));
        double bandWeight = 1.0;
        if (logF < logFMin)
        {
            const double d = (logFMin - logF) / taperOctaves;
            bandWeight = d >= 1.0 ? 0.0 : 0.5 * (1.0 + std::cos(std::numbers::pi * d));
        }
        else if (logF > logFMax)
        {
            const double d = (logF - logFMax) / taperOctaves;
            bandWeight = d >= 1.0 ? 0.0 : 0.5 * (1.0 + std::cos(std::numbers::pi * d));
        }

        res.targetCurveDb.push_back({ pt.freqHz, targetDb, 0.0 });
        res.correctionDb.push_back({ pt.freqHz, rawCorr * bandWeight, 0.0 });
    }

    res.fittedBands = fitParametricEQ(res.correctionDb,
                                      corrCfg.numPeqBands,
                                      sr,
                                      corrCfg.maxCutDb,
                                      corrCfg.maxBoostDb,
                                      fMin,
                                      fMax);

    res.ok = true;
    return res;
}

ProfileData RoomMeasurer::buildProfileFromAnalysis(const AnalysisResult& leftResult,
                                                   const AnalysisResult* rightResult,
                                                   const juce::String& profileName,
                                                   const CorrectionConfig& corrCfg)
{
    ProfileData p;
    p.name = profileName.isNotEmpty() ? profileName : "Measured Room Calibration";
    p.source = "OpenRef Room Measurement (" + corrCfg.micProfile.name + ")";
    p.category = DeviceCategory::Room;
    p.sourceType = leftResult.ok ? ProfileSourceType::RoomMeasured : ProfileSourceType::Empty;

    auto populateChannel = [](ChannelCurve& ch, const AnalysisResult& r)
    {
        ch.preampDb = 0.0;
        ch.bands = r.fittedBands;
        ch.eqCurve = r.correctionDb;
        ch.rawCurve = r.smoothedDb;
        ch.targetCurve = r.targetCurveDb;
    };

    if (leftResult.ok)
        populateChannel(p.left, leftResult);

    if (rightResult != nullptr && rightResult->ok)
    {
        p.dualMono = true;
        populateChannel(p.right, *rightResult);
    }

    return p;
}

void RoomMeasurer::prepare(double sampleRate, int /*maxBlockSize*/)
{
    if (sampleRate > 0.0)
        currentSampleRate = sampleRate;
}

void RoomMeasurer::reset()
{
    state.store(CaptureState::Idle, std::memory_order_release);
    progress01.store(0.0f, std::memory_order_relaxed);
    liveMicLevelDb.store(-100.0f, std::memory_order_relaxed);
    micClipped.store(false, std::memory_order_relaxed);
    sweepSamplePos = 0;
    totalCaptureSamples = 0;
    noiseFloorSqAccum = 0.0;
    noiseFloorCount = 0;
    signalPeakSq = 0.0;
}

void RoomMeasurer::startMonitoring()
{
    micClipped.store(false, std::memory_order_relaxed);
    state.store(CaptureState::MonitoringLevel, std::memory_order_release);
}

void RoomMeasurer::stopMonitoring()
{
    state.store(CaptureState::Idle, std::memory_order_release);
}

bool RoomMeasurer::startSweepCapture(const SweepConfig& cfg)
{
    activeSweepCfg = cfg;
    if (activeSweepCfg.sampleRate <= 0.0)
        activeSweepCfg.sampleRate = currentSampleRate;

    playbackSweep = generateLogSweep(activeSweepCfg);
    const int tailSamples = std::max(1024, static_cast<int>(std::round(activeSweepCfg.tailSec * activeSweepCfg.sampleRate)));
    totalCaptureSamples = playbackSweep.size() + static_cast<size_t>(tailSamples);
    recordedBuffer.assign(totalCaptureSamples, 0.0f);

    sweepSamplePos = 0;
    noiseFloorSqAccum = 0.0;
    noiseFloorCount = 0;
    signalPeakSq = 0.0;
    micClipped.store(false, std::memory_order_relaxed);
    progress01.store(0.0f, std::memory_order_relaxed);
    state.store(CaptureState::Sweeping, std::memory_order_release);
    return true;
}

void RoomMeasurer::cancelCapture()
{
    state.store(CaptureState::Idle, std::memory_order_release);
    progress01.store(0.0f, std::memory_order_relaxed);
}

void RoomMeasurer::processAudio(const float* micInput,
                                float* outLeft,
                                float* outRight,
                                int numSamples) noexcept
{
    // Strict Feedback Guard: NEVER copy micInput to outLeft / outRight!
    double blockSumSq = 0.0;
    float blockPeak = 0.0f;

    if (micInput != nullptr)
    {
        for (int n = 0; n < numSamples; ++n)
        {
            const float s = micInput[n];
            const float a = std::abs(s);
            blockPeak = std::max(blockPeak, a);
            blockSumSq += static_cast<double>(s) * static_cast<double>(s);
        }
    }

    if (blockPeak >= 0.99f)
        micClipped.store(true, std::memory_order_relaxed);

    const double rms = numSamples > 0 ? std::sqrt(blockSumSq / static_cast<double>(numSamples)) : 0.0;
    const float db = static_cast<float>(20.0 * std::log10(std::max(rms, 1.0e-5)));
    liveMicLevelDb.store(db, std::memory_order_relaxed);

    const auto curState = state.load(std::memory_order_acquire);
    if (curState != CaptureState::Sweeping)
    {
        if (outLeft != nullptr)
            std::fill_n(outLeft, numSamples, 0.0f);
        if (outRight != nullptr)
            std::fill_n(outRight, numSamples, 0.0f);
        return;
    }

    for (int n = 0; n < numSamples; ++n)
    {
        float sweepOut = 0.0f;
        if (sweepSamplePos < playbackSweep.size())
            sweepOut = playbackSweep[sweepSamplePos];

        if (sweepSamplePos < totalCaptureSamples)
        {
            const float micSample = micInput != nullptr ? micInput[n] : 0.0f;
            recordedBuffer[sweepSamplePos] = micSample;

            const double sSq = static_cast<double>(micSample) * static_cast<double>(micSample);
            if (sweepSamplePos < playbackSweep.size())
                signalPeakSq = std::max(signalPeakSq, sSq);
            else
            {
                noiseFloorSqAccum += sSq;
                ++noiseFloorCount;
            }
            ++sweepSamplePos;
        }

        if (outLeft != nullptr)
        {
            outLeft[n] = (activeSweepCfg.routing == OutputRouting::Left ||
                          activeSweepCfg.routing == OutputRouting::MonoBoth)
                             ? sweepOut
                             : 0.0f;
        }
        if (outRight != nullptr)
        {
            outRight[n] = (activeSweepCfg.routing == OutputRouting::Right ||
                           activeSweepCfg.routing == OutputRouting::MonoBoth)
                              ? sweepOut
                              : 0.0f;
        }
    }

    const float p = totalCaptureSamples > 0
                          ? static_cast<float>(sweepSamplePos) / static_cast<float>(totalCaptureSamples)
                          : 1.0f;
    progress01.store(std::clamp(p, 0.0f, 1.0f), std::memory_order_relaxed);

    if (sweepSamplePos >= totalCaptureSamples)
    {
        const double noiseMeanSq = noiseFloorCount > 0
                                       ? (noiseFloorSqAccum / static_cast<double>(noiseFloorCount))
                                       : 1.0e-10;
        const double snrDb = 10.0 * std::log10(std::max(signalPeakSq, 1.0e-10) / std::max(noiseMeanSq, 1.0e-10));
        lastEstimatedSnrDb.store(snrDb, std::memory_order_relaxed);
        state.store(CaptureState::CaptureReady, std::memory_order_release);
    }
}

std::vector<float> RoomMeasurer::retrieveCapturedBuffer()
{
    if (state.load(std::memory_order_acquire) != CaptureState::CaptureReady)
        return {};
    state.store(CaptureState::Idle, std::memory_order_release);
    return recordedBuffer;
}

} // namespace openref
