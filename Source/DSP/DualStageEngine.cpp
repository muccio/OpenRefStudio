#include "DualStageEngine.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace openref
{

namespace
{
double evaluateChannelCurveDb(const ChannelCurve& ch,
                              const BiquadCascade& fittedCascade,
                              double freqHz,
                              double sampleRate,
                              double amount01,
                              bool useCurveDirectly) noexcept
{
    double db = 0.0;
    if (useCurveDirectly && !ch.eqCurve.empty())
        db = interpolateCurveLogFreq(ch.eqCurve, freqHz) + ch.preampDb;
    else
        db = fittedCascade.magnitudeDbAt(freqHz, sampleRate);

    return db * amount01;
}
} // namespace

DualStageEngine::DualStageEngine()
    : slots { EngineSlot(convQueue), EngineSlot(convQueue), EngineSlot(convQueue), EngineSlot(convQueue) }
{
    const auto grid = buildLogFrequencyGrid(kDisplayGridSize, 20.0, 20000.0);
    for (int i = 0; i < kDisplayGridSize; ++i)
        displayCurves.freqs[static_cast<size_t>(i)] = static_cast<float>(grid[static_cast<size_t>(i)]);

    slots[0].state.store(SlotState::InUseByAudio, std::memory_order_release);
}

DualStageEngine::~DualStageEngine() = default;

std::vector<BiquadBand> DualStageEngine::buildTargetBands(TargetPreset preset,
                                                          double tiltDbPerOct,
                                                          double bassDb,
                                                          double trebleDb)
{
    std::vector<BiquadBand> bands;

    switch (preset)
    {
        case TargetPreset::Flat:
            break;

        case TargetPreset::Harman2018:
            bands.push_back({ FilterType::LowShelf, 105.0, 4.0, 0.707, true });
            bands.push_back({ FilterType::HighShelf, 6500.0, -1.5, 0.707, true });
            break;

        case TargetPreset::RoomTilt08:
            // -0.8 dB/oct relative to 1 kHz (warmer room curve)
            bands.push_back({ FilterType::LowShelf, 180.0, 1.76, 0.45, true });
            bands.push_back({ FilterType::Peaking, 550.0, 0.64, 0.50, true });
            bands.push_back({ FilterType::Peaking, 1800.0, -0.64, 0.50, true });
            bands.push_back({ FilterType::HighShelf, 5500.0, -1.76, 0.45, true });
            break;
    }

    if (std::abs(tiltDbPerOct) > 0.01)
    {
        bands.push_back({ FilterType::LowShelf, 180.0, -2.2 * tiltDbPerOct, 0.45, true });
        bands.push_back({ FilterType::Peaking, 550.0, -0.8 * tiltDbPerOct, 0.50, true });
        bands.push_back({ FilterType::Peaking, 1800.0, 0.8 * tiltDbPerOct, 0.50, true });
        bands.push_back({ FilterType::HighShelf, 5500.0, 2.2 * tiltDbPerOct, 0.45, true });
    }

    if (std::abs(bassDb) > 0.01)
        bands.push_back({ FilterType::LowShelf, 105.0, bassDb, 0.707, true });

    if (std::abs(trebleDb) > 0.01)
        bands.push_back({ FilterType::HighShelf, 8000.0, trebleDb, 0.707, true });

    return bands;
}

void DualStageEngine::prepare(double sampleRate, int maxBlockSize)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    currentMaxBlockSize = std::max(16, maxBlockSize);

    crossfadeTotalSamples = std::max(32, static_cast<int>(std::round(0.015 * currentSampleRate)));

    crossfadeBuffer.setSize(3, currentMaxBlockSize, false, true, false);
    dryDelayBuffer.setSize(2, kMaxDryDelayCapacity, false, true, false);
    dryDelayBuffer.clear();
    dryDelayWritePos = 0;

    crossfeed.prepare(currentSampleRate);

    bypassWetSmoother.reset(currentSampleRate, 0.010);
    bypassWetSmoother.setCurrentAndTargetValue(bypassed.load(std::memory_order_relaxed) ? 0.0f : 1.0f);

    monitorGainSmoother.reset(currentSampleRate, 0.015);
    const double initGainDb = (dimEnabled.load(std::memory_order_relaxed) ? -15.0 : 0.0)
                              + outputTrimDb.load(std::memory_order_relaxed);
    monitorGainSmoother.setCurrentAndTargetValue(static_cast<float>(std::pow(10.0, initGainDb / 20.0)));

    headroomSmoother.reset(currentSampleRate, 0.010);
    headroomSmoother.setCurrentAndTargetValue(slots[static_cast<size_t>(activeSlotIdx)].safeHeadroomLinear);

    limiterReleaseCoeff = static_cast<float>(std::exp(-1.0 / (0.060 * currentSampleRate)));
    limiterEnvelope = 1.0f;

    juce::dsp::ProcessSpec spec {
        currentSampleRate,
        static_cast<juce::uint32>(currentMaxBlockSize),
        2u
    };

    for (auto& slot : slots)
    {
        slot.conv.prepare(spec);
        slot.conv.reset();
        slot.iirLeft.setSampleRate(currentSampleRate);
        slot.iirRight.setSampleRate(currentSampleRate);
        slot.iirLeft.reset();
        slot.iirRight.reset();
    }

    preFftFifo.reset();
    postFftFifo.reset();
}

