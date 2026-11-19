#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "DSP/BiquadCascade.h"
#include "DSP/CrossfeedBS2B.h"
#include "DSP/DualStageEngine.h"
#include "DSP/FirSynthesizer.h"
#include "DSP/MicProfiles.h"
#include "DSP/RoomMeasurer.h"
#include "Profiles/ProfileModels.h"
#include "Profiles/ProfileParser.h"
#include "Profiles/TranslationPresets.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace openref;
using Catch::Matchers::WithinAbs;

namespace
{
double measureSteadyStateSineGainDb(std::function<void(float*, float*, int)> processFn,
                                    double freqHz,
                                    double sampleRate,
                                    int totalSamples = 24000,
                                    int settleSamples = 12000)
{
    std::vector<float> left(static_cast<size_t>(totalSamples));
    std::vector<float> right(static_cast<size_t>(totalSamples));

    const double w = 2.0 * std::numbers::pi * freqHz / sampleRate;
    for (int n = 0; n < totalSamples; ++n)
    {
        const float s = static_cast<float>(0.25 * std::sin(w * static_cast<double>(n)));
        left[static_cast<size_t>(n)] = s;
        right[static_cast<size_t>(n)] = s;
    }

    processFn(left.data(), right.data(), totalSamples);

    double inSq = 0.0;
    double outSq = 0.0;
    for (int n = settleSamples; n < totalSamples; ++n)
    {
        const double ref = 0.25 * std::sin(w * static_cast<double>(n));
        inSq += ref * ref;
        outSq += static_cast<double>(left[static_cast<size_t>(n)])
                 * static_cast<double>(left[static_cast<size_t>(n)]);
    }

    return 10.0 * std::log10(std::max(outSq, 1.0e-18) / std::max(inSq, 1.0e-18));
}
} // namespace

