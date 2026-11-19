#pragma once

#include "../Profiles/ProfileModels.h"
#include "../Profiles/TranslationPresets.h"
#include "BiquadCascade.h"
#include "CrossfeedBS2B.h"
#include "FirSynthesizer.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <mutex>
#include <vector>

namespace openref
{

enum class PhaseMode
{
    ZeroLatency = 0,
    MinimumPhase,
    LinearPhase
};

enum class TargetPreset
{
    Flat = 0,
    Harman2018,
    RoomTilt08
};

enum class MonitorMode
{
    Stereo = 0,
    Mono,
    Mid,
    Side
};

struct EngineConfig
{
    double sampleRate = 48000.0;
    int maxBlockSize = 512;

    PhaseMode phaseMode = PhaseMode::ZeroLatency;
    int firTaps = 4096;

    ProfileData calProfile;
    double calAmount01 = 1.0;

    TargetPreset targetPreset = TargetPreset::Flat;
    double tiltDbPerOct = 0.0;
    double bassDb = 0.0;
    double trebleDb = 0.0;

    bool translationEnabled = false;
    ProfileData transProfile;

    bool safeHeadroomEnabled = true;
};

struct DisplayCurvesSnapshot
{
    std::array<float, kDisplayGridSize> freqs {};
    std::array<float, kDisplayGridSize> rawDb {};
    std::array<float, kDisplayGridSize> calEqDb {};
    std::array<float, kDisplayGridSize> transDb {};
    std::array<float, kDisplayGridSize> netDb {};
    bool hasRawCurve = false;
    double safeHeadroomDb = 0.0;
    int latencySamples = 0;
};

class DualStageEngine
{
public:
    static constexpr int kNumSlots = 4;
    static constexpr int kFftRingCapacity = 16384;

    DualStageEngine();
    ~DualStageEngine();

    void prepare(double sampleRate, int maxBlockSize);
    void reset() noexcept;

    // Synchronous build & install (used during prepare() and unit tests)
    void applyConfigSync(const EngineConfig& cfg);

    // Background thread build & atomic handoff for real-time audio thread
    bool buildAndSubmitAsync(const EngineConfig& cfg);

    // Real-time safe parameter updates (no slot rebuild required)
    void setCrossfeedAmount(double amount01) noexcept;
    void setBypassed(bool shouldBypass) noexcept;
    void setMonitorMode(MonitorMode mode) noexcept;
    void setSwapLR(bool swap) noexcept;
    void setDimEnabled(bool dim) noexcept;
    void setOutputTrimDb(double trimDb) noexcept;

    // Strict real-time audio thread processing: zero allocs, zero locks, zero I/O
    void processBlock(juce::AudioBuffer<float>& buffer) noexcept;

    int getLatencySamples() const noexcept { return currentLatencySamples.load(std::memory_order_acquire); }
    double getLastSafeHeadroomDb() const noexcept { return currentSafeHeadroomDb.load(std::memory_order_acquire); }

    // Meters (peak & RMS linear 0..1+)
    float getPeakLeft() const noexcept { return meterPeakL.load(std::memory_order_relaxed); }
    float getPeakRight() const noexcept { return meterPeakR.load(std::memory_order_relaxed); }
    float getRmsLeft() const noexcept { return meterRmsL.load(std::memory_order_relaxed); }
    float getRmsRight() const noexcept { return meterRmsR.load(std::memory_order_relaxed); }

    // Lock-free SPSC read from UI thread
    int popPreFftSamples(float* dest, int maxSamples) noexcept;
    int popPostFftSamples(float* dest, int maxSamples) noexcept;

    DisplayCurvesSnapshot getDisplayCurvesSnapshot() const;

    // Helper exposed for tests & UI
    static std::vector<BiquadBand> buildTargetBands(TargetPreset preset,
                                                    double tiltDbPerOct,
                                                    double bassDb,
                                                    double trebleDb);

private:
    enum class SlotState : int
    {
        Free = 0,
        Building,
        Ready,
        InUseByAudio
    };

    struct EngineSlot
    {
        explicit EngineSlot(juce::dsp::ConvolutionMessageQueue& queue)
            : conv(queue) {}

        std::atomic<SlotState> state { SlotState::Free };
        PhaseMode mode = PhaseMode::ZeroLatency;
        int latencySamples = 0;

        BiquadCascade iirLeft;
        BiquadCascade iirRight;
        juce::dsp::Convolution conv;

        float safeHeadroomLinear = 1.0f;
        double safeHeadroomDb = 0.0;
    };

    void populateSlot(EngineSlot& slot,
                      const EngineConfig& cfg,
                      DisplayCurvesSnapshot& outCurves);

    void processSlotBlock(EngineSlot& slot,
                          float* left,
                          float* right,
                          int numSamples) noexcept;

    void pushToFifo(juce::AbstractFifo& fifo,
                    std::array<float, kFftRingCapacity>& storage,
                    const float* left,
                    const float* right,
                    int numSamples) noexcept;

    int popFromFifo(juce::AbstractFifo& fifo,
                    const std::array<float, kFftRingCapacity>& storage,
                    float* dest,
                    int maxSamples) noexcept;

    double currentSampleRate = 48000.0;
    int currentMaxBlockSize = 512;

    juce::dsp::ConvolutionMessageQueue convQueue;
    std::array<EngineSlot, kNumSlots> slots;

    std::atomic<int> pendingSlotIdx { -1 };
    int activeSlotIdx = 0; // Owned by audio thread after prepare()
    int fadingOldSlotIdx = -1;
    int crossfadeSamplesRemaining = 0;
    int crossfadeTotalSamples = 720;

    std::atomic<int> currentLatencySamples { 0 };
    std::atomic<double> currentSafeHeadroomDb { 0.0 };

    // Real-time stage processors
    CrossfeedBS2B crossfeed;

    // Safety Limiter (-0.3 dBFS)
    float limiterEnvelope = 1.0f;
    float limiterReleaseCoeff = 0.999f;

    // Monitor & bypass controls
    std::atomic<bool> bypassed { false };
    std::atomic<int> monitorMode { static_cast<int>(MonitorMode::Stereo) };
    std::atomic<bool> swapLR { false };
    std::atomic<bool> dimEnabled { false };
    std::atomic<double> outputTrimDb { 0.0 };

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> bypassWetSmoother;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> monitorGainSmoother;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> headroomSmoother;

    // Pre-allocated audio-thread scratch buffers
    juce::AudioBuffer<float> crossfadeBuffer;
    juce::AudioBuffer<float> dryDelayBuffer;
    int dryDelayWritePos = 0;
    static constexpr int kMaxDryDelayCapacity = 16384;

    // Metering
    std::atomic<float> meterPeakL { 0.0f };
    std::atomic<float> meterPeakR { 0.0f };
    std::atomic<float> meterRmsL { 0.0f };
    std::atomic<float> meterRmsR { 0.0f };

    // Pre / Post lock-free FFT FIFOs
    juce::AbstractFifo preFftFifo { kFftRingCapacity };
    std::array<float, kFftRingCapacity> preFftStorage {};
    juce::AbstractFifo postFftFifo { kFftRingCapacity };
    std::array<float, kFftRingCapacity> postFftStorage {};

    // Display curves (shared ONLY between builder & UI, never audio thread)
    mutable std::mutex curvesMutex;
    DisplayCurvesSnapshot displayCurves;
};

} // namespace openref
