#include "PluginEditor.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace openref
{

namespace
{
const juce::Colour kBgRoot        = juce::Colour(0xff121417);
const juce::Colour kCardBg        = juce::Colour(0xff181c22);
const juce::Colour kCardBorder    = juce::Colour(0xff262c36);
const juce::Colour kAccentCyan    = juce::Colour(0xff38bdf8);
const juce::Colour kAccentAmber   = juce::Colour(0xfff59e0b);
const juce::Colour kAccentEmerald = juce::Colour(0xff10b981);
const juce::Colour kTextPrimary   = juce::Colour(0xfff1f5f9);
const juce::Colour kTextMuted     = juce::Colour(0xff94a3b8);
} // namespace

OpenRefLookAndFeel::OpenRefLookAndFeel()
{
    setColour(juce::ResizableWindow::backgroundColourId, kBgRoot);
    setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff111419));
    setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff2c3442));
    setColour(juce::ComboBox::textColourId, kTextPrimary);
    setColour(juce::ComboBox::arrowColourId, kTextMuted);
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xff171b22));
    setColour(juce::PopupMenu::textColourId, kTextPrimary);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xff253346));
    setColour(juce::Slider::textBoxTextColourId, kTextPrimary);
    setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xff111419));
    setColour(juce::Slider::textBoxOutlineColourId, juce::Colour(0xff28303d));
}