TEST_CASE("ProfileParser parses EqualizerAPO, GraphicEQ, AutoEq CSV, WAV IR, and .cal", "[parser]")
{
    SECTION("EqualizerAPO / REW ParametricEQ with comments, OFF band, and comma decimals")
    {
        const juce::String apo =
            "# Header comment\n"
            "Preamp: -6,1 dB\n"
            "Filter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70\n"
            "Filter 2: ON PK Fc 1200 Hz Gain -3,5 dB Q 2,00 # inline comment\n"
            "Filter 3: OFF PK Fc 500 Hz Gain 10 dB Q 1.0\n"
            "Filter 4: ON HSC Fc 10000 Hz Gain -2.1 dB Q 0.70\n"
            "Filter 5: ON PK Fc 4000 Hz Gain 2.0 dB BW Oct 0.50\n";

        const auto res = ProfileParser::parseEqualizerApo(apo, "TestHeadphone");
        REQUIRE(res.ok);
        REQUIRE(res.profile.left.bands.size() == 5);
        REQUIRE_THAT(res.profile.left.preampDb, WithinAbs(-6.1, 1e-6));
        REQUIRE(res.profile.left.bands[0].type == FilterType::LowShelf);
        REQUIRE_THAT(res.profile.left.bands[1].gainDb, WithinAbs(-3.5, 1e-6));
        REQUIRE(res.profile.left.bands[2].enabled == false);
        REQUIRE(res.profile.left.bands[3].type == FilterType::HighShelf);
        REQUIRE_THAT(res.profile.left.bands[4].q, WithinAbs(std::sqrt(std::sqrt(2.0)) / (std::sqrt(2.0) - 1.0), 1e-4));
        REQUIRE(res.profile.left.eqCurve.size() == kDisplayGridSize);
    }

    SECTION("GraphicEQ format")
    {
        const juce::String geq =
            "Preamp: -2.0 dB\n"
            "GraphicEQ: 25 -4.0; 100 2.0; 1000 -3.0; 5000 3.5; 16000 -2.0\n";
        const auto res = ProfileParser::parseGraphicEq(geq, "TestGraphic");
        REQUIRE(res.ok);
        REQUIRE_THAT(res.profile.left.preampDb, WithinAbs(-2.0, 1e-6));
        REQUIRE(res.profile.left.eqCurve.size() == 5);
        REQUIRE(!res.profile.left.bands.empty());
    }

    SECTION("AutoEq CSV and merge with ParametricEQ")
    {
        const juce::String csv =
            "frequency,raw,equalization,target\n"
            "20.0,-6.0,6.0,0.0\n"
            "100.0,-2.0,4.0,2.0\n"
            "1000.0,0.0,0.0,0.0\n"
            "6000.0,4.0,-4.0,0.0\n"
            "20000.0,-5.0,5.0,0.0\n";
        const auto csvRes = ProfileParser::parseAutoEqCsv(csv, "HD650");
        REQUIRE(csvRes.ok);
        REQUIRE(csvRes.profile.left.rawCurve.size() == 5);
        REQUIRE(csvRes.profile.left.targetCurve.size() == 5);
        REQUIRE(csvRes.profile.left.eqCurve.size() == 5);

        auto peqRes = ProfileParser::parseEqualizerApo("Preamp: -4 dB\nFilter 1: ON PK Fc 6000 Hz Gain -4 dB Q 1.4\n", "HD650");
        REQUIRE(peqRes.ok);
        ProfileParser::mergeCsvWithParametricEq(peqRes.profile, csvRes.profile);
        REQUIRE(peqRes.profile.left.rawCurve.size() == 5);
        REQUIRE(peqRes.profile.left.targetCurve.size() == 5);
    }

    SECTION("WAV Impulse Response round-trip")
    {
        const auto tmpFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                 .getChildFile("openref_test_ir.wav");
        tmpFile.deleteFile();

        juce::AudioBuffer<float> irBuf(2, 256);
        irBuf.clear();
        irBuf.setSample(0, 0, 1.0f);
        irBuf.setSample(1, 0, 0.5f);

        juce::WavAudioFormat wavFormat;
        {
            std::unique_ptr<juce::FileOutputStream> fos(tmpFile.createOutputStream());
            REQUIRE(fos != nullptr);
            std::unique_ptr<juce::AudioFormatWriter> writer(
                wavFormat.createWriterFor(fos.get(), 48000.0, 2, 24, {}, 0));
            REQUIRE(writer != nullptr);
            fos.release();
            REQUIRE(writer->writeFromAudioSampleBuffer(irBuf, 0, 256));
        }

        const auto res = ProfileParser::parseWavIR(tmpFile, "UnitIR");
        tmpFile.deleteFile();

        REQUIRE(res.ok);
        REQUIRE(res.profile.dualMono);
        REQUIRE(res.profile.left.impulseResponse.size() == 256);
        REQUIRE_THAT(res.profile.left.impulseResponse[0], WithinAbs(1.0f, 1e-4f));
        REQUIRE_THAT(res.profile.right.impulseResponse[0], WithinAbs(0.5f, 1e-4f));
        REQUIRE_THAT(interpolateCurveLogFreq(res.profile.left.eqCurve, 1000.0), WithinAbs(0.0, 0.05));
        REQUIRE_THAT(interpolateCurveLogFreq(res.profile.right.eqCurve, 1000.0), WithinAbs(-6.02, 0.1));
    }

    SECTION("MicProfiles .cal parser & built-in LUT bounds")
    {
        const juce::String calTxt =
            "* UMIK-1 Calibration\n"
            "\"Sens Factor = -1.2 dB\"\n"
            "20.0 -1.5 0.0\n"
            "1000.0 0.0 0.0\n"
            "10000.0 2.5 0.0\n";
        const auto cal = parseCalFile(calTxt, "UMIK-1");
        REQUIRE(cal.responseDb.size() == 3);
        REQUIRE_THAT(cal.evaluateDb(20.0), WithinAbs(-1.5, 1e-6));
        REQUIRE_THAT(cal.evaluateDb(10000.0), WithinAbs(2.5, 1e-6));

        const auto sm58 = getBuiltInMicProfile(MicPresetType::ShureSM58);
        REQUIRE(sm58.defaultFMinHz == 75.0);
        REQUIRE(sm58.defaultFMaxHz == 11000.0);
        REQUIRE(sm58.evaluateDb(5000.0) > 3.5);
        REQUIRE(sm58.evaluateDb(35.0) < -8.0);
    }
}

