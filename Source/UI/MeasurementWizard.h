#pragma once

#include "../PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace openref
{

class MeasurementWizard final : public juce::Component,
                                public juce::FileDragAndDropTarget,
                                private juce::Timer
{
public:
    explicit MeasurementWizard(OpenRefAudioProcessor& proc);
    ~MeasurementWizard() override;

    void openWizard();
    void closeWizard();

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    void timerCallback() override;
    void updateMicPreset();
    void loadCalFile(const juce::File& file);
    void startNextTake();
    void runAnalysis();
    void saveAndApplyProfile();

    RoomMeasurer::SweepConfig buildSweepConfig(RoomMeasurer::OutputRouting routing) const;
    RoomMeasurer::CorrectionConfig buildCorrectionConfig() const;

    OpenRefAudioProcessor& processor;

    MicProfile activeMicProfile = getBuiltInMicProfile(MicPresetType::GenericMic);
    std::vector<std::vector<float>> takesLeft;
    std::vector<std::vector<float>> takesRight;
    RoomMeasurer::AnalysisResult resultLeft;
    RoomMeasurer::AnalysisResult resultRight;

    bool measuringRightChannelNext = false;
    bool sweepInFlight = false;
    int targetTakesPerChannel = 3;

    juce::Label titleLabel;
    juce::TextButton btnClose { "Close" };

    juce::Label lblMicInput { {}, "Mic Input:" };
    juce::ComboBox cmbMicInput;
    juce::Label lblMicPreset { {}, "Mic Profile:" };
    juce::ComboBox cmbMicPreset;
    juce::TextButton btnLoadCal { "Load .cal..." };
    juce::Label lblBounds { {}, "Safe EQ [Hz]:" };
    juce::TextEditor edFMin;
    juce::TextEditor edFMax;

    juce::Label lblRouting { {}, "Speakers:" };
    juce::ComboBox cmbRouting;
    juce::Label lblDuration { {}, "Sweep:" };
    juce::ComboBox cmbDuration;
    juce::Label lblLevel { {}, "Level (dBFS):" };
    juce::Slider sldLevel;
    juce::Label lblTarget { {}, "Target:" };
    juce::ComboBox cmbTarget;
    juce::Label lblSmoothing { {}, "Smooth:" };
    juce::ComboBox cmbSmoothing;
    juce::Label lblTakes { {}, "Takes:" };
    juce::ComboBox cmbTakes;

    juce::TextButton btnLevelCheck { "Monitor Input" };
    juce::TextButton btnCaptureTake { "Capture Take" };
    juce::TextButton btnResetTakes { "Reset" };
    juce::TextButton btnAnalyze { "Analyze & Fit PEQ" };

    juce::Label lblProfileName { {}, "Profile Name:" };
    juce::TextEditor edProfileName;
    juce::TextButton btnSaveAndLoad { "Save & Load Calibration" };

    juce::Label statusLabel;
    juce::Rectangle<int> meterBounds;
    juce::Rectangle<int> previewPlotBounds;

    std::unique_ptr<juce::FileChooser> fileChooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MeasurementWizard)
};

} // namespace openref