void DualStageEngine::reset() noexcept
{
    for (auto& slot : slots)
    {
        slot.iirLeft.reset();
        slot.iirRight.reset();
        slot.conv.reset();
    }
    crossfeed.reset();
    dryDelayBuffer.clear();
    dryDelayWritePos = 0;
    limiterEnvelope = 1.0f;
    preFftFifo.reset();
    postFftFifo.reset();
}

void DualStageEngine::populateSlot(EngineSlot& slot,
                                   const EngineConfig& cfg,
                                   DisplayCurvesSnapshot& outCurves)
{
    const double sr = cfg.sampleRate > 0.0 ? cfg.sampleRate : currentSampleRate;
    const int taps = std::clamp(cfg.firTaps, 512, 8192);
    const double calWet = std::clamp(cfg.calAmount01, 0.0, 1.0);

    // Build IIR cascades for Calibration, Target, and Translation
    const auto& calL = cfg.calProfile.left;
    const auto& calR = cfg.calProfile.getRight();

    const auto targetBands = buildTargetBands(cfg.targetPreset, cfg.tiltDbPerOct, cfg.bassDb, cfg.trebleDb);
    BiquadCascade targetCascade;
    targetCascade.setBands(targetBands, sr, 1.0, 0.0);

    // Individual unscaled cascades used when evaluating dense eqCurve vs bands
    BiquadCascade calRawCascadeL, calRawCascadeR;
    calRawCascadeL.setBands(calL.bands, sr, 1.0, calL.preampDb);
    calRawCascadeR.setBands(calR.bands, sr, 1.0, calR.preampDb);

    BiquadCascade transRawCascadeL, transRawCascadeR;
    if (cfg.translationEnabled && cfg.transProfile.isValid())
    {
        transRawCascadeL.setBands(cfg.transProfile.left.bands, sr, 1.0, cfg.transProfile.left.preampDb);
        transRawCascadeR.setBands(cfg.transProfile.getRight().bands, sr, 1.0, cfg.transProfile.getRight().preampDb);
    }

    // Combined IIR cascade for Zero Latency mode (respecting kMaxBands = 32)
    auto buildCombinedBands = [&](const ChannelCurve& calCh,
                                  const ChannelCurve* transCh,
                                  double& outPreampDb) -> std::vector<BiquadBand>
    {
        std::vector<BiquadBand> combined;
        outPreampDb = 0.0;

        if (cfg.calProfile.isValid())
        {
            outPreampDb += calCh.preampDb * calWet;
            for (const auto& b : calCh.bands)
            {
                if (!b.enabled)
                    continue;
                BiquadBand sb = b;
                if (sb.type == FilterType::Peaking ||
                    sb.type == FilterType::LowShelf ||
                    sb.type == FilterType::HighShelf)
                {
                    sb.gainDb *= calWet;
                    if (std::abs(sb.gainDb) < 1.0e-5)
                        continue;
                }
                else if (calWet < 0.001)
                {
                    continue;
                }
                combined.push_back(sb);
            }
        }

        for (const auto& tb : targetBands)
            combined.push_back(tb);

        if (transCh != nullptr)
        {
            outPreampDb += transCh->preampDb;
            for (const auto& tb : transCh->bands)
            {
                if (tb.enabled)
                    combined.push_back(tb);
            }
        }

        return combined;
    };

    const ChannelCurve* transL = (cfg.translationEnabled && cfg.transProfile.isValid())
                                     ? &cfg.transProfile.left
                                     : nullptr;
    const ChannelCurve* transR = (cfg.translationEnabled && cfg.transProfile.isValid())
                                     ? &cfg.transProfile.getRight()
                                     : nullptr;

    double preampL = 0.0, preampR = 0.0;
    const auto bandsL = buildCombinedBands(calL, transL, preampL);
    const auto bandsR = buildCombinedBands(calR, transR, preampR);

    slot.iirLeft.setBands(bandsL, sr, 1.0, preampL);
    slot.iirRight.setBands(bandsR, sr, 1.0, preampR);
    slot.iirLeft.reset();
    slot.iirRight.reset();

    // Determine exact combined magnitude evaluator for FIR & Safe Headroom
    const bool calHasCurveOnly = cfg.calProfile.isValid() &&
                                 (cfg.calProfile.sourceType == ProfileSourceType::AutoEqCsv ||
                                  cfg.calProfile.sourceType == ProfileSourceType::GraphicEQ ||
                                  cfg.calProfile.sourceType == ProfileSourceType::RoomMeasured ||
                                  cfg.calProfile.sourceType == ProfileSourceType::WavIR) &&
                                 !calL.eqCurve.empty();

    const bool transHasCurveOnly = cfg.translationEnabled && cfg.transProfile.isValid() &&
                                   cfg.transProfile.left.bands.empty() &&
                                   !cfg.transProfile.left.eqCurve.empty();

    auto evalCalDb = [&](double f, bool rightCh) -> double
    {
        if (!cfg.calProfile.isValid())
            return 0.0;
        const auto& ch = rightCh ? calR : calL;
        const auto& casc = rightCh ? calRawCascadeR : calRawCascadeL;
        if (cfg.phaseMode != PhaseMode::ZeroLatency && calHasCurveOnly && !ch.eqCurve.empty())
            return evaluateChannelCurveDb(ch, casc, f, sr, calWet, true);
        if (ch.bands.empty() && !ch.eqCurve.empty())
            return evaluateChannelCurveDb(ch, casc, f, sr, calWet, true);
        return casc.magnitudeDbAt(f, sr) * calWet;
    };

    auto evalTransDb = [&](double f, bool rightCh) -> double
    {
        if (!cfg.translationEnabled || !cfg.transProfile.isValid())
            return 0.0;
        const auto& ch = rightCh ? cfg.transProfile.getRight() : cfg.transProfile.left;
        const auto& casc = rightCh ? transRawCascadeR : transRawCascadeL;
        if (cfg.phaseMode != PhaseMode::ZeroLatency && !ch.eqCurve.empty() && transHasCurveOnly)
            return evaluateChannelCurveDb(ch, casc, f, sr, 1.0, true);
        if (ch.bands.empty() && !ch.eqCurve.empty())
            return evaluateChannelCurveDb(ch, casc, f, sr, 1.0, true);
        return casc.magnitudeDbAt(f, sr);
    };

    auto evalTotalDb = [&](double f, bool rightCh) -> double
    {
        return evalCalDb(f, rightCh) + targetCascade.magnitudeDbAt(f, sr) + evalTransDb(f, rightCh);
    };

    // Populate 256-pt display curves + compute Safe Headroom over 20 Hz .. 20 kHz
    const auto freqs = buildLogFrequencyGrid(kDisplayGridSize, 20.0, 20000.0);
    double maxPeakGainDb = 0.0;
    outCurves.hasRawCurve = cfg.calProfile.isValid() && !calL.rawCurve.empty();

    for (int i = 0; i < kDisplayGridSize; ++i)
    {
        const double f = freqs[static_cast<size_t>(i)];
        const double calDbL = evalCalDb(f, false);
        const double calDbR = evalCalDb(f, true);
        const double tgtDb = targetCascade.magnitudeDbAt(f, sr);
        const double trnDbL = evalTransDb(f, false);
        const double trnDbR = evalTransDb(f, true);

        const double netL = calDbL + tgtDb + trnDbL;
        const double netR = calDbR + tgtDb + trnDbR;

        maxPeakGainDb = std::max(maxPeakGainDb, std::max(netL, netR));

        outCurves.freqs[static_cast<size_t>(i)] = static_cast<float>(f);
        outCurves.rawDb[static_cast<size_t>(i)] = outCurves.hasRawCurve
                                                      ? static_cast<float>(interpolateCurveLogFreq(calL.rawCurve, f))
                                                      : 0.0f;
        outCurves.calEqDb[static_cast<size_t>(i)] = static_cast<float>(calDbL);
        outCurves.transDb[static_cast<size_t>(i)] = static_cast<float>(trnDbL);
        outCurves.netDb[static_cast<size_t>(i)] = static_cast<float>(netL);
    }

    slot.safeHeadroomDb = cfg.safeHeadroomEnabled ? -std::max(0.0, maxPeakGainDb) : 0.0;
    slot.safeHeadroomLinear = static_cast<float>(std::pow(10.0, slot.safeHeadroomDb / 20.0));
    slot.mode = cfg.phaseMode;

    if (cfg.phaseMode == PhaseMode::ZeroLatency)
    {
        slot.latencySamples = 0;
    }
    else
    {
        const bool directWavIr = cfg.phaseMode == PhaseMode::MinimumPhase &&
                                 cfg.calProfile.sourceType == ProfileSourceType::WavIR &&
                                 !calL.impulseResponse.empty() &&
                                 calWet >= 0.999 &&
                                 targetBands.empty() &&
                                 !cfg.translationEnabled;

        juce::AudioBuffer<float> irBuf;
        double irSourceSr = sr;

        if (directWavIr)
        {
            const auto& irL = calL.impulseResponse;
            const auto& irR = calR.impulseResponse.empty() ? irL : calR.impulseResponse;
            const int len = static_cast<int>(std::max(irL.size(), irR.size()));
            irSourceSr = calL.irSampleRate > 0.0 ? calL.irSampleRate : sr;
            irBuf.setSize(2, len, false, true, false);
            std::copy(irL.begin(), irL.end(), irBuf.getWritePointer(0));
            std::copy(irR.begin(), irR.end(), irBuf.getWritePointer(1));
            slot.latencySamples = 0;
        }
        else
        {
            auto evalL = [&](double f) { return evalTotalDb(f, false); };
            auto evalR = [&](double f) { return evalTotalDb(f, true); };

            std::vector<float> irL;
            std::vector<float> irR;

            if (cfg.phaseMode == PhaseMode::LinearPhase)
            {
                irL = FirSynthesizer::synthesizeLinearPhase(evalL, sr, taps, 8.0);
                irR = cfg.calProfile.dualMono || (transR != transL)
                          ? FirSynthesizer::synthesizeLinearPhase(evalR, sr, taps, 8.0)
                          : irL;
                slot.latencySamples = taps / 2;
            }
            else
            {
                irL = FirSynthesizer::synthesizeMinimumPhase(evalL, sr, taps);
                irR = cfg.calProfile.dualMono || (transR != transL)
                          ? FirSynthesizer::synthesizeMinimumPhase(evalR, sr, taps)
                          : irL;
                slot.latencySamples = 0;
            }

            irBuf.setSize(2, taps, false, true, false);
            std::copy_n(irL.data(), static_cast<size_t>(taps), irBuf.getWritePointer(0));
            std::copy_n(irR.data(), static_cast<size_t>(taps), irBuf.getWritePointer(1));
        }

        const juce::dsp::ProcessSpec spec {
            sr,
            static_cast<juce::uint32>(std::max(16, currentMaxBlockSize)),
            2u
        };

        slot.conv.loadImpulseResponse(std::move(irBuf),
                                      irSourceSr,
                                      juce::dsp::Convolution::Stereo::yes,
                                      juce::dsp::Convolution::Trim::no,
                                      juce::dsp::Convolution::Normalise::no);
        slot.conv.prepare(spec);
        slot.conv.reset();
    }

    outCurves.safeHeadroomDb = slot.safeHeadroomDb;
    outCurves.latencySamples = slot.latencySamples;
}

