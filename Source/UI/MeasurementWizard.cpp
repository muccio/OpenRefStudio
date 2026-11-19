#include "MeasurementWizard.h"

#include <algorithm>
#include <cmath>

namespace openref
{

MeasurementWizard::MeasurementWizard(OpenRefAudioProcessor& proc)
    : processor(proc)
{
    setWantsKeyboardFocus(true);

    titleLabel.setText("Integrated Acoustic Room Measurement (Farina Log Sweep)", juce::dontSendNotification);
    titleLabel.setFont(juce::Font(juce::FontOptions(17.0f, juce::Font::bold)));
    titleLabel.setColour(juce::Label::textColourId, juce::Colour(0xfff1f5f9));
    addAndMakeVisible(titleLabel);

    btnClose.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff272e3a));
    btnClose.onClick = [this]() { closeWizard(); };
    addAndMakeVisible(btnClose);

    auto styleLabel = [this](juce::Label& l)
    {
        l.setFont(juce::Font(juce::FontOptions(12.5f)));
        l.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8));
        addAndMakeVisible(l);
    };

    styleLabel(lblMicInput);
    cmbMicInput.addItem("Sidechain Input (DAW)", 1);
    cmbMicInput.addItem("Main Input L (Standalone/Ch1)", 2);
    cmbMicInput.addItem("Main Input R (Ch2)", 3);
    cmbMicInput.setSelectedId(processor.hasSidechainBusActive() ? 1 : 2, juce::dontSendNotification);
    cmbMicInput.onChange = [this]()
    {
        const int id = cmbMicInput.getSelectedId();
        processor.setMicInputSource(id == 1 ? OpenRefAudioProcessor::MicInputSource::Sidechain
                                            : (id == 3 ? OpenRefAudioProcessor::MicInputSource::MainRight
                                                       : OpenRefAudioProcessor::MicInputSource::MainLeft));
    };
    addAndMakeVisible(cmbMicInput);

    styleLabel(lblMicPreset);
    cmbMicPreset.addItem("Calibrated Mic (.cal/.txt)", 1);
    cmbMicPreset.addItem("Shure SM58 (On-Axis 50cm+)", 2);
    cmbMicPreset.addItem("Built-in Laptop / MEMS Mic", 3);
    cmbMicPreset.addItem("Generic Dynamic / Condenser", 4);
    cmbMicPreset.setSelectedId(4, juce::dontSendNotification);
    cmbMicPreset.onChange = [this]() { updateMicPreset(); };
    addAndMakeVisible(cmbMicPreset);

    btnLoadCal.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff253041));
    btnLoadCal.onClick = [this]()
    {
        fileChooser = std::make_unique<juce::FileChooser>(
            "Load Microphone Calibration File (.cal / .txt)",
            juce::File(), "*.cal;*.txt");
        juce::Component::SafePointer<MeasurementWizard> safeThis(this);
        fileChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                 [safeThis](const juce::FileChooser& fc)
                                 {
                                     if (safeThis == nullptr)
                                         return;
                                     const auto file = fc.getResult();
                                     if (file.existsAsFile())
                                         safeThis->loadCalFile(file);
                                 });
    };
    addAndMakeVisible(btnLoadCal);

    styleLabel(lblBounds);
    auto styleEdit = [this](juce::TextEditor& ed, const juce::String& initText)
    {
        ed.setFont(juce::Font(juce::FontOptions(13.0f)));
        ed.setText(initText, juce::dontSendNotification);
        ed.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff12151a));
        ed.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff2d3645));
        ed.setColour(juce::TextEditor::textColourId, juce::Colour(0xfff1f5f9));
        addAndMakeVisible(ed);
    };
    styleEdit(edFMin, "60");
    styleEdit(edFMax, "15000");

    styleLabel(lblRouting);
    cmbRouting.addItem("L + R Mono", 1);
    cmbRouting.addItem("Left Speaker", 2);
    cmbRouting.addItem("Right Speaker", 3);
    cmbRouting.addItem("Dual-Mono (L then R)", 4);
    cmbRouting.setSelectedId(1, juce::dontSendNotification);
    cmbRouting.onChange = [this]()
    {
        measuringRightChannelNext = false;
        takesLeft.clear();
        takesRight.clear();
        repaint();
    };
    addAndMakeVisible(cmbRouting);

    styleLabel(lblDuration);
    cmbDuration.addItem("2.0 s", 1);
    cmbDuration.addItem("3.0 s", 2);
    cmbDuration.addItem("4.0 s", 3);
    cmbDuration.addItem("5.0 s", 4);
    cmbDuration.setSelectedId(2, juce::dontSendNotification);
    addAndMakeVisible(cmbDuration);

    styleLabel(lblLevel);
    sldLevel.setSliderStyle(juce::Slider::LinearHorizontal);
    sldLevel.setRange(-36.0, -6.0, 0.5);
    sldLevel.setValue(-18.0, juce::dontSendNotification);
    sldLevel.setTextBoxStyle(juce::Slider::TextBoxRight, false, 54, 22);
    sldLevel.setTextValueSuffix(" dB");
    addAndMakeVisible(sldLevel);

    styleLabel(lblTarget);
    cmbTarget.addItem("Flat (0 dB)", 1);
    cmbTarget.addItem("Room Tilt (-0.8 dB/oct)", 2);
    cmbTarget.setSelectedId(1, juce::dontSendNotification);
    addAndMakeVisible(cmbTarget);

    styleLabel(lblSmoothing);
    cmbSmoothing.addItem("Psychoacoustic", 1);
    cmbSmoothing.addItem("1/6 Octave", 2);
    cmbSmoothing.setSelectedId(1, juce::dontSendNotification);
    addAndMakeVisible(cmbSmoothing);

    styleLabel(lblTakes);
    for (int i = 1; i <= 5; ++i)
        cmbTakes.addItem(juce::String(i) + (i == 1 ? " take" : " takes"), i);
    cmbTakes.setSelectedId(3, juce::dontSendNotification);
    cmbTakes.onChange = [this]()
    {
        targetTakesPerChannel = cmbTakes.getSelectedId();
    };
    addAndMakeVisible(cmbTakes);

    btnLevelCheck.setClickingTogglesState(true);
    btnLevelCheck.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff253041));
    btnLevelCheck.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff0284c7));
    btnLevelCheck.onClick = [this]()
    {
        if (btnLevelCheck.getToggleState())
        {
            processor.getRoomMeasurer().startMonitoring();
            statusLabel.setText("Monitoring mic input (Feedback Guard ON: output muted).", juce::dontSendNotification);
        }
        else
        {
            processor.getRoomMeasurer().stopMonitoring();
            statusLabel.setText("Input monitoring stopped.", juce::dontSendNotification);
        }
    };
    addAndMakeVisible(btnLevelCheck);

    btnCaptureTake.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0284c7));
    btnCaptureTake.onClick = [this]() { startNextTake(); };
    addAndMakeVisible(btnCaptureTake);

    btnResetTakes.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff333c4b));
    btnResetTakes.onClick = [this]()
    {
        processor.getRoomMeasurer().cancelCapture();
        sweepInFlight = false;
        takesLeft.clear();
        takesRight.clear();
        resultLeft = {};
        resultRight = {};
        measuringRightChannelNext = false;
        btnLevelCheck.setToggleState(false, juce::dontSendNotification);
        statusLabel.setText("Cleared measurement takes. Ready to capture.", juce::dontSendNotification);
        repaint();
    };
    addAndMakeVisible(btnResetTakes);

    btnAnalyze.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff059669));
    btnAnalyze.onClick = [this]() { runAnalysis(); };
    addAndMakeVisible(btnAnalyze);

    styleLabel(lblProfileName);
    styleEdit(edProfileName, "Studio Room Calibration");

    btnSaveAndLoad.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0d9488));
    btnSaveAndLoad.onClick = [this]() { saveAndApplyProfile(); };
    addAndMakeVisible(btnSaveAndLoad);

    statusLabel.setFont(juce::Font(juce::FontOptions(12.5f)));
    statusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcbd5e1));
    statusLabel.setText("Step 1: Verify mic input & level, then capture 1-5 takes around sweet spot.", juce::dontSendNotification);
    addAndMakeVisible(statusLabel);

    updateMicPreset();
}