void OpenRefLookAndFeel::drawRotarySlider(juce::Graphics& g,
                                          int x, int y, int width, int height,
                                          float sliderPosProportional,
                                          float rotaryStartAngle,
                                          float rotaryEndAngle,
                                          juce::Slider& slider)
{
    const float radius = static_cast<float>(juce::jmin(width, height)) * 0.42f;
    const float cx = static_cast<float>(x) + static_cast<float>(width) * 0.5f;
    const float cy = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
    const float angle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);

    // Track arc
    juce::Path track;
    track.addCentredArc(cx, cy, radius, radius, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour(juce::Colour(0xff2a3240));
    g.strokePath(track, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Value arc
    const auto accent = slider.findColour(juce::Slider::rotarySliderFillColourId);
    const auto arcCol = accent.isTransparent() ? kAccentCyan : accent;

    const double minVal = slider.getMinimum();
    const double maxVal = slider.getMaximum();
    const bool isBipolar = (minVal < 0.0 && maxVal > 0.0);

    float startFillAngle = rotaryStartAngle;
    if (isBipolar)
    {
        const float zeroProp = static_cast<float>(-minVal / (maxVal - minVal));
        startFillAngle = rotaryStartAngle + zeroProp * (rotaryEndAngle - rotaryStartAngle);
    }

    if (std::abs(angle - startFillAngle) > 0.01f)
    {
        juce::Path valArc;
        valArc.addCentredArc(cx, cy, radius, radius, 0.0f,
                             std::min(startFillAngle, angle), std::max(startFillAngle, angle), true);
        g.setColour(arcCol);
        g.strokePath(valArc, juce::PathStrokeType(3.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Inner dial body
    const float bodyR = radius * 0.72f;
    g.setColour(juce::Colour(0xff1e242e));
    g.fillEllipse(cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f);
    g.setColour(juce::Colour(0xff343e4e));
    g.drawEllipse(cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f, 1.0f);

    // Pointer tick
    juce::Path pointer;
    const float pLen = bodyR * 0.78f;
    pointer.addRoundedRectangle(-1.4f, -pLen, 2.8f, pLen * 0.55f, 1.2f);
    pointer.applyTransform(juce::AffineTransform::rotation(angle).translated(cx, cy));
    g.setColour(kTextPrimary);
    g.fillPath(pointer);
}

void OpenRefLookAndFeel::drawButtonBackground(juce::Graphics& g,
                                              juce::Button& button,
                                              const juce::Colour& backgroundColour,
                                              bool shouldDrawButtonAsHighlighted,
                                              bool shouldDrawButtonAsDown)
{
    auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
    auto col = backgroundColour;
    if (shouldDrawButtonAsDown)
        col = col.brighter(0.18f);
    else if (shouldDrawButtonAsHighlighted)
        col = col.brighter(0.10f);

    g.setColour(col);
    g.fillRoundedRectangle(bounds, 5.0f);

    g.setColour(button.getToggleState() ? kAccentCyan.withAlpha(0.55f) : juce::Colour(0xff2d3543));
    g.drawRoundedRectangle(bounds, 5.0f, 1.0f);
}

juce::Font OpenRefLookAndFeel::getTextButtonFont(juce::TextButton&, int buttonHeight)
{
    return juce::Font(juce::FontOptions(std::clamp(static_cast<float>(buttonHeight) * 0.46f, 11.0f, 13.5f)));
}

juce::Font OpenRefLookAndFeel::getComboBoxFont(juce::ComboBox&)
{
    return juce::Font(juce::FontOptions(12.5f));
}

juce::Font OpenRefLookAndFeel::getLabelFont(juce::Label&)
{
    return juce::Font(juce::FontOptions(12.0f));
}

OpenRefAudioProcessorEditor::OpenRefAudioProcessorEditor(OpenRefAudioProcessor& p)
    : AudioProcessorEditor(&p),
      audioProcessor(p),
      responseGraph(p.getEngine()),
      profileBrowser(p.getRepoManager(),
                     [this](const ProfileData& prof, ProfileBrowser::TargetDestination dest)
                     {
                         if (dest == ProfileBrowser::TargetDestination::Calibration)
                         {
                             audioProcessor.setCalibrationProfile(prof);
                         }
                         else
                         {
                             const auto inverted = makeInvertedDeviceProfile(prof);
                             audioProcessor.setCustomTranslationProfile(inverted);
                         }
                         refreshActiveProfileText();
                     }),
      measurementWizard(p)
{
    setLookAndFeel(&lookAndFeel);
    setResizable(true, true);
    setResizeLimits(920, 560, 2200, 1400);
    setSize(1080, 660);

    // Top bar
    brandLabel.setText("OPENREF STUDIO", juce::dontSendNotification);
    brandLabel.setFont(juce::Font(juce::FontOptions(14.5f, juce::Font::bold)));
    brandLabel.setColour(juce::Label::textColourId, kAccentCyan);
    addAndMakeVisible(brandLabel);

    activeProfileLabel.setFont(juce::Font(juce::FontOptions(13.0f, juce::Font::bold)));
    activeProfileLabel.setColour(juce::Label::textColourId, kTextPrimary);
    activeProfileLabel.setColour(juce::Label::backgroundColourId, juce::Colour(0xff101318));
    activeProfileLabel.setColour(juce::Label::outlineColourId, juce::Colour(0xff2b3340));
    activeProfileLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(activeProfileLabel);

    btnClearProfile.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1e242e));
    btnClearProfile.setTooltip("Clear active calibration profile");
    btnClearProfile.onClick = [this]()
    {
        audioProcessor.clearCalibrationProfile();
        refreshActiveProfileText();
    };
    addAndMakeVisible(btnClearProfile);

    btnBrowse.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1f2d42));
    btnBrowse.onClick = [this]()
    {
        profileBrowser.openWithDestination(ProfileBrowser::TargetDestination::Calibration);
    };
    addAndMakeVisible(btnBrowse);

    btnMeasure.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff163434));
    btnMeasure.onClick = [this]() { measurementWizard.openWizard(); };
    addAndMakeVisible(btnMeasure);

    cmbPhaseMode.addItem("Zero Latency", 1);
    cmbPhaseMode.addItem("Minimum Phase", 2);
    cmbPhaseMode.addItem("Linear Phase", 3);
    addAndMakeVisible(cmbPhaseMode);
    attPhaseMode = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        audioProcessor.getAPVTS(), "phaseMode", cmbPhaseMode);

    cmbFirTaps.addItem("2048", 1);
    cmbFirTaps.addItem("4096", 2);
    cmbFirTaps.addItem("8192", 3);
    addAndMakeVisible(cmbFirTaps);
    attFirTaps = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        audioProcessor.getAPVTS(), "firTaps", cmbFirTaps);

    latencyLabel.setFont(juce::Font(juce::FontOptions(11.5f)));
    latencyLabel.setColour(juce::Label::textColourId, kTextMuted);
    latencyLabel.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(latencyLabel);

    btnSafeHeadroom.setClickingTogglesState(true);
    btnSafeHeadroom.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1c222b));
    btnSafeHeadroom.setColour(juce::TextButton::buttonOnColourId, kAccentEmerald.withAlpha(0.28f));
    btnSafeHeadroom.setColour(juce::TextButton::textColourOnId, kAccentEmerald);
    addAndMakeVisible(btnSafeHeadroom);
    attSafeHeadroom = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.getAPVTS(), "safeHeadroom", btnSafeHeadroom);

    btnBypass.setClickingTogglesState(true);
    btnBypass.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1c222b));
    btnBypass.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0x44ef4444));
    btnBypass.setColour(juce::TextButton::textColourOnId, juce::Colour(0xfff87171));
    addAndMakeVisible(btnBypass);
    attBypass = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.getAPVTS(), "bypass", btnBypass);

    // Center Graph
    addAndMakeVisible(responseGraph);

    // Bottom Dock 1: Calibration & Target
    setupKnob(knbCalAmount, "Amount", "calAmount", " %");
    knbCalAmount.slider.setColour(juce::Slider::rotarySliderFillColourId, kAccentCyan);

    lblTargetCurve.setFont(juce::Font(juce::FontOptions(11.5f)));
    lblTargetCurve.setColour(juce::Label::textColourId, kTextMuted);
    lblTargetCurve.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(lblTargetCurve);

    cmbTargetPreset.addItem("Flat", 1);
    cmbTargetPreset.addItem("Harman 2018", 2);
    cmbTargetPreset.addItem("Room Tilt -0.8", 3);
    addAndMakeVisible(cmbTargetPreset);
    attTargetPreset = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        audioProcessor.getAPVTS(), "targetPreset", cmbTargetPreset);

    setupKnob(knbTilt, "Tilt", "tilt", " dB/o");
    setupKnob(knbBass, "Bass", "bass", " dB");
    setupKnob(knbTreble, "Treble", "treble", " dB");

    // Bottom Dock 2: Translation & Crossfeed
    btnTransOn.setClickingTogglesState(true);
    btnTransOn.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1c222b));
    btnTransOn.setColour(juce::TextButton::buttonOnColourId, kAccentAmber.withAlpha(0.28f));
    btnTransOn.setColour(juce::TextButton::textColourOnId, kAccentAmber);
    addAndMakeVisible(btnTransOn);
    attTransOn = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.getAPVTS(), "transEnabled", btnTransOn);

    cmbTransPreset.addItem("Yamaha NS-10M", 1);
    cmbTransPreset.addItem("Auratone 5C Cube", 2);
    cmbTransPreset.addItem("Car Stereo (Cabin)", 3);
    cmbTransPreset.addItem("Smartphone Speaker", 4);
    cmbTransPreset.addItem("Laptop Speakers", 5);
    cmbTransPreset.addItem("Club PA System", 6);
    cmbTransPreset.addItem("Living Room TV", 7);
    cmbTransPreset.addItem("Custom Profile (Inverted)", 8);
    addAndMakeVisible(cmbTransPreset);
    attTransPreset = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        audioProcessor.getAPVTS(), "transPreset", cmbTransPreset);

    btnTransBrowse.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff2a241a));
    btnTransBrowse.setColour(juce::TextButton::textColourOffId, kAccentAmber);
    btnTransBrowse.onClick = [this]()
    {
        profileBrowser.openWithDestination(ProfileBrowser::TargetDestination::TranslationInverted);
    };
    addAndMakeVisible(btnTransBrowse);

    setupKnob(knbCrossfeed, "Crossfeed", "crossfeed", " %");
    knbCrossfeed.slider.setColour(juce::Slider::rotarySliderFillColourId, kAccentAmber);

    for (int i = 0; i < 4; ++i)
    {
        auto& sb = slotButtons[static_cast<size_t>(i)];
        sb.setClickingTogglesState(true);
        sb.setRadioGroupId(202);
        sb.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1c222b));
        sb.setColour(juce::TextButton::buttonOnColourId, kAccentCyan.withAlpha(0.30f));
        sb.setColour(juce::TextButton::textColourOnId, kAccentCyan);
        sb.onClick = [this, i]()
        {
            if (auto* param = audioProcessor.getAPVTS().getParameter("activeSlot"))
                param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(i)));
        };
        addAndMakeVisible(sb);
    }

    // Bottom Dock 3: Monitor & Metering
    auto setupMonBtn = [this](juce::TextButton& b, int modeIdx)
    {
        b.setClickingTogglesState(true);
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1c222b));
        b.setColour(juce::TextButton::buttonOnColourId, kAccentCyan.withAlpha(0.28f));
        b.setColour(juce::TextButton::textColourOnId, kAccentCyan);
        b.onClick = [this, modeIdx]()
        {
            const int cur = static_cast<int>(std::round(
                audioProcessor.getAPVTS().getRawParameterValue("monMode")->load()));
            const int next = (cur == modeIdx) ? 0 : modeIdx;
            if (auto* param = audioProcessor.getAPVTS().getParameter("monMode"))
                param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(next)));
            updateMonitorModeButtons();
        };
        addAndMakeVisible(b);
    };
    setupMonBtn(btnMono, 1);
    setupMonBtn(btnMid, 2);
    setupMonBtn(btnSide, 3);

    btnSwap.setClickingTogglesState(true);
    btnSwap.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1c222b));
    btnSwap.setColour(juce::TextButton::buttonOnColourId, kAccentAmber.withAlpha(0.28f));
    btnSwap.setColour(juce::TextButton::textColourOnId, kAccentAmber);
    addAndMakeVisible(btnSwap);
    attSwap = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.getAPVTS(), "monSwap", btnSwap);

    btnDim.setClickingTogglesState(true);
    btnDim.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1c222b));
    btnDim.setColour(juce::TextButton::buttonOnColourId, kAccentAmber.withAlpha(0.28f));
    btnDim.setColour(juce::TextButton::textColourOnId, kAccentAmber);
    addAndMakeVisible(btnDim);
    attDim = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.getAPVTS(), "monDim", btnDim);

    setupKnob(knbTrim, "Trim", "monTrim", " dB");
    knbTrim.slider.setColour(juce::Slider::rotarySliderFillColourId, kAccentEmerald);

    // Modals (initially hidden, added on top)
    addChildComponent(profileBrowser);
    addChildComponent(measurementWizard);

    refreshActiveProfileText();
    updateMonitorModeButtons();
    startTimerHz(30);
}