void DualStageEngine::applyConfigSync(const EngineConfig& cfg)
{
    const int targetIdx = (activeSlotIdx + 1) % kNumSlots;
    auto& slot = slots[static_cast<size_t>(targetIdx)];
    slot.state.store(SlotState::Building, std::memory_order_release);

    DisplayCurvesSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(curvesMutex);
        snap = displayCurves;
    }

    populateSlot(slot, cfg, snap);

    {
        std::lock_guard<std::mutex> lock(curvesMutex);
        displayCurves = snap;
    }

    const int prevIdx = activeSlotIdx;
    slot.state.store(SlotState::InUseByAudio, std::memory_order_release);
    activeSlotIdx = targetIdx;
    if (prevIdx != targetIdx)
        slots[static_cast<size_t>(prevIdx)].state.store(SlotState::Free, std::memory_order_release);

    pendingSlotIdx.store(-1, std::memory_order_release);
    fadingOldSlotIdx = -1;
    crossfadeSamplesRemaining = 0;

    headroomSmoother.setCurrentAndTargetValue(slot.safeHeadroomLinear);
    currentLatencySamples.store(slot.latencySamples, std::memory_order_release);
    currentSafeHeadroomDb.store(slot.safeHeadroomDb, std::memory_order_release);
}

bool DualStageEngine::buildAndSubmitAsync(const EngineConfig& cfg)
{
    int chosenIdx = -1;
    for (int i = 0; i < kNumSlots; ++i)
    {
        auto expected = SlotState::Free;
        if (slots[static_cast<size_t>(i)].state.compare_exchange_strong(
                expected, SlotState::Building, std::memory_order_acq_rel))
        {
            chosenIdx = i;
            break;
        }
    }

    if (chosenIdx < 0)
    {
        const int stalePending = pendingSlotIdx.exchange(-1, std::memory_order_acq_rel);
        if (stalePending >= 0)
        {
            slots[static_cast<size_t>(stalePending)].state.store(SlotState::Building, std::memory_order_release);
            chosenIdx = stalePending;
        }
    }

    if (chosenIdx < 0)
        return false;

    DisplayCurvesSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(curvesMutex);
        snap = displayCurves;
    }

    populateSlot(slots[static_cast<size_t>(chosenIdx)], cfg, snap);

    {
        std::lock_guard<std::mutex> lock(curvesMutex);
        displayCurves = snap;
    }

    slots[static_cast<size_t>(chosenIdx)].state.store(SlotState::Ready, std::memory_order_release);
    const int displaced = pendingSlotIdx.exchange(chosenIdx, std::memory_order_acq_rel);
    if (displaced >= 0 && displaced != chosenIdx)
    {
        auto expected = SlotState::Ready;
        slots[static_cast<size_t>(displaced)].state.compare_exchange_strong(
            expected, SlotState::Free, std::memory_order_acq_rel);
    }

    return true;
}

