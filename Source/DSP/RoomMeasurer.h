#pragma once

#include "../Profiles/ProfileModels.h"
#include "BiquadCascade.h"
#include "MicProfiles.h"

#include <atomic>
#include <vector>

namespace openref
{

class RoomMeasurer
{
public:
    enum class OutputRouting
    {
        Left = 0,
        Right,
        MonoBoth
    };

    enum class TargetCurveMode
    {
        Flat = 0,
        RoomTilt // -0.8 dB/octave above 100 Hz
    };

    enum class SmoothingMode
    {
        SixthOctave = 0,
        Psychoacoustic // 1/6 oct < 1 kHz, 1/3 oct > 1 kHz
    };

    enum class CaptureState
    {
        Idle = 0,
        MonitoringLevel,
        Sweeping,
        CaptureReady
    };

    struct SweepConfig
    {
        double sampleRate = 48000.0;
        double startFreqHz = 20.0;
        double endFreqHz = 20000.0;
        double durationSec = 3.0;
        double levelDbFS = -18.0;
        double tailSec = 0.35;
        OutputRouting routing = OutputRouting::MonoBoth;
    };

    struct CorrectionConfig
    {
        MicProfile micProfile = getBuiltInMicProfile(MicPresetType::GenericMic);
        double fMinHz = 60.0;
        double fMaxHz = 15000.0;
        double maxCutDb = -12.0;
        double maxBoostDb = 6.0;
        TargetCurveMode targetMode = TargetCurveMode::Flat;
        SmoothingMode smoothingMode = SmoothingMode::Psychoacoustic;
        int numPeqBands = 10;
    };

    struct AnalysisResult
    {
        bool ok = false;
        juce::String error;
        std::vector<float> windowedIR;
        std::vector<FreqPoint> rawMeasuredDb;
        std::vector<FreqPoint> micCompensatedDb;
        std::vector<FreqPoint> smoothedDb;
        std::vector<FreqPoint> targetCurveDb;
        std::vector<FreqPoint> correctionDb;
        std::vector<BiquadBand> fittedBands;
        double peakImpulseDb = -100.0;
        int peakSampleIndex = 0;
        double estimatedSnrDb = 0.0;
    };

    RoomMeasurer() = default;

    // -------------------------------------------------------------------------
    // Offline / Algorithmic DSP Pipeline (also directly tested in OpenRefTests)
    // -------------------------------------------------------------------------
    static std::vector<float> generateLogSweep(const SweepConfig& cfg);
    static std::vector<float> generateInverseSweep(const SweepConfig& cfg);

    static std::vector<float> deconvolveToImpulse(const std::vector<float>& recorded,
                                                  const SweepConfig& cfg,
                                                  int* outPeakIndex = nullptr);

    static std::vector<FreqPoint> computeMagnitudeResponse(const std::vector<float>& ir,
                                                           double sampleRate,
                                                           int numGridPoints = kDisplayGridSize);

    static std::vector<FreqPoint> averageSpectraRms(
        const std::vector<std::vector<FreqPoint>>& takes);

    static std::vector<FreqPoint> applyFractionalOctaveSmoothing(
        const std::vector<FreqPoint>& curve,
        SmoothingMode mode);

    static AnalysisResult analyzeTakes(const std::vector<std::vector<float>>& recordedTakes,
                                       const SweepConfig& sweepCfg,
                                       const CorrectionConfig& corrCfg);

    static std::vector<BiquadBand> fitParametricEQ(const std::vector<FreqPoint>& targetCurve,
                                                   int maxBands = 10,
                                                   double sampleRate = 48000.0,
                                                   double minGainDb = -12.0,
                                                   double maxGainDb = 6.0,
                                                   double fMinFitHz = 20.0,
                                                   double fMaxFitHz = 20000.0);

    static ProfileData buildProfileFromAnalysis(const AnalysisResult& leftResult,
                                                const AnalysisResult* rightResult,
                                                const juce::String& profileName,
                                                const CorrectionConfig& corrCfg);

    // -------------------------------------------------------------------------
    // Real-Time Audio Thread Capture FSM (strict Feedback Guard)
    // -------------------------------------------------------------------------
    void prepare(double sampleRate, int maxBlockSize);
    void reset();

    void startMonitoring();
    void stopMonitoring();
    bool startSweepCapture(const SweepConfig& cfg);
    void cancelCapture();

    // Audio thread only: generates sweep output & records mic input (NEVER passes mic to output!)
    void processAudio(const float* micInput,
                      float* outLeft,
                      float* outRight,
                      int numSamples) noexcept;

    CaptureState getState() const noexcept { return state.load(std::memory_order_acquire); }
    float getProgress01() const noexcept { return progress01.load(std::memory_order_relaxed); }
    float getLiveMicLevelDb() const noexcept { return liveMicLevelDb.load(std::memory_order_relaxed); }
    bool didMicClip() const noexcept { return micClipped.load(std::memory_order_relaxed); }
    double getLastEstimatedSnrDb() const noexcept { return lastEstimatedSnrDb.load(std::memory_order_relaxed); }

    std::vector<float> retrieveCapturedBuffer();

private:
    static int nextPowerOfTwoOrder(int minSize) noexcept;

    double currentSampleRate = 48000.0;
    std::atomic<CaptureState> state { CaptureState::Idle };
    std::atomic<float> progress01 { 0.0f };
    std::atomic<float> liveMicLevelDb { -100.0f };
    std::atomic<bool> micClipped { false };
    std::atomic<double> lastEstimatedSnrDb { 0.0 };

    SweepConfig activeSweepCfg;
    std::vector<float> playbackSweep;
    std::vector<float> recordedBuffer;
    size_t sweepSamplePos = 0;
    size_t totalCaptureSamples = 0;
    double noiseFloorSqAccum = 0.0;
    size_t noiseFloorCount = 0;
    double signalPeakSq = 0.0;
};

} // namespace openref