MeasurementWizard::~MeasurementWizard()
{
    stopTimer();
    processor.getRoomMeasurer().cancelCapture();
}

void MeasurementWizard::openWizard()
{
    cmbMicInput.setSelectedId(processor.hasSidechainBusActive() ? 1 : 2, juce::dontSendNotification);
    const int id = cmbMicInput.getSelectedId();
    processor.setMicInputSource(id == 1 ? OpenRefAudioProcessor::MicInputSource::Sidechain
                                        : OpenRefAudioProcessor::MicInputSource::MainLeft);

    setVisible(true);
    toFront(true);
    startTimerHz(30);
}

void MeasurementWizard::closeWizard()
{
    stopTimer();
    sweepInFlight = false;
    btnLevelCheck.setToggleState(false, juce::dontSendNotification);
    processor.getRoomMeasurer().cancelCapture();
    setVisible(false);
}

void MeasurementWizard::updateMicPreset()
{
    const int id = cmbMicPreset.getSelectedId();
    const auto preset = id == 1 ? MicPresetType::CalibratedFile
                                : (id == 2 ? MicPresetType::ShureSM58
                                           : (id == 3 ? MicPresetType::LaptopMEMS
                                                      : MicPresetType::GenericMic));
    activeMicProfile = getBuiltInMicProfile(preset);
    edFMin.setText(juce::String(activeMicProfile.defaultFMinHz, 0), juce::dontSendNotification);
    edFMax.setText(juce::String(activeMicProfile.defaultFMaxHz, 0), juce::dontSendNotification);
}

