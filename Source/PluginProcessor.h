#pragma once

#include "DSP/DualStageEngine.h"
#include "DSP/RoomMeasurer.h"
#include "Network/RepoManager.h"
#include "Profiles/ProfileModels.h"
#include "Profiles/TranslationPresets.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <mutex>

namespace openref
{

class OpenRefAudioProcessor final : public juce::AudioProcessor,
                                    private juce::AudioProcessorValueTreeState::Listener,
                                    private juce::AsyncUpdater,
                                    private juce::Thread
{
public:
    enum class MicInputSource
    {
        Sidechain = 0,
        MainLeft,
        MainRight
    };

    struct SlotSnapshot
    {
        ProfileData calProfile;
        ProfileData customTransProfile;
        float calAmount = 100.0f;
        int targetPreset = 0;
        float tilt = 0.0f;
        float bass = 0.0f;
        float treble = 0.0f;
        bool transEnabled = false;
        int transPreset = 0;
        float crossfeed = 0.0f;
    };

    OpenRefAudioProcessor();
    ~OpenRefAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.2; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "Default"; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Public API for Editor & Modals
    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }
    DualStageEngine& getEngine() noexcept { return engine; }
    const DualStageEngine& getEngine() const noexcept { return engine; }
    RoomMeasurer& getRoomMeasurer() noexcept { return roomMeasurer; }
    RepoManager& getRepoManager() noexcept { return repoManager; }

    void setCalibrationProfile(const ProfileData& profile);
    void clearCalibrationProfile();
    ProfileData getCalibrationProfile() const;

    void setCustomTranslationProfile(const ProfileData& profile);
    ProfileData getCustomTranslationProfile() const;

    void setMicInputSource(MicInputSource src) noexcept { micInputSource.store(static_cast<int>(src), std::memory_order_relaxed); }
    MicInputSource getMicInputSource() const noexcept { return static_cast<MicInputSource>(micInputSource.load(std::memory_order_relaxed)); }

    double getCurrentSampleRate() const noexcept { return preparedSampleRate.load(std::memory_order_relaxed); }
    bool hasSidechainBusActive() const noexcept;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    void parameterChanged(const juce::String& parameterID, float newValue) override;
    void handleAsyncUpdate() override;
    void run() override;

    void triggerEngineRebuild();
    EngineConfig captureEngineConfigLocked() const;
    void syncRealtimeParams();
    void switchSlot(int newSlotIndex);
    void saveCurrentToSlotLocked(int slotIdx);

    juce::AudioProcessorValueTreeState apvts;

    DualStageEngine engine;
    RoomMeasurer roomMeasurer;
    RepoManager repoManager;

    mutable std::mutex stateMutex;
    ProfileData activeCalProfile;
    ProfileData customTransProfile;
    std::array<SlotSnapshot, 4> slotSnapshots {};
    int currentSlotIndex = 0;
    bool suppressingSlotSwitch = false;

    std::atomic<double> preparedSampleRate { 48000.0 };
    std::atomic<int> preparedBlockSize { 512 };
    std::atomic<int> micInputSource { static_cast<int>(MicInputSource::Sidechain) };
    std::atomic<bool> rebuildRequested { false };
    std::atomic<int> lastReportedLatency { 0 };

    std::vector<float> zeroMicScratch;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenRefAudioProcessor)
};

} // namespace openref
