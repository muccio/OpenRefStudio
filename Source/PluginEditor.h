#pragma once

#include "PluginProcessor.h"
#include "UI/MeasurementWizard.h"
#include "UI/ProfileBrowser.h"
#include "UI/ResponseGraph.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

namespace openref
{

class OpenRefLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    OpenRefLookAndFeel();

    void drawRotarySlider(juce::Graphics& g,
                          int x, int y, int width, int height,
                          float sliderPosProportional,
                          float rotaryStartAngle,
                          float rotaryEndAngle,
                          juce::Slider& slider) override;

    void drawButtonBackground(juce::Graphics& g,
                              juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override;

    juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    juce::Font getLabelFont(juce::Label&) override;
};

class OpenRefAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                          public juce::FileDragAndDropTarget,
                                          private juce::Timer
{
public:
    explicit OpenRefAudioProcessorEditor(OpenRefAudioProcessor&);
    ~OpenRefAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    struct LabeledKnob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    void timerCallback() override;
    void setupKnob(LabeledKnob& k, const juce::String& name, const juce::String& paramId, const juce::String& suffix);
    void refreshActiveProfileText();
    void updateMonitorModeButtons();

    OpenRefAudioProcessor& audioProcessor;
    OpenRefLookAndFeel lookAndFeel;

    // Top bar
    juce::Label brandLabel;
    juce::Label activeProfileLabel;
    juce::TextButton btnClearProfile { "x" };
    juce::TextButton btnBrowse { "Browse / Download" };
    juce::TextButton btnMeasure { "Measure Room" };

    juce::ComboBox cmbPhaseMode;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attPhaseMode;
    juce::ComboBox cmbFirTaps;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attFirTaps;
    juce::Label latencyLabel;

    juce::TextButton btnSafeHeadroom { "Safe HR" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attSafeHeadroom;
    juce::TextButton btnBypass { "BYPASS" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attBypass;

    // Center graph
    ResponseGraph responseGraph;

    // Bottom Dock: Calibration & Target
    LabeledKnob knbCalAmount;
    juce::Label lblTargetCurve { {}, "Target" };
    juce::ComboBox cmbTargetPreset;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attTargetPreset;
    LabeledKnob knbTilt;
    LabeledKnob knbBass;
    LabeledKnob knbTreble;

    // Bottom Dock: Translation & Crossfeed
    juce::TextButton btnTransOn { "Translation" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attTransOn;
    juce::ComboBox cmbTransPreset;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attTransPreset;
    juce::TextButton btnTransBrowse { "Pick Device..." };
    LabeledKnob knbCrossfeed;
    std::array<juce::TextButton, 4> slotButtons {
        juce::TextButton("A"), juce::TextButton("B"), juce::TextButton("C"), juce::TextButton("D")
    };

    // Bottom Dock: Monitor & Metering
    juce::TextButton btnMono { "MONO" };
    juce::TextButton btnMid { "MID" };
    juce::TextButton btnSide { "SIDE" };
    juce::TextButton btnSwap { "SWAP" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attSwap;
    juce::TextButton btnDim { "DIM" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attDim;
    LabeledKnob knbTrim;

    juce::Rectangle<int> dockCalBounds;
    juce::Rectangle<int> dockTransBounds;
    juce::Rectangle<int> dockMonBounds;
    juce::Rectangle<int> meterBounds;

    float displayPeakL = 0.0f;
    float displayPeakR = 0.0f;
    float displayRmsL = 0.0f;
    float displayRmsR = 0.0f;
    bool dragOverlayActive = false;

    // Modals
    ProfileBrowser profileBrowser;
    MeasurementWizard measurementWizard;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenRefAudioProcessorEditor)
};

} // namespace openref