void MeasurementWizard::loadCalFile(const juce::File& file)
{
    activeMicProfile = parseCalFile(file.loadFileAsString(), file.getFileNameWithoutExtension());
    cmbMicPreset.setSelectedId(1, juce::dontSendNotification);
    edFMin.setText(juce::String(activeMicProfile.defaultFMinHz, 0), juce::dontSendNotification);
    edFMax.setText(juce::String(activeMicProfile.defaultFMaxHz, 0), juce::dontSendNotification);
    statusLabel.setText("Loaded mic calibration file: " + file.getFileName()
                            + " (" + juce::String(activeMicProfile.responseDb.size()) + " pts)",
                        juce::dontSendNotification);
}

RoomMeasurer::SweepConfig MeasurementWizard::buildSweepConfig(RoomMeasurer::OutputRouting routing) const
{
    RoomMeasurer::SweepConfig cfg;
    cfg.sampleRate = processor.getCurrentSampleRate();
    cfg.startFreqHz = 20.0;
    cfg.endFreqHz = 20000.0;
    cfg.durationSec = 1.0 + static_cast<double>(cmbDuration.getSelectedId()); // 2..5 s
    cfg.levelDbFS = sldLevel.getValue();
    cfg.tailSec = 0.35;
    cfg.routing = routing;
    return cfg;
}

RoomMeasurer::CorrectionConfig MeasurementWizard::buildCorrectionConfig() const
{
    RoomMeasurer::CorrectionConfig cfg;
    cfg.micProfile = activeMicProfile;
    cfg.fMinHz = std::clamp(edFMin.getText().getDoubleValue(), 20.0, 18000.0);
    cfg.fMaxHz = std::clamp(edFMax.getText().getDoubleValue(), cfg.fMinHz * 1.2, 20000.0);
    cfg.maxCutDb = -12.0;
    cfg.maxBoostDb = 6.0;
    cfg.targetMode = cmbTarget.getSelectedId() == 2
                         ? RoomMeasurer::TargetCurveMode::RoomTilt
                         : RoomMeasurer::TargetCurveMode::Flat;
    cfg.smoothingMode = cmbSmoothing.getSelectedId() == 2
                            ? RoomMeasurer::SmoothingMode::SixthOctave
                            : RoomMeasurer::SmoothingMode::Psychoacoustic;
    cfg.numPeqBands = 10;
    return cfg;
}

void MeasurementWizard::startNextTake()
{
    if (sweepInFlight)
        return;

    const int rId = cmbRouting.getSelectedId();
    auto routing = RoomMeasurer::OutputRouting::MonoBoth;
    if (rId == 2)
        routing = RoomMeasurer::OutputRouting::Left;
    else if (rId == 3)
        routing = RoomMeasurer::OutputRouting::Right;
    else if (rId == 4)
        routing = measuringRightChannelNext ? RoomMeasurer::OutputRouting::Right
                                            : RoomMeasurer::OutputRouting::Left;

    const auto cfg = buildSweepConfig(routing);
    btnLevelCheck.setToggleState(false, juce::dontSendNotification);
    if (processor.getRoomMeasurer().startSweepCapture(cfg))
    {
        sweepInFlight = true;
        const auto chTag = (rId == 4) ? (measuringRightChannelNext ? " (Right)" : " (Left)") : "";
        statusLabel.setText(juce::String("Capturing sweep") + chTag + "...", juce::dontSendNotification);
    }
}