OpenRefAudioProcessorEditor::~OpenRefAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void OpenRefAudioProcessorEditor::setupKnob(LabeledKnob& k,
                                            const juce::String& name,
                                            const juce::String& paramId,
                                            const juce::String& suffix)
{
    k.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 68, 18);
    k.slider.setTextValueSuffix(suffix);
    addAndMakeVisible(k.slider);

    k.label.setText(name, juce::dontSendNotification);
    k.label.setFont(juce::Font(juce::FontOptions(11.5f)));
    k.label.setColour(juce::Label::textColourId, kTextMuted);
    k.label.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(k.label);

    k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        audioProcessor.getAPVTS(), paramId, k.slider);
}

void OpenRefAudioProcessorEditor::refreshActiveProfileText()
{
    const auto cal = audioProcessor.getCalibrationProfile();
    const auto calTxt = cal.isValid() ? ("  " + cal.name) : "  Flat (No Calibration Profile)";
    activeProfileLabel.setText(calTxt, juce::dontSendNotification);

    const auto customTr = audioProcessor.getCustomTranslationProfile();
    if (customTr.isValid())
        cmbTransPreset.changeItemText(8, "Custom: " + customTr.name);
    else
        cmbTransPreset.changeItemText(8, "Custom Profile (Inverted)");
}

