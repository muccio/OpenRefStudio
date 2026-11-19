#pragma once

#include "../DSP/DualStageEngine.h"

#include <juce_dsp/juce_dsp.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <vector>

namespace openref
{

class ResponseGraph final : public juce::Component,
                            private juce::Timer
{
public:
    explicit ResponseGraph(DualStageEngine& engineRef);
    ~ResponseGraph() override;

    void setSampleRate(double sr) noexcept { sampleRate = sr > 0.0 ? sr : 48000.0; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseExit(const juce::MouseEvent& event) override;

private:
    static constexpr int kFftOrder = 12;
    static constexpr int kFftSize = 1 << kFftOrder; // 4096

    void timerCallback() override;
    void updateSpectrum(bool isPre);

    float freqToX(double freqHz, juce::Rectangle<float> plotArea) const noexcept;
    double xToFreq(float x, juce::Rectangle<float> plotArea) const noexcept;
    float dbToY(double db, juce::Rectangle<float> plotArea) const noexcept;
    double yToDb(float y, juce::Rectangle<float> plotArea) const noexcept;

    juce::Rectangle<float> getPlotArea() const noexcept;

    DualStageEngine& engine;
    double sampleRate = 48000.0;

    DisplayCurvesSnapshot snapshot;

    juce::TextButton btnRaw { "RAW" };
    juce::TextButton btnCal { "CAL" };
    juce::TextButton btnTrans { "TRANS" };
    juce::TextButton btnNet { "NET" };
    juce::TextButton btnPreFft { "PRE FFT" };
    juce::TextButton btnPostFft { "POST FFT" };

    juce::dsp::FFT fft { kFftOrder };
    std::array<float, kFftSize> hannWindow {};
    std::array<float, kFftSize> preRing {};
    std::array<float, kFftSize> postRing {};
    int preWritePos = 0;
    int postWritePos = 0;
    std::array<float, kFftSize * 2> fftScratch {};
    std::array<float, kFftSize / 2 + 1> preMagDb {};
    std::array<float, kFftSize / 2 + 1> postMagDb {};
    std::array<float, 1024> fifoPopTemp {};

    bool mouseInside = false;
    juce::Point<float> mousePos;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ResponseGraph)
};

} // namespace openref