void MeasurementWizard::timerCallback()
{
    auto& meas = processor.getRoomMeasurer();
    if (sweepInFlight && meas.getState() == RoomMeasurer::CaptureState::CaptureReady)
    {
        sweepInFlight = false;
        auto buf = meas.retrieveCapturedBuffer();
        const double snr = meas.getLastEstimatedSnrDb();
        const bool clipped = meas.didMicClip();

        if (!buf.empty())
        {
            const bool dualMode = (cmbRouting.getSelectedId() == 4);
            if (dualMode && measuringRightChannelNext)
                takesRight.push_back(std::move(buf));
            else
                takesLeft.push_back(std::move(buf));

            if (dualMode && !measuringRightChannelNext &&
                static_cast<int>(takesLeft.size()) >= targetTakesPerChannel)
            {
                measuringRightChannelNext = true;
                statusLabel.setText("Left channel takes complete (" + juce::String(takesLeft.size())
                                        + "). Move to Right channel and capture!",
                                    juce::dontSendNotification);
            }
            else
            {
                juce::String msg = "Take captured | SNR: " + juce::String(snr, 1) + " dB";
                if (clipped)
                    msg << " [CLIP DETECTED - lower mic gain!]";
                else if (snr < 18.0)
                    msg << " [LOW SNR - raise sweep level slightly]";
                statusLabel.setText(msg, juce::dontSendNotification);
            }

            if ((cmbRouting.getSelectedId() != 4 && !takesLeft.empty()) ||
                (!takesLeft.empty() && !takesRight.empty()))
            {
                runAnalysis();
            }
        }
    }

    repaint();
}

void MeasurementWizard::runAnalysis()
{
    if (takesLeft.empty())
    {
        statusLabel.setText("Capture at least 1 sweep take first.", juce::dontSendNotification);
        return;
    }

    const auto corrCfg = buildCorrectionConfig();
    const int rId = cmbRouting.getSelectedId();
    const auto leftRouting = rId == 3 ? RoomMeasurer::OutputRouting::Right
                                      : (rId == 2 || rId == 4 ? RoomMeasurer::OutputRouting::Left
                                                              : RoomMeasurer::OutputRouting::MonoBoth);
    resultLeft = RoomMeasurer::analyzeTakes(takesLeft, buildSweepConfig(leftRouting), corrCfg);

    if (rId == 4 && !takesRight.empty())
        resultRight = RoomMeasurer::analyzeTakes(takesRight, buildSweepConfig(RoomMeasurer::OutputRouting::Right), corrCfg);
    else
        resultRight = {};

    if (resultLeft.ok)
    {
        statusLabel.setText("Analysis ready: fitted " + juce::String(resultLeft.fittedBands.size())
                                + " Auto-PEQ bands (" + juce::String(takesLeft.size()) + " L / "
                                + juce::String(takesRight.size()) + " R takes).",
                            juce::dontSendNotification);
    }
    else
    {
        statusLabel.setText("Analysis error: " + resultLeft.error, juce::dontSendNotification);
    }

    repaint();
}

void MeasurementWizard::saveAndApplyProfile()
{
    if (!resultLeft.ok)
        runAnalysis();

    if (!resultLeft.ok)
        return;

    const auto corrCfg = buildCorrectionConfig();
    const auto* rPtr = resultRight.ok ? &resultRight : nullptr;
    auto prof = RoomMeasurer::buildProfileFromAnalysis(resultLeft, rPtr, edProfileName.getText(), corrCfg);

    processor.getRepoManager().saveLocalProfile(prof);
    processor.setCalibrationProfile(prof);
    closeWizard();
}

bool MeasurementWizard::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        closeWizard();
        return true;
    }
    return false;
}

bool MeasurementWizard::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& f : files)
    {
        const auto lower = f.toLowerCase();
        if (lower.endsWith(".cal") || lower.endsWith(".txt"))
            return true;
    }
    return false;
}

void MeasurementWizard::filesDropped(const juce::StringArray& files, int, int)
{
    if (!files.isEmpty())
        loadCalFile(juce::File(files[0]));
}