void OpenRefAudioProcessorEditor::updateMonitorModeButtons()
{
    const int mode = static_cast<int>(std::round(
        audioProcessor.getAPVTS().getRawParameterValue("monMode")->load()));
    btnMono.setToggleState(mode == 1, juce::dontSendNotification);
    btnMid.setToggleState(mode == 2, juce::dontSendNotification);
    btnSide.setToggleState(mode == 3, juce::dontSendNotification);
}

void OpenRefAudioProcessorEditor::timerCallback()
{
    const double sr = audioProcessor.getCurrentSampleRate();
    responseGraph.setSampleRate(sr);

    const int latSamples = audioProcessor.getEngine().getLatencySamples();
    const double latMs = sr > 0.0 ? (1000.0 * static_cast<double>(latSamples) / sr) : 0.0;
    latencyLabel.setText(juce::String(latMs, 1) + " ms", juce::dontSendNotification);

    const int phaseIdx = static_cast<int>(std::round(
        audioProcessor.getAPVTS().getRawParameterValue("phaseMode")->load()));
    cmbFirTaps.setEnabled(phaseIdx != 0);

    const double hrDb = audioProcessor.getEngine().getLastSafeHeadroomDb();
    btnSafeHeadroom.setButtonText(hrDb < -0.05
                                      ? ("Safe HR " + juce::String(hrDb, 1) + "dB")
                                      : "Safe HR");

    const int slotIdx = std::clamp(static_cast<int>(std::round(
        audioProcessor.getAPVTS().getRawParameterValue("activeSlot")->load())), 0, 3);
    for (int i = 0; i < 4; ++i)
        slotButtons[static_cast<size_t>(i)].setToggleState(i == slotIdx, juce::dontSendNotification);

    updateMonitorModeButtons();
    refreshActiveProfileText();

    const float pL = audioProcessor.getEngine().getPeakLeft();
    const float pR = audioProcessor.getEngine().getPeakRight();
    const float rL = audioProcessor.getEngine().getRmsLeft();
    const float rR = audioProcessor.getEngine().getRmsRight();

    displayPeakL = std::max(pL, displayPeakL * 0.86f);
    displayPeakR = std::max(pR, displayPeakR * 0.86f);
    displayRmsL = displayRmsL * 0.72f + rL * 0.28f;
    displayRmsR = displayRmsR * 0.72f + rR * 0.28f;

    repaint(meterBounds);
}