void DualStageEngine::setCrossfeedAmount(double amount01) noexcept
{
    crossfeed.setAmount(amount01);
}

void DualStageEngine::setBypassed(bool shouldBypass) noexcept
{
    bypassed.store(shouldBypass, std::memory_order_relaxed);
    bypassWetSmoother.setTargetValue(shouldBypass ? 0.0f : 1.0f);
}

void DualStageEngine::setMonitorMode(MonitorMode mode) noexcept
{
    monitorMode.store(static_cast<int>(mode), std::memory_order_relaxed);
}

void DualStageEngine::setSwapLR(bool swap) noexcept
{
    swapLR.store(swap, std::memory_order_relaxed);
}

void DualStageEngine::setDimEnabled(bool dim) noexcept
{
    dimEnabled.store(dim, std::memory_order_relaxed);
    const double totalDb = (dim ? -15.0 : 0.0) + outputTrimDb.load(std::memory_order_relaxed);
    monitorGainSmoother.setTargetValue(static_cast<float>(std::pow(10.0, totalDb / 20.0)));
}

void DualStageEngine::setOutputTrimDb(double trimDb) noexcept
{
    const double clamped = std::clamp(trimDb, -24.0, 12.0);
    outputTrimDb.store(clamped, std::memory_order_relaxed);
    const double totalDb = (dimEnabled.load(std::memory_order_relaxed) ? -15.0 : 0.0) + clamped;
    monitorGainSmoother.setTargetValue(static_cast<float>(std::pow(10.0, totalDb / 20.0)));
}