void MeasurementWizard::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xd90b0d11));

    const auto card = getLocalBounds().reduced(40, 28).toFloat();
    g.setColour(juce::Colour(0xff181c23));
    g.fillRoundedRectangle(card, 10.0f);
    g.setColour(juce::Colour(0xff2c3442));
    g.drawRoundedRectangle(card, 10.0f, 1.0f);

    // Feedback guard badge
    const auto guardBanner = juce::Rectangle<float>(card.getX() + 18.0f, card.getY() + 48.0f, card.getWidth() - 36.0f, 24.0f);
    g.setColour(juce::Colour(0x2210b981));
    g.fillRoundedRectangle(guardBanner, 5.0f);
    g.setColour(juce::Colour(0xff10b981));
    g.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
    g.drawText("FEEDBACK GUARD ACTIVE: Live microphone pass-through is muted during monitoring & sweeps.",
               guardBanner.toNearestInt(), juce::Justification::centred);

    // Live Mic Level Meter + Progress
    if (!meterBounds.isEmpty())
    {
        const auto mb = meterBounds.toFloat();
        g.setColour(juce::Colour(0xff101318));
        g.fillRoundedRectangle(mb, 4.0f);
        g.setColour(juce::Colour(0xff2a3240));
        g.drawRoundedRectangle(mb, 4.0f, 1.0f);

        const float db = processor.getRoomMeasurer().getLiveMicLevelDb();
        const float norm = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
        const bool clip = processor.getRoomMeasurer().didMicClip();
        const float prog = processor.getRoomMeasurer().getProgress01();

        if (norm > 0.0f)
        {
            g.setColour(clip ? juce::Colour(0xffef4444) : (norm > 0.85f ? juce::Colour(0xfff59e0b) : juce::Colour(0xff10b981)));
            g.fillRoundedRectangle(mb.reduced(2.0f).withWidth((mb.getWidth() - 4.0f) * norm), 3.0f);
        }

        if (sweepInFlight && prog > 0.0f)
        {
            g.setColour(juce::Colour(0x5538bdf8));
            g.fillRoundedRectangle(mb.reduced(2.0f).withWidth((mb.getWidth() - 4.0f) * prog), 3.0f);
        }

        g.setColour(juce::Colour(0xffe2e8f0));
        g.setFont(juce::Font(juce::FontOptions(11.5f)));
        const auto meterTxt = "Mic: " + juce::String(db, 1) + " dBFS"
                              + (clip ? " [CLIP]" : "")
                              + "   |   Takes L:" + juce::String(takesLeft.size())
                              + " R:" + juce::String(takesRight.size())
                              + " (Target " + juce::String(targetTakesPerChannel) + ")";
        g.drawText(meterTxt, meterBounds, juce::Justification::centred);
    }

    // Embedded Response Preview Plot
    if (!previewPlotBounds.isEmpty())
    {
        const auto pb = previewPlotBounds.toFloat();
        g.setColour(juce::Colour(0xff0f1216));
        g.fillRoundedRectangle(pb, 6.0f);
        g.setColour(juce::Colour(0xff252b36));
        g.drawRoundedRectangle(pb, 6.0f, 1.0f);

        const auto inner = pb.reduced(12.0f, 10.0f);
        auto freqToX = [&](double f) -> float
        {
            const double norm = std::log10(std::clamp(f, 20.0, 20000.0) / 20.0) / 3.0;
            return inner.getX() + static_cast<float>(norm) * inner.getWidth();
        };
        auto dbToY = [&](double db) -> float
        {
            const double norm = (18.0 - std::clamp(db, -18.0, 18.0)) / 36.0;
            return inner.getY() + static_cast<float>(norm) * inner.getHeight();
        };

        g.setColour(juce::Colour(0xff2a3240));
        g.drawHorizontalLine(static_cast<int>(dbToY(0.0)), inner.getX(), inner.getRight());
        for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
            g.drawVerticalLine(static_cast<int>(freqToX(f)), inner.getY(), inner.getBottom());

        auto drawCurve = [&](const std::vector<FreqPoint>& pts, juce::Colour col, float w)
        {
            if (pts.size() < 2)
                return;
            juce::Path path;
            for (size_t i = 0; i < pts.size(); ++i)
            {
                const float x = freqToX(pts[i].freqHz);
                const float y = dbToY(pts[i].db);
                if (i == 0) path.startNewSubPath(x, y);
                else path.lineTo(x, y);
            }
            g.setColour(col);
            g.strokePath(path, juce::PathStrokeType(w));
        };

        if (resultLeft.ok)
        {
            drawCurve(resultLeft.smoothedDb, juce::Colour(0xff94a3b8), 1.5f);
            drawCurve(resultLeft.targetCurveDb, juce::Colour(0xff10b981), 1.2f);
            drawCurve(resultLeft.correctionDb, juce::Colour(0xff38bdf8), 2.0f);

            // Overlay Auto-PEQ fitted cascade response
            BiquadCascade casc;
            casc.setBands(resultLeft.fittedBands, processor.getCurrentSampleRate(), 1.0, 0.0);
            std::vector<FreqPoint> peqPts;
            for (const auto& pt : resultLeft.correctionDb)
                peqPts.push_back({ pt.freqHz, casc.magnitudeDbAt(pt.freqHz, processor.getCurrentSampleRate()), 0.0 });
            drawCurve(peqPts, juce::Colour(0xfff59e0b), 1.6f);

            g.setFont(juce::Font(juce::FontOptions(11.0f)));
            g.setColour(juce::Colour(0xff94a3b8));
            g.drawText("Grey: Measured   Green: Target   Cyan: Correction   Amber: Fitted 10-Band PEQ",
                       inner.toNearestInt().removeFromTop(16), juce::Justification::centredLeft);
        }
        else
        {
            g.setFont(juce::Font(juce::FontOptions(13.0f)));
            g.setColour(juce::Colour(0xff64748b));
            g.drawText("Room response preview will appear here after capturing a sweep.",
                       inner.toNearestInt(), juce::Justification::centred);
        }
    }
}