bool OpenRefAudioProcessorEditor::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& f : files)
    {
        const auto lower = f.toLowerCase();
        if (lower.endsWith(".txt") || lower.endsWith(".csv") ||
            lower.endsWith(".wav") || lower.endsWith(".cal") || lower.endsWith(".xml"))
            return true;
    }
    return false;
}

void OpenRefAudioProcessorEditor::fileDragEnter(const juce::StringArray&, int, int)
{
    dragOverlayActive = true;
    repaint();
}

void OpenRefAudioProcessorEditor::fileDragExit(const juce::StringArray&)
{
    dragOverlayActive = false;
    repaint();
}

void OpenRefAudioProcessorEditor::filesDropped(const juce::StringArray& files, int, int)
{
    dragOverlayActive = false;
    repaint();

    if (files.isEmpty())
        return;

    const juce::File file(files[0]);
    ProfileData prof;
    if (file.hasFileExtension(".xml"))
    {
        if (auto xml = juce::parseXML(file))
            prof = ProfileData::fromXml(*xml);
    }
    else
    {
        auto res = ProfileParser::parseFile(file);
        if (res.ok)
            prof = std::move(res.profile);
    }

    if (prof.isValid())
    {
        audioProcessor.getRepoManager().saveLocalProfile(prof);
        audioProcessor.setCalibrationProfile(prof);
        refreshActiveProfileText();
    }
}

void OpenRefAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(kBgRoot);

    auto drawCard = [&](juce::Rectangle<int> bounds, const juce::String& title, juce::Colour accent)
    {
        const auto fBounds = bounds.toFloat();
        g.setColour(kCardBg);
        g.fillRoundedRectangle(fBounds, 8.0f);
        g.setColour(kCardBorder);
        g.drawRoundedRectangle(fBounds.reduced(0.5f), 8.0f, 1.0f);

        g.setFont(juce::Font(juce::FontOptions(11.5f, juce::Font::bold)));
        g.setColour(accent);
        g.drawText(title, bounds.reduced(12, 6).removeFromTop(18), juce::Justification::centredLeft);
    };

    drawCard(dockCalBounds, "CALIBRATION & TARGET", kAccentCyan);
    drawCard(dockTransBounds, "TRANSLATION & CROSSFEED", kAccentAmber);
    drawCard(dockMonBounds, "MONITOR & METERS", kAccentEmerald);

    // Draw stereo Peak + RMS meters
    if (!meterBounds.isEmpty())
    {
        const auto mb = meterBounds.toFloat();
        g.setColour(juce::Colour(0xff0f1216));
        g.fillRoundedRectangle(mb, 5.0f);
        g.setColour(juce::Colour(0xff252c36));
        g.drawRoundedRectangle(mb, 5.0f, 1.0f);

        auto toNorm = [](float lin) -> float
        {
            const float db = 20.0f * std::log10(std::max(lin, 1.0e-5f));
            return std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
        };

        const auto inner = mb.reduced(6.0f, 6.0f).withTrimmedBottom(14.0f);
        const float barW = (inner.getWidth() - 6.0f) * 0.5f;

        auto drawBar = [&](juce::Rectangle<float> r, float rms, float peak, const juce::String& lbl)
        {
            g.setColour(juce::Colour(0xff191e26));
            g.fillRoundedRectangle(r, 2.0f);

            const float rmsN = toNorm(rms);
            const float peakN = toNorm(peak);

            const float rmsH = r.getHeight() * rmsN;
            g.setColour(peakN > 0.96f ? juce::Colour(0xffef4444)
                                      : (rmsN > 0.78f ? kAccentAmber : kAccentEmerald));
            g.fillRoundedRectangle(r.getX(), r.getBottom() - rmsH, r.getWidth(), rmsH, 2.0f);

            const float peakY = r.getBottom() - r.getHeight() * peakN;
            g.setColour(juce::Colours::white.withAlpha(0.85f));
            g.fillRect(r.getX(), peakY, r.getWidth(), 2.0f);

            g.setFont(juce::Font(juce::FontOptions(10.5f)));
            g.setColour(kTextMuted);
            g.drawText(lbl, static_cast<int>(r.getX()), static_cast<int>(r.getBottom()) + 2,
                       static_cast<int>(r.getWidth()), 12, juce::Justification::centred);
        };

        drawBar(inner.withWidth(barW), displayRmsL, displayPeakL, "L");
        drawBar(inner.withLeft(inner.getX() + barW + 6.0f).withWidth(barW), displayRmsR, displayPeakR, "R");
    }
}

void OpenRefAudioProcessorEditor::paintOverChildren(juce::Graphics& g)
{
    if (!dragOverlayActive)
        return;

    g.fillAll(juce::Colour(0x990c1118));
    g.setColour(kAccentCyan);
    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(14.0f), 10.0f, 2.5f);
    g.setFont(juce::Font(juce::FontOptions(20.0f, juce::Font::bold)));
    g.drawText("Drop .txt / .csv / .wav / .cal to Load Calibration Profile",
               getLocalBounds(), juce::Justification::centred);
}

void OpenRefAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced(12, 10);

    // Top bar (44 px)
    auto topBar = area.removeFromTop(38);
    brandLabel.setBounds(topBar.removeFromLeft(134));
    topBar.removeFromLeft(6);

    btnBypass.setBounds(topBar.removeFromRight(70));
    topBar.removeFromRight(6);
    btnSafeHeadroom.setBounds(topBar.removeFromRight(104));
    topBar.removeFromRight(6);
    latencyLabel.setBounds(topBar.removeFromRight(58));
    topBar.removeFromRight(4);
    cmbFirTaps.setBounds(topBar.removeFromRight(72));
    topBar.removeFromRight(6);
    cmbPhaseMode.setBounds(topBar.removeFromRight(126));
    topBar.removeFromRight(8);
    btnMeasure.setBounds(topBar.removeFromRight(106));
    topBar.removeFromRight(6);
    btnBrowse.setBounds(topBar.removeFromRight(128));
    topBar.removeFromRight(8);

    btnClearProfile.setBounds(topBar.removeFromRight(26));
    topBar.removeFromRight(4);
    activeProfileLabel.setBounds(topBar);

    area.removeFromTop(10);

    // Bottom Dock (184 px)
    auto dock = area.removeFromBottom(184);
    area.removeFromBottom(10);

    // Center Graph
    responseGraph.setBounds(area);

    // Divide bottom dock into 3 cards
    const int totalW = dock.getWidth();
    const int gap = 10;
    const int calW = static_cast<int>(totalW * 0.42f);
    const int transW = static_cast<int>(totalW * 0.32f);

    dockCalBounds = dock.removeFromLeft(calW);
    dock.removeFromLeft(gap);
    dockTransBounds = dock.removeFromLeft(transW);
    dock.removeFromLeft(gap);
    dockMonBounds = dock;

    // Layout Card 1: Calibration & Target
    {
        auto c = dockCalBounds.reduced(10, 8).withTrimmedTop(20);
        const int colW = c.getWidth() / 5;
        auto layoutKnob = [&](LabeledKnob& k, juce::Rectangle<int> cell)
        {
            k.label.setBounds(cell.removeFromTop(16));
            k.slider.setBounds(cell);
        };

        layoutKnob(knbCalAmount, c.removeFromLeft(colW));

        auto targetCol = c.removeFromLeft(colW).reduced(4, 0);
        lblTargetCurve.setBounds(targetCol.removeFromTop(16));
        targetCol.removeFromTop(26);
        cmbTargetPreset.setBounds(targetCol.removeFromTop(28));

        layoutKnob(knbTilt, c.removeFromLeft(colW));
        layoutKnob(knbBass, c.removeFromLeft(colW));
        layoutKnob(knbTreble, c);
    }

    // Layout Card 2: Translation & Crossfeed
    {
        auto c = dockTransBounds.reduced(10, 8).withTrimmedTop(20);
        auto rightCol = c.removeFromRight(110);

        auto topBtns = c.removeFromTop(26);
        btnTransOn.setBounds(topBtns.removeFromLeft(topBtns.getWidth() / 2 - 2));
        topBtns.removeFromLeft(4);
        btnTransBrowse.setBounds(topBtns);

        c.removeFromTop(8);
        cmbTransPreset.setBounds(c.removeFromTop(28));
        c.removeFromTop(14);

        auto slotRow = c.removeFromTop(28);
        const int sbW = (slotRow.getWidth() - 12) / 4;
        for (int i = 0; i < 4; ++i)
        {
            slotButtons[static_cast<size_t>(i)].setBounds(slotRow.removeFromLeft(sbW));
            if (i < 3)
                slotRow.removeFromLeft(4);
        }

        knbCrossfeed.label.setBounds(rightCol.removeFromTop(16));
        knbCrossfeed.slider.setBounds(rightCol);
    }

    // Layout Card 3: Monitor & Metering
    {
        auto c = dockMonBounds.reduced(10, 8).withTrimmedTop(20);
        meterBounds = c.removeFromRight(62);
        c.removeFromRight(8);

        auto trimCol = c.removeFromRight(76);
        knbTrim.label.setBounds(trimCol.removeFromTop(16));
        knbTrim.slider.setBounds(trimCol);
        c.removeFromRight(6);

        const int rowH = 26;
        auto r1 = c.removeFromTop(rowH);
        const int halfW = (r1.getWidth() - 4) / 2;
        btnMono.setBounds(r1.removeFromLeft(halfW));
        r1.removeFromLeft(4);
        btnSwap.setBounds(r1);

        c.removeFromTop(8);
        auto r2 = c.removeFromTop(rowH);
        btnMid.setBounds(r2.removeFromLeft(halfW));
        r2.removeFromLeft(4);
        btnDim.setBounds(r2);

        c.removeFromTop(8);
        auto r3 = c.removeFromTop(rowH);
        btnSide.setBounds(r3.removeFromLeft(halfW));
    }

    // Modals cover full editor
    profileBrowser.setBounds(getLocalBounds());
    measurementWizard.setBounds(getLocalBounds());
}

} // namespace openref