void DualStageEngine::processSlotBlock(EngineSlot& slot,
                                       float* left,
                                       float* right,
                                       int numSamples) noexcept
{
    if (slot.mode == PhaseMode::ZeroLatency)
    {
        slot.iirLeft.processMonoBlock(left, numSamples, 0);
        slot.iirRight.processMonoBlock(right, numSamples, 1);
    }
    else
    {
        float* chans[2] = { left, right };
        juce::dsp::AudioBlock<float> block(chans, 2u, static_cast<size_t>(numSamples));
        juce::dsp::ProcessContextReplacing<float> ctx(block);
        slot.conv.process(ctx);
    }
}

void DualStageEngine::processBlock(juce::AudioBuffer<float>& buffer) noexcept
{
    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();
    if (numSamples <= 0 || numChannels <= 0)
        return;

    float* left = buffer.getWritePointer(0);
    float* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    // 1. Check for lock-free slot swap -> start 15 ms equal-power crossfade
    const int incomingIdx = pendingSlotIdx.exchange(-1, std::memory_order_acq_rel);
    if (incomingIdx >= 0 && incomingIdx != activeSlotIdx)
    {
        auto expected = SlotState::Ready;
        if (slots[static_cast<size_t>(incomingIdx)].state.compare_exchange_strong(
                expected, SlotState::InUseByAudio, std::memory_order_acq_rel))
        {
            if (fadingOldSlotIdx >= 0 && fadingOldSlotIdx != activeSlotIdx)
                slots[static_cast<size_t>(fadingOldSlotIdx)].state.store(SlotState::Free, std::memory_order_release);

            fadingOldSlotIdx = activeSlotIdx;
            activeSlotIdx = incomingIdx;
            crossfadeSamplesRemaining = crossfadeTotalSamples;

            const auto& newSlot = slots[static_cast<size_t>(activeSlotIdx)];
            headroomSmoother.setTargetValue(newSlot.safeHeadroomLinear);
            currentLatencySamples.store(newSlot.latencySamples, std::memory_order_release);
            currentSafeHeadroomDb.store(newSlot.safeHeadroomDb, std::memory_order_release);
        }
    }

    // 2. Push Pre-FX mono sum to lock-free FFT FIFO
    pushToFifo(preFftFifo, preFftStorage, left, right != nullptr ? right : left, numSamples);

    const bool isMonoInput = (right == nullptr);
    const int maxChunk = std::max(1, crossfadeBuffer.getNumSamples());
    float* scratchL = crossfadeBuffer.getWritePointer(0);
    float* scratchR = crossfadeBuffer.getWritePointer(1);
    float* monoR = crossfadeBuffer.getWritePointer(2);

    const int curLatency = slots[static_cast<size_t>(activeSlotIdx)].latencySamples;
    const int delayLen = std::clamp(curLatency, 0, kMaxDryDelayCapacity - 1);
    float* delayBufL = dryDelayBuffer.getWritePointer(0);
    float* delayBufR = dryDelayBuffer.getWritePointer(1);

    constexpr float kLimiterCeiling = 0.966050879f; // 10^(-0.3 / 20)
    const auto monMode = static_cast<MonitorMode>(monitorMode.load(std::memory_order_relaxed));
    const bool doSwap = swapLR.load(std::memory_order_relaxed);
    const bool bypassNeedDry = bypassWetSmoother.isSmoothing() || bypassWetSmoother.getTargetValue() < 0.999f;

    float peakL = 0.0f, peakR = 0.0f;
    double sumSqL = 0.0, sumSqR = 0.0;

    for (int offset = 0; offset < numSamples; offset += maxChunk)
    {
        const int chunk = std::min(maxChunk, numSamples - offset);
        float* chunkL = left + offset;
        float* chunkR = isMonoInput ? monoR : (right + offset);
        if (isMonoInput)
            std::copy_n(chunkL, chunk, chunkR);

        // Record pre-FX dry audio in circular delay buffer before in-place processing
        for (int n = 0; n < chunk; ++n)
        {
            delayBufL[dryDelayWritePos] = chunkL[n];
            delayBufR[dryDelayWritePos] = chunkR[n];
            if (++dryDelayWritePos >= kMaxDryDelayCapacity)
                dryDelayWritePos = 0;
        }

        // 3. Process EQ/FIR stage (with 15ms equal-power crossfade if switching slots)
        if (fadingOldSlotIdx >= 0 && crossfadeSamplesRemaining > 0)
        {
            std::copy_n(chunkL, chunk, scratchL);
            std::copy_n(chunkR, chunk, scratchR);

            processSlotBlock(slots[static_cast<size_t>(fadingOldSlotIdx)], scratchL, scratchR, chunk);
            processSlotBlock(slots[static_cast<size_t>(activeSlotIdx)], chunkL, chunkR, chunk);

            for (int n = 0; n < chunk; ++n)
            {
                const float t = 1.0f - static_cast<float>(crossfadeSamplesRemaining)
                                           / static_cast<float>(std::max(1, crossfadeTotalSamples));
                const float angle = t * (0.5f * std::numbers::pi_v<float>);
                const float gOld = std::cos(angle);
                const float gNew = std::sin(angle);

                chunkL[n] = scratchL[n] * gOld + chunkL[n] * gNew;
                chunkR[n] = scratchR[n] * gOld + chunkR[n] * gNew;

                if (crossfadeSamplesRemaining > 0)
                    --crossfadeSamplesRemaining;
            }

            if (crossfadeSamplesRemaining <= 0)
            {
                slots[static_cast<size_t>(fadingOldSlotIdx)].state.store(SlotState::Free, std::memory_order_release);
                fadingOldSlotIdx = -1;
            }
        }
        else
        {
            processSlotBlock(slots[static_cast<size_t>(activeSlotIdx)], chunkL, chunkR, chunk);
        }

        // 4. BS2B Crossfeed
        crossfeed.processBlock(chunkL, chunkR, chunk);

        // 5. Safe Headroom + Safety Limiter (-0.3 dBFS) + Bypass + Monitor
        for (int n = 0; n < chunk; ++n)
        {
            const float hrGain = headroomSmoother.getNextValue();
            float l = chunkL[n] * hrGain;
            float r = chunkR[n] * hrGain;

            const float maxAbs = std::max(std::abs(l), std::abs(r));
            const float targetEnv = maxAbs > kLimiterCeiling ? (kLimiterCeiling / maxAbs) : 1.0f;
            if (targetEnv < limiterEnvelope)
                limiterEnvelope = targetEnv;
            else
                limiterEnvelope = targetEnv + limiterReleaseCoeff * (limiterEnvelope - targetEnv);

            l *= limiterEnvelope;
            r *= limiterEnvelope;

            const float wet = bypassWetSmoother.getNextValue();
            if (bypassNeedDry || wet < 0.9999f)
            {
                int readPos = dryDelayWritePos - (chunk - n) - delayLen;
                while (readPos < 0)
                    readPos += kMaxDryDelayCapacity;
                readPos %= kMaxDryDelayCapacity;

                const float dryL = delayBufL[readPos];
                const float dryR = delayBufR[readPos];
                l = dryL * (1.0f - wet) + l * wet;
                r = dryR * (1.0f - wet) + r * wet;
            }

            if (doSwap)
                std::swap(l, r);

            if (monMode == MonitorMode::Mono || monMode == MonitorMode::Mid)
            {
                const float m = 0.5f * (l + r);
                l = m;
                r = m;
            }
            else if (monMode == MonitorMode::Side)
            {
                const float s = 0.5f * (l - r);
                l = s;
                r = s;
            }

            const float monGain = monitorGainSmoother.getNextValue();
            l *= monGain;
            r *= monGain;

            chunkL[n] = l;
            if (!isMonoInput)
                chunkR[n] = r;

            peakL = std::max(peakL, std::abs(l));
            peakR = std::max(peakR, std::abs(r));
            sumSqL += static_cast<double>(l) * static_cast<double>(l);
            sumSqR += static_cast<double>(r) * static_cast<double>(r);
        }
    }

    // 6. Push Post-FX mono sum to lock-free FFT FIFO
    pushToFifo(postFftFifo, postFftStorage, left, !isMonoInput ? right : left, numSamples);

    meterPeakL.store(peakL, std::memory_order_relaxed);
    meterPeakR.store(peakR, std::memory_order_relaxed);
    meterRmsL.store(static_cast<float>(std::sqrt(sumSqL / static_cast<double>(numSamples))), std::memory_order_relaxed);
    meterRmsR.store(static_cast<float>(std::sqrt(sumSqR / static_cast<double>(numSamples))), std::memory_order_relaxed);
}