void MeasurementWizard::resized()
{
    auto card = getLocalBounds().reduced(58, 40);

    auto header = card.removeFromTop(30);
    btnClose.setBounds(header.removeFromRight(74));
    titleLabel.setBounds(header);

    card.removeFromTop(36); // space for feedback guard banner

    auto row1 = card.removeFromTop(26);
    lblMicInput.setBounds(row1.removeFromLeft(68));
    cmbMicInput.setBounds(row1.removeFromLeft(185));
    row1.removeFromLeft(10);
    lblMicPreset.setBounds(row1.removeFromLeft(74));
    cmbMicPreset.setBounds(row1.removeFromLeft(195));
    row1.removeFromLeft(6);
    btnLoadCal.setBounds(row1.removeFromLeft(88));
    row1.removeFromLeft(10);
    lblBounds.setBounds(row1.removeFromLeft(84));
    edFMin.setBounds(row1.removeFromLeft(56));
    row1.removeFromLeft(6);
    edFMax.setBounds(row1.removeFromLeft(64));

    card.removeFromTop(10);

    auto row2 = card.removeFromTop(26);
    lblRouting.setBounds(row2.removeFromLeft(64));
    cmbRouting.setBounds(row2.removeFromLeft(148));
    row2.removeFromLeft(8);
    lblDuration.setBounds(row2.removeFromLeft(50));
    cmbDuration.setBounds(row2.removeFromLeft(72));
    row2.removeFromLeft(8);
    lblLevel.setBounds(row2.removeFromLeft(84));
    sldLevel.setBounds(row2.removeFromLeft(140));
    row2.removeFromLeft(8);
    lblTarget.setBounds(row2.removeFromLeft(48));
    cmbTarget.setBounds(row2.removeFromLeft(142));
    row2.removeFromLeft(8);
    lblSmoothing.setBounds(row2.removeFromLeft(54));
    cmbSmoothing.setBounds(row2);

    card.removeFromTop(10);

    auto row3 = card.removeFromTop(28);
    lblTakes.setBounds(row3.removeFromLeft(46));
    cmbTakes.setBounds(row3.removeFromLeft(90));
    row3.removeFromLeft(8);
    btnLevelCheck.setBounds(row3.removeFromLeft(112));
    row3.removeFromLeft(6);
    btnCaptureTake.setBounds(row3.removeFromLeft(116));
    row3.removeFromLeft(6);
    btnResetTakes.setBounds(row3.removeFromLeft(64));
    row3.removeFromLeft(6);
    btnAnalyze.setBounds(row3.removeFromLeft(130));
    row3.removeFromLeft(10);
    meterBounds = row3;

    card.removeFromTop(10);

    auto footer = card.removeFromBottom(28);
    btnSaveAndLoad.setBounds(footer.removeFromRight(176));
    footer.removeFromRight(10);
    edProfileName.setBounds(footer.removeFromRight(200));
    footer.removeFromRight(6);
    lblProfileName.setBounds(footer.removeFromRight(84));
    statusLabel.setBounds(footer);

    card.removeFromBottom(8);
    previewPlotBounds = card;
}

} // namespace openref