TEST_CASE("BiquadCascade RBJ accuracy and Dry/Wet scaling", "[dsp][biquad]")
{
    constexpr double sr = 48000.0;
    const std::vector<BiquadBand> bands = {
        { FilterType::LowShelf,  100.0,  6.0, 0.707, true },
        { FilterType::Peaking,  1000.0, -6.0, 1.500, true },
        { FilterType::HighShelf, 8000.0, 4.0, 0.707, true }
    };

    BiquadCascade casc;
    casc.setBands(bands, sr, 1.0, 0.0);

    // Verify analytic vs time-domain processing at 1 kHz (-6 dB) and 40 Hz (~+5.8 dB)
    const double analytic1k = casc.magnitudeDbAt(1000.0, sr);
    REQUIRE_THAT(analytic1k, WithinAbs(-6.0, 0.1));

    const double timeDomain1k = measureSteadyStateSineGainDb(
        [&](float* l, float* r, int n) { casc.processBlock(l, r, n); },
        1000.0, sr);
    REQUIRE_THAT(timeDomain1k, WithinAbs(analytic1k, 0.05));

    // Verify 50% Wet scales each band's dB gain & preamp proportionally
    casc.setBands(bands, sr, 0.5, -4.0);
    REQUIRE_THAT(casc.magnitudeDbAt(1000.0, sr), WithinAbs(-5.0, 0.1)); // -2 dB preamp + -3 dB peak

    // Verify 0% Wet is unity
    casc.setBands(bands, sr, 0.0, -4.0);
    REQUIRE_THAT(casc.magnitudeDbAt(100.0, sr), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(casc.magnitudeDbAt(1000.0, sr), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(casc.magnitudeDbAt(10000.0, sr), WithinAbs(0.0, 1e-6));
}

TEST_CASE("FirSynthesizer linear-phase and minimum-phase accuracy", "[dsp][fir]")
{
    constexpr double sr = 48000.0;
    constexpr int taps = 4096;

    SECTION("Linear-phase Dirac delay is exact taps/2")
    {
        const auto ir = FirSynthesizer::synthesizeLinearPhase([](double) { return 0.0; }, sr, taps, 8.0);
        REQUIRE(ir.size() == static_cast<size_t>(taps));
        REQUIRE_THAT(ir[taps / 2], WithinAbs(1.0f, 1e-4f));
        for (int k = 1; k < taps / 2; ++k)
            REQUIRE_THAT(ir[static_cast<size_t>(taps / 2 - k)], WithinAbs(ir[static_cast<size_t>(taps / 2 + k)], 1e-6f));
    }

    SECTION("Minimum-phase & Linear-phase match multi-band target within +/-0.5 dB")
    {
        BiquadCascade targetRef;
        targetRef.setBands({
            { FilterType::LowShelf,  120.0,  5.0, 0.707, true },
            { FilterType::Peaking,  1200.0, -5.0, 1.400, true },
            { FilterType::HighShelf, 7000.0, 3.5, 0.707, true }
        }, sr, 1.0, 0.0);

        auto eval = [&](double f) { return targetRef.magnitudeDbAt(f, sr); };

        const auto linIr = FirSynthesizer::synthesizeLinearPhase(eval, sr, taps, 8.0);
        const auto minIr = FirSynthesizer::synthesizeMinimumPhase(eval, sr, taps);

        for (double f : { 60.0, 120.0, 400.0, 1200.0, 3500.0, 7000.0, 14000.0 })
        {
            const double expected = eval(f);
            REQUIRE_THAT(FirSynthesizer::evaluateFirMagnitudeDb(linIr, f, sr), WithinAbs(expected, 0.5));
            REQUIRE_THAT(FirSynthesizer::evaluateFirMagnitudeDb(minIr, f, sr), WithinAbs(expected, 0.5));
        }

        // Minimum-phase IR concentrates >95% of energy in first 25% of taps
        double totalEnergy = 0.0;
        double headEnergy = 0.0;
        for (size_t i = 0; i < minIr.size(); ++i)
        {
            const double e = static_cast<double>(minIr[i]) * static_cast<double>(minIr[i]);
            totalEnergy += e;
            if (i < minIr.size() / 4)
                headEnergy += e;
        }
        REQUIRE(headEnergy / totalEnergy > 0.95);
    }
}

TEST_CASE("CrossfeedBS2B mono sum and frequency-dependent crosstalk", "[dsp][crossfeed]")
{
    constexpr double sr = 48000.0;
    CrossfeedBS2B bs2b;
    bs2b.prepare(sr);
    bs2b.setAmount(1.0);

    // Exact flat mono center sum across frequencies
    for (double f : { 100.0, 700.0, 5000.0 })
    {
        bs2b.reset();
        const double gainDb = measureSteadyStateSineGainDb(
            [&](float* l, float* r, int n) { bs2b.processBlock(l, r, n); },
            f, sr);
        REQUIRE_THAT(gainDb, WithinAbs(0.0, 0.1));
    }

    // Left-only input produces stronger crosstalk into Right at 100 Hz than at 5 kHz
    auto measureCrosstalkRatioDb = [&](double f) -> double
    {
        bs2b.reset();
        const int N = 16000;
        std::vector<float> l(N), r(N, 0.0f);
        const double w = 2.0 * std::numbers::pi * f / sr;
        for (int n = 0; n < N; ++n)
            l[static_cast<size_t>(n)] = static_cast<float>(0.5 * std::sin(w * n));

        bs2b.processBlock(l.data(), r.data(), N);
        double rSq = 0.0;
        for (int n = 8000; n < N; ++n)
            rSq += static_cast<double>(r[static_cast<size_t>(n)]) * r[static_cast<size_t>(n)];
        return 10.0 * std::log10(std::max(rSq, 1e-18));
    };

    REQUIRE(measureCrosstalkRatioDb(100.0) > measureCrosstalkRatioDb(5000.0) + 6.0);

    // 0% crossfeed leaves R completely silent
    bs2b.setAmount(0.0);
    bs2b.prepare(sr);
    std::vector<float> l(512, 0.5f), r(512, 0.0f);
    bs2b.processBlock(l.data(), r.data(), 512);
    for (float s : r)
        REQUIRE_THAT(s, WithinAbs(0.0f, 1e-6f));
}

TEST_CASE("DualStageEngine modes, Safe Headroom, Limiter, Profile-on-Profile, Monitor, and XML", "[engine]")
{
    constexpr double sr = 48000.0;
    constexpr int blockSize = 256;

    const auto eqRes = ProfileParser::parseEqualizerApo(
        "Preamp: -3.0 dB\n"
        "Filter 1: ON LSC Fc 110 Hz Gain 5.0 dB Q 0.70\n"
        "Filter 2: ON PK Fc 2500 Hz Gain -4.0 dB Q 1.40\n",
        "TestPhone");
    REQUIRE(eqRes.ok);

    DualStageEngine engine;
    engine.prepare(sr, blockSize);

    EngineConfig cfg;
    cfg.sampleRate = sr;
    cfg.maxBlockSize = blockSize;
    cfg.calProfile = eqRes.profile;
    cfg.calAmount01 = 1.0;
    cfg.safeHeadroomEnabled = true;

    SECTION("Phase modes report exact latency and consistent steady-state response")
    {
        cfg.phaseMode = PhaseMode::ZeroLatency;
        engine.applyConfigSync(cfg);
        REQUIRE(engine.getLatencySamples() == 0);
        const double zeroGain2k5 = measureSteadyStateSineGainDb(
            [&](float* l, float* r, int n)
            {
                juce::AudioBuffer<float> buf(2, n);
                std::copy_n(l, n, buf.getWritePointer(0));
                std::copy_n(r, n, buf.getWritePointer(1));
                engine.processBlock(buf);
                std::copy_n(buf.getReadPointer(0), n, l);
            },
            2500.0, sr);

        cfg.phaseMode = PhaseMode::MinimumPhase;
        cfg.firTaps = 4096;
        engine.applyConfigSync(cfg);
        REQUIRE(engine.getLatencySamples() == 0);
        const double minGain2k5 = measureSteadyStateSineGainDb(
            [&](float* l, float* r, int n)
            {
                juce::AudioBuffer<float> buf(2, n);
                std::copy_n(l, n, buf.getWritePointer(0));
                std::copy_n(r, n, buf.getWritePointer(1));
                engine.processBlock(buf);
                std::copy_n(buf.getReadPointer(0), n, l);
            },
            2500.0, sr, 32000, 16000);

        cfg.phaseMode = PhaseMode::LinearPhase;
        cfg.firTaps = 4096;
        engine.applyConfigSync(cfg);
        REQUIRE(engine.getLatencySamples() == 2048);
        const double linGain2k5 = measureSteadyStateSineGainDb(
            [&](float* l, float* r, int n)
            {
                juce::AudioBuffer<float> buf(2, n);
                std::copy_n(l, n, buf.getWritePointer(0));
                std::copy_n(r, n, buf.getWritePointer(1));
                engine.processBlock(buf);
                std::copy_n(buf.getReadPointer(0), n, l);
            },
            2500.0, sr, 32000, 16000);

        REQUIRE_THAT(minGain2k5, WithinAbs(zeroGain2k5, 0.5));
        REQUIRE_THAT(linGain2k5, WithinAbs(zeroGain2k5, 0.5));
    }

    SECTION("Profile-on-Profile inverted cancellation")
    {
        cfg.phaseMode = PhaseMode::ZeroLatency;
        cfg.translationEnabled = true;
        cfg.transProfile = makeInvertedDeviceProfile(eqRes.profile);
        cfg.safeHeadroomEnabled = true;
        engine.applyConfigSync(cfg);

        for (double f : { 50.0, 200.0, 1000.0, 2500.0, 10000.0 })
        {
            const double netDb = measureSteadyStateSineGainDb(
                [&](float* l, float* r, int n)
                {
                    juce::AudioBuffer<float> buf(2, n);
                    std::copy_n(l, n, buf.getWritePointer(0));
                    std::copy_n(r, n, buf.getWritePointer(1));
                    engine.processBlock(buf);
                    std::copy_n(buf.getReadPointer(0), n, l);
                },
                f, sr);
            REQUIRE_THAT(netDb, WithinAbs(0.0, 0.25));
        }
    }

    SECTION("Safe Headroom & Safety Limiter -0.3 dBFS")
    {
        cfg.phaseMode = PhaseMode::ZeroLatency;
        cfg.calProfile = ProfileData{};
        cfg.bassDb = 12.0; // Large positive LF boost
        cfg.safeHeadroomEnabled = true;
        engine.applyConfigSync(cfg);
        REQUIRE(engine.getLastSafeHeadroomDb() <= -11.5);

        // Drive hot burst through engine and verify limiter clamps strictly <= -0.3 dBFS
        cfg.bassDb = 0.0;
        engine.applyConfigSync(cfg);
        juce::AudioBuffer<float> hot(2, 512);
        for (int n = 0; n < 512; ++n)
        {
            hot.setSample(0, n, 4.0f);
            hot.setSample(1, n, -4.0f);
        }
        engine.processBlock(hot);

        const float ceiling = std::pow(10.0f, -0.3f / 20.0f) + 1e-4f;
        for (int n = 0; n < 512; ++n)
        {
            REQUIRE(std::abs(hot.getSample(0, n)) <= ceiling);
            REQUIRE(std::abs(hot.getSample(1, n)) <= ceiling);
        }
    }

    SECTION("Monitor modes and XML state round-trip")
    {
        cfg.calProfile = ProfileData{};
        cfg.bassDb = 0.0;
        engine.applyConfigSync(cfg);

        juce::AudioBuffer<float> buf(2, 64);
        for (int n = 0; n < 64; ++n)
        {
            buf.setSample(0, n, 0.6f);
            buf.setSample(1, n, -0.2f);
        }

        engine.setMonitorMode(MonitorMode::Side);
        engine.processBlock(buf);
        // Side = 0.5 * (0.6 - (-0.2)) = 0.4
        REQUIRE_THAT(buf.getSample(0, 32), WithinAbs(0.4f, 1e-3f));
        REQUIRE_THAT(buf.getSample(1, 32), WithinAbs(0.4f, 1e-3f));

        // XML profile serialization round-trip
        auto xml = eqRes.profile.toXml("SavedCal");
        REQUIRE(xml != nullptr);
        const auto restored = ProfileData::fromXml(*xml);
        REQUIRE(restored.isValid());
        REQUIRE(restored.name == eqRes.profile.name);
        REQUIRE(restored.left.bands.size() == eqRes.profile.left.bands.size());
        REQUIRE_THAT(restored.left.preampDb, WithinAbs(eqRes.profile.left.preampDb, 1e-6));
    }
}

TEST_CASE("RoomMeasurer Farina sweep -> deconvolution -> Auto-PEQ round-trip", "[room][mandatory]")
{
    constexpr double sr = 48000.0;

    RoomMeasurer::SweepConfig sweepCfg;
    sweepCfg.sampleRate = sr;
    sweepCfg.startFreqHz = 20.0;
    sweepCfg.endFreqHz = 20000.0;
    sweepCfg.durationSec = 3.0;
    sweepCfg.levelDbFS = -18.0;
    sweepCfg.tailSec = 0.35;

    const auto sweep = RoomMeasurer::generateLogSweep(sweepCfg);
    REQUIRE(sweep.size() == static_cast<size_t>(std::round(3.0 * sr)));

    // Synthetic colored room: 4 realistic modal/crossover deviations + 128 samples acoustic delay
    const std::vector<BiquadBand> roomBands = {
        { FilterType::Peaking,  110.0,  6.0, 1.5, true },
        { FilterType::Peaking,  420.0, -5.0, 1.8, true },
        { FilterType::Peaking, 2200.0,  4.5, 1.3, true },
        { FilterType::Peaking, 7500.0, -3.5, 1.0, true }
    };

    BiquadCascade syntheticRoom;
    syntheticRoom.setBands(roomBands, sr, 1.0, 0.0);

    constexpr int acousticDelaySamples = 128;
    const int tailSamples = static_cast<int>(std::round(sweepCfg.tailSec * sr));
    std::vector<float> recorded(sweep.size() + static_cast<size_t>(tailSamples), 0.0f);

    for (size_t i = 0; i < sweep.size(); ++i)
    {
        const double y = syntheticRoom.processSample(static_cast<double>(sweep[i]), 0);
        const size_t dst = i + static_cast<size_t>(acousticDelaySamples);
        if (dst < recorded.size())
            recorded[dst] = static_cast<float>(y);
    }
    // Tail flush through room filter
    for (size_t i = sweep.size(); i + static_cast<size_t>(acousticDelaySamples) < recorded.size(); ++i)
        recorded[i + static_cast<size_t>(acousticDelaySamples)] = static_cast<float>(syntheticRoom.processSample(0.0, 0));

    // Step 1: Deconvolve and verify recovered frequency response matches synthetic room within +/-0.5 dB
    int peakIdx = 0;
    const auto ir = RoomMeasurer::deconvolveToImpulse(recorded, sweepCfg, &peakIdx);
    REQUIRE(!ir.empty());
    REQUIRE(peakIdx >= static_cast<int>(sweep.size()) - 10);

    const auto recovered = RoomMeasurer::computeMagnitudeResponse(ir, sr, kDisplayGridSize);
    for (double f : { 60.0, 110.0, 420.0, 1000.0, 2200.0, 7500.0, 14000.0 })
    {
        const double recDb = interpolateCurveLogFreq(recovered, f);
        const double trueDb = syntheticRoom.magnitudeDbAt(f, sr);
        REQUIRE_THAT(recDb, WithinAbs(trueDb, 0.5));
    }

    // Step 2: Run full analyzeTakes + Auto-PEQ fit -> verify room + Auto-PEQ residual within +/-1.5 dB!
    RoomMeasurer::CorrectionConfig corrCfg;
    corrCfg.micProfile = getBuiltInMicProfile(MicPresetType::GenericMic);
    corrCfg.fMinHz = 60.0;
    corrCfg.fMaxHz = 15000.0;
    corrCfg.maxCutDb = -12.0;
    corrCfg.maxBoostDb = 6.0;
    corrCfg.targetMode = RoomMeasurer::TargetCurveMode::Flat;
    corrCfg.smoothingMode = RoomMeasurer::SmoothingMode::SixthOctave;
    corrCfg.numPeqBands = 10;

    const auto analysis = RoomMeasurer::analyzeTakes({ recorded, recorded }, sweepCfg, corrCfg);
    REQUIRE(analysis.ok);
    REQUIRE(!analysis.fittedBands.empty());

    BiquadCascade autoPeq;
    autoPeq.setBands(analysis.fittedBands, sr, 1.0, 0.0);

    const auto checkFreqs = buildLogFrequencyGrid(80, 100.0, 10000.0);
    for (double f : checkFreqs)
    {
        const double residualDb = syntheticRoom.magnitudeDbAt(f, sr) + autoPeq.magnitudeDbAt(f, sr);
        INFO("Freq = " << f << " Hz, residual = " << residualDb << " dB");
        REQUIRE(std::abs(residualDb) <= 1.5);
    }

    SECTION("Mic LUT compensation subtracts SM58 presence peak and +6 dB clamp guards deep nulls")
    {
        const auto sm58 = getBuiltInMicProfile(MicPresetType::ShureSM58);
        BiquadCascade deepNullRoom;
        deepNullRoom.setBands({
            { FilterType::Peaking,  180.0, -18.0, 3.5, true }, // deep room null
            { FilterType::Peaking, 5000.0,   4.2, 2.0, true }  // matches SM58 presence peak
        }, sr, 1.0, 0.0);

        std::vector<float> nullRec(sweep.size() + static_cast<size_t>(tailSamples), 0.0f);
        for (size_t i = 0; i < sweep.size(); ++i)
            nullRec[i] = static_cast<float>(deepNullRoom.processSample(sweep[i], 0));

        RoomMeasurer::CorrectionConfig smCfg = corrCfg;
        smCfg.micProfile = sm58;
        smCfg.fMinHz = sm58.defaultFMinHz;
        smCfg.fMaxHz = sm58.defaultFMaxHz;

        const auto smRes = RoomMeasurer::analyzeTakes({ nullRec }, sweepCfg, smCfg);
        REQUIRE(smRes.ok);

        // Max boost clamp must strictly prevent boosting deep -18 dB null above +6.0 dB
        for (const auto& pt : smRes.correctionDb)
            REQUIRE(pt.db <= 6.01);

        // At 5 kHz, SM58 LUT (+4.2 dB) subtracts the +4.2 dB mic bump, leaving ~0 dB correction
        REQUIRE_THAT(interpolateCurveLogFreq(smRes.correctionDb, 5000.0), WithinAbs(0.0, 1.0));
    }

    SECTION("Feedback Guard strictly prevents live mic pass-through to outputs")
    {
        RoomMeasurer meas;
        meas.prepare(sr, 256);
        meas.startMonitoring();

        std::vector<float> mic(256, 0.75f);
        std::vector<float> outL(256, 99.0f);
        std::vector<float> outR(256, 99.0f);
        meas.processAudio(mic.data(), outL.data(), outR.data(), 256);

        for (int i = 0; i < 256; ++i)
        {
            REQUIRE(outL[static_cast<size_t>(i)] == 0.0f);
            REQUIRE(outR[static_cast<size_t>(i)] == 0.0f);
        }
    }
}