void DualStageEngine::pushToFifo(juce::AbstractFifo& fifo,
                                 std::array<float, kFftRingCapacity>& storage,
                                 const float* left,
                                 const float* right,
                                 int numSamples) noexcept
{
    if (left == nullptr || numSamples <= 0)
        return;

    const int freeSpace = fifo.getFreeSpace();
    if (freeSpace <= 0)
        return;

    const int toWrite = std::min(numSamples, freeSpace);
    const auto writer = fifo.write(toWrite);
    for (int i = 0; i < writer.blockSize1; ++i)
        storage[static_cast<size_t>(writer.startIndex1 + i)] = 0.5f * (left[i] + right[i]);
    for (int i = 0; i < writer.blockSize2; ++i)
    {
        const int srcIdx = writer.blockSize1 + i;
        storage[static_cast<size_t>(writer.startIndex2 + i)] = 0.5f * (left[srcIdx] + right[srcIdx]);
    }
}

int DualStageEngine::popFromFifo(juce::AbstractFifo& fifo,
                                 const std::array<float, kFftRingCapacity>& storage,
                                 float* dest,
                                 int maxSamples) noexcept
{
    if (dest == nullptr || maxSamples <= 0)
        return 0;

    const int avail = fifo.getNumReady();
    if (avail <= 0)
        return 0;

    const int toRead = std::min(avail, maxSamples);
    const auto reader = fifo.read(toRead);
    if (reader.blockSize1 > 0)
        std::copy_n(storage.data() + reader.startIndex1, static_cast<size_t>(reader.blockSize1), dest);
    if (reader.blockSize2 > 0)
        std::copy_n(storage.data() + reader.startIndex2, static_cast<size_t>(reader.blockSize2), dest + reader.blockSize1);
    return reader.blockSize1 + reader.blockSize2;
}

int DualStageEngine::popPreFftSamples(float* dest, int maxSamples) noexcept
{
    return popFromFifo(preFftFifo, preFftStorage, dest, maxSamples);
}

int DualStageEngine::popPostFftSamples(float* dest, int maxSamples) noexcept
{
    return popFromFifo(postFftFifo, postFftStorage, dest, maxSamples);
}

DisplayCurvesSnapshot DualStageEngine::getDisplayCurvesSnapshot() const
{
    std::lock_guard<std::mutex> lock(curvesMutex);
    return displayCurves;
}

} // namespace openref
