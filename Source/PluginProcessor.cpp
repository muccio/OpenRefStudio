#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <array>

namespace openref
{

namespace
{
constexpr std::array<const char*, 10> kRebuildParamIds = {
    "phaseMode", "firTaps", "calAmount", "targetPreset", "tilt", "bass",
    "treble", "safeHeadroom", "transEnabled", "transPreset"
};
} // namespace

OpenRefAudioProcessor::OpenRefAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                         .withInput("Sidechain Mic", juce::AudioChannelSet::mono(), false)),
      Thread("OpenRefDSPRebuild"),
      apvts(*this, nullptr, "OpenRefState", createParameterLayout())
{
    for (const auto* id : kRebuildParamIds)
        apvts.addParameterListener(id, this);

    apvts.addParameterListener("bypass", this);
    apvts.addParameterListener("crossfeed", this);
    apvts.addParameterListener("monMode", this);
    apvts.addParameterListener("monSwap", this);
    apvts.addParameterListener("monDim", this);
    apvts.addParameterListener("monTrim", this);
    apvts.addParameterListener("activeSlot", this);

    startThread(juce::Thread::Priority::normal);
}

OpenRefAudioProcessor::~OpenRefAudioProcessor()
{
    signalThreadShouldExit();
    notify();
    stopThread(4000);
    cancelPendingUpdate();

    for (const auto* id : kRebuildParamIds)
        apvts.removeParameterListener(id, this);

    apvts.removeParameterListener("bypass", this);
    apvts.removeParameterListener("crossfeed", this);
    apvts.removeParameterListener("monMode", this);
    apvts.removeParameterListener("monSwap", this);
    apvts.removeParameterListener("monDim", this);
    apvts.removeParameterListener("monTrim", this);
    apvts.removeParameterListener("activeSlot", this);
}

juce::AudioProcessorValueTreeState::ParameterLayout OpenRefAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID("phaseMode", 1), "Phase Mode",
        juce::StringArray { "Zero Latency", "Minimum Phase", "Linear Phase" }, 0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID("firTaps", 1), "FIR Taps",
        juce::StringArray { "2048", "4096", "8192" }, 1));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("calAmount", 1), "Calibration Amount",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 100.0f));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID("targetPreset", 1), "Target Curve",
        juce::StringArray { "Flat", "Harman 2018", "Room Tilt -0.8" }, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("tilt", 1), "Tilt",
        juce::NormalisableRange<float>(-6.0f, 6.0f, 0.05f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("bass", 1), "Bass",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("treble", 1), "Treble",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID("safeHeadroom", 1), "Safe Headroom", true));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID("bypass", 1), "Bypass", false));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID("transEnabled", 1), "Translation Enabled", false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID("transPreset", 1), "Translation Target",
        juce::StringArray {
            "Yamaha NS-10M",
            "Auratone 5C Cube",
            "Car Stereo (Cabin)",
            "Smartphone Speaker",
            "Laptop Speakers",
            "Club PA System",
            "Living Room TV",
            "Custom Profile (Inverted)"
        }, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("crossfeed", 1), "Crossfeed",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID("monMode", 1), "Monitor Mode",
        juce::StringArray { "Stereo", "Mono", "Mid", "Side" }, 0));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID("monSwap", 1), "Swap L/R", false));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID("monDim", 1), "Dim", false));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("monTrim", 1), "Output Trim",
        juce::NormalisableRange<float>(-24.0f, 12.0f, 0.1f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID("activeSlot", 1), "Slot",
        juce::StringArray { "A", "B", "C", "D" }, 0));

    return { params.begin(), params.end() };
}

bool OpenRefAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    if (layouts.getMainInputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto& sc = layouts.inputBuses[1];
        if (!sc.isDisabled() && sc != juce::AudioChannelSet::mono())
            return false;
    }

    return true;
}

void OpenRefAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    preparedSampleRate.store(sampleRate, std::memory_order_relaxed);
    preparedBlockSize.store(samplesPerBlock, std::memory_order_relaxed);

    zeroMicScratch.assign(static_cast<size_t>(std::max(512, samplesPerBlock)), 0.0f);

    engine.prepare(sampleRate, samplesPerBlock);
    roomMeasurer.prepare(sampleRate, samplesPerBlock);
    syncRealtimeParams();

    EngineConfig cfg;
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        cfg = captureEngineConfigLocked();
    }
    engine.applyConfigSync(cfg);

    const int lat = engine.getLatencySamples();
    lastReportedLatency.store(lat, std::memory_order_relaxed);
    setLatencySamples(lat);
}

void OpenRefAudioProcessor::releaseResources()
{
    engine.reset();
    roomMeasurer.reset();
}

bool OpenRefAudioProcessor::hasSidechainBusActive() const noexcept
{
    const auto* bus = getBus(true, 1);
    return bus != nullptr && bus->isEnabled() && bus->getNumberOfChannels() > 0;
}

void OpenRefAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int totalNumInputChannels = getTotalNumInputChannels();
    const int totalNumOutputChannels = getTotalNumOutputChannels();
    const int numSamples = buffer.getNumSamples();

    for (int i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
        buffer.clear(i, 0, numSamples);

    auto mainOut = getBusBuffer(buffer, false, 0);
    const auto measState = roomMeasurer.getState();

    if (measState == RoomMeasurer::CaptureState::MonitoringLevel ||
        measState == RoomMeasurer::CaptureState::Sweeping)
    {
        const float* micPtr = nullptr;
        const auto src = getMicInputSource();

        if (src == MicInputSource::Sidechain && hasSidechainBusActive())
        {
            auto scBus = getBusBuffer(buffer, true, 1);
            if (scBus.getNumChannels() > 0)
                micPtr = scBus.getReadPointer(0);
        }
        else
        {
            auto mainIn = getBusBuffer(buffer, true, 0);
            const int ch = (src == MicInputSource::MainRight && mainIn.getNumChannels() > 1) ? 1 : 0;
            if (mainIn.getNumChannels() > ch)
                micPtr = mainIn.getReadPointer(ch);
        }

        if (micPtr == nullptr && static_cast<int>(zeroMicScratch.size()) >= numSamples)
            micPtr = zeroMicScratch.data();

        float* outL = mainOut.getNumChannels() > 0 ? mainOut.getWritePointer(0) : nullptr;
        float* outR = mainOut.getNumChannels() > 1 ? mainOut.getWritePointer(1) : nullptr;

        roomMeasurer.processAudio(micPtr, outL, outR, numSamples);
        return;
    }

    engine.processBlock(mainOut);
}

void OpenRefAudioProcessor::syncRealtimeParams()
{
    const auto loadVal = [&](const char* id) -> float
    {
        if (const auto* raw = apvts.getRawParameterValue(id))
            return raw->load(std::memory_order_relaxed);
        return 0.0f;
    };

    engine.setCrossfeedAmount(static_cast<double>(loadVal("crossfeed")) / 100.0);
    engine.setBypassed(loadVal("bypass") >= 0.5f);
    engine.setMonitorMode(static_cast<MonitorMode>(static_cast<int>(std::round(loadVal("monMode")))));
    engine.setSwapLR(loadVal("monSwap") >= 0.5f);
    engine.setDimEnabled(loadVal("monDim") >= 0.5f);
    engine.setOutputTrimDb(static_cast<double>(loadVal("monTrim")));
}

EngineConfig OpenRefAudioProcessor::captureEngineConfigLocked() const
{
    auto loadVal = [&](const char* id) -> float
    {
        if (const auto* raw = apvts.getRawParameterValue(id))
            return raw->load(std::memory_order_relaxed);
        return 0.0f;
    };

    EngineConfig cfg;
    cfg.sampleRate = preparedSampleRate.load(std::memory_order_relaxed);
    cfg.maxBlockSize = preparedBlockSize.load(std::memory_order_relaxed);

    cfg.phaseMode = static_cast<PhaseMode>(static_cast<int>(std::round(loadVal("phaseMode"))));
    const int tapsIdx = static_cast<int>(std::round(loadVal("firTaps")));
    cfg.firTaps = tapsIdx == 0 ? 2048 : (tapsIdx == 2 ? 8192 : 4096);

    cfg.calProfile = activeCalProfile;
    cfg.calAmount01 = static_cast<double>(loadVal("calAmount")) / 100.0;

    cfg.targetPreset = static_cast<TargetPreset>(static_cast<int>(std::round(loadVal("targetPreset"))));
    cfg.tiltDbPerOct = static_cast<double>(loadVal("tilt"));
    cfg.bassDb = static_cast<double>(loadVal("bass"));
    cfg.trebleDb = static_cast<double>(loadVal("treble"));
    cfg.safeHeadroomEnabled = loadVal("safeHeadroom") >= 0.5f;

    cfg.translationEnabled = loadVal("transEnabled") >= 0.5f;
    const int transIdx = static_cast<int>(std::round(loadVal("transPreset")));
    if (transIdx >= static_cast<int>(TranslationPresetId::CustomProfile))
        cfg.transProfile = customTransProfile;
    else
        cfg.transProfile = getBuiltInTranslationPreset(static_cast<TranslationPresetId>(transIdx));

    return cfg;
}

void OpenRefAudioProcessor::parameterChanged(const juce::String& parameterID, float newValue)
{
    if (parameterID == "activeSlot")
    {
        if (!suppressingSlotSwitch)
            switchSlot(static_cast<int>(std::round(newValue)));
        return;
    }

    if (parameterID == "crossfeed")
        engine.setCrossfeedAmount(static_cast<double>(newValue) / 100.0);
    else if (parameterID == "bypass")
        engine.setBypassed(newValue >= 0.5f);
    else if (parameterID == "monMode")
        engine.setMonitorMode(static_cast<MonitorMode>(static_cast<int>(std::round(newValue))));
    else if (parameterID == "monSwap")
        engine.setSwapLR(newValue >= 0.5f);
    else if (parameterID == "monDim")
        engine.setDimEnabled(newValue >= 0.5f);
    else if (parameterID == "monTrim")
        engine.setOutputTrimDb(static_cast<double>(newValue));
    else
        triggerEngineRebuild();
}

void OpenRefAudioProcessor::triggerEngineRebuild()
{
    rebuildRequested.store(true, std::memory_order_release);
    notify();
}

void OpenRefAudioProcessor::run()
{
    while (!threadShouldExit())
    {
        if (rebuildRequested.exchange(false, std::memory_order_acq_rel))
        {
            EngineConfig cfg;
            {
                std::lock_guard<std::mutex> lock(stateMutex);
                cfg = captureEngineConfigLocked();
            }

            if (engine.buildAndSubmitAsync(cfg))
                triggerAsyncUpdate();
            else
                rebuildRequested.store(true, std::memory_order_release);
        }

        wait(15);
    }
}

void OpenRefAudioProcessor::handleAsyncUpdate()
{
    const int lat = engine.getLatencySamples();
    if (lat != lastReportedLatency.exchange(lat, std::memory_order_relaxed))
        setLatencySamples(lat);
}

void OpenRefAudioProcessor::setCalibrationProfile(const ProfileData& profile)
{
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        activeCalProfile = profile;
        saveCurrentToSlotLocked(currentSlotIndex);
    }
    triggerEngineRebuild();
}

void OpenRefAudioProcessor::clearCalibrationProfile()
{
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        activeCalProfile = ProfileData{};
        saveCurrentToSlotLocked(currentSlotIndex);
    }
    triggerEngineRebuild();
}

ProfileData OpenRefAudioProcessor::getCalibrationProfile() const
{
    std::lock_guard<std::mutex> lock(stateMutex);
    return activeCalProfile;
}

void OpenRefAudioProcessor::setCustomTranslationProfile(const ProfileData& profile)
{
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        customTransProfile = profile;
        saveCurrentToSlotLocked(currentSlotIndex);
    }
    if (auto* p = apvts.getParameter("transPreset"))
        p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(TranslationPresetId::CustomProfile)));
    if (auto* p = apvts.getParameter("transEnabled"))
        p->setValueNotifyingHost(1.0f);
    triggerEngineRebuild();
}

ProfileData OpenRefAudioProcessor::getCustomTranslationProfile() const
{
    std::lock_guard<std::mutex> lock(stateMutex);
    return customTransProfile;
}

void OpenRefAudioProcessor::saveCurrentToSlotLocked(int slotIdx)
{
    if (slotIdx < 0 || slotIdx >= 4)
        return;

    auto getVal = [&](const char* id) -> float
    {
        if (const auto* raw = apvts.getRawParameterValue(id))
            return raw->load(std::memory_order_relaxed);
        return 0.0f;
    };

    auto& s = slotSnapshots[static_cast<size_t>(slotIdx)];
    s.calProfile = activeCalProfile;
    s.customTransProfile = customTransProfile;
    s.calAmount = getVal("calAmount");
    s.targetPreset = static_cast<int>(std::round(getVal("targetPreset")));
    s.tilt = getVal("tilt");
    s.bass = getVal("bass");
    s.treble = getVal("treble");
    s.transEnabled = getVal("transEnabled") >= 0.5f;
    s.transPreset = static_cast<int>(std::round(getVal("transPreset")));
    s.crossfeed = getVal("crossfeed");
}

void OpenRefAudioProcessor::switchSlot(int newSlotIndex)
{
    const int clamped = std::clamp(newSlotIndex, 0, 3);
    SlotSnapshot incoming;
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        if (clamped == currentSlotIndex)
            return;
        saveCurrentToSlotLocked(currentSlotIndex);
        currentSlotIndex = clamped;
        incoming = slotSnapshots[static_cast<size_t>(currentSlotIndex)];
        activeCalProfile = incoming.calProfile;
        customTransProfile = incoming.customTransProfile;
    }

    auto setParam = [&](const char* id, float val)
    {
        if (auto* param = apvts.getParameter(id))
            param->setValueNotifyingHost(param->convertTo0to1(val));
    };

    suppressingSlotSwitch = true;
    setParam("calAmount", incoming.calAmount);
    setParam("targetPreset", static_cast<float>(incoming.targetPreset));
    setParam("tilt", incoming.tilt);
    setParam("bass", incoming.bass);
    setParam("treble", incoming.treble);
    setParam("transEnabled", incoming.transEnabled ? 1.0f : 0.0f);
    setParam("transPreset", static_cast<float>(incoming.transPreset));
    setParam("crossfeed", incoming.crossfeed);
    suppressingSlotSwitch = false;

    triggerEngineRebuild();
}

void OpenRefAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    if (xml == nullptr)
        xml = std::make_unique<juce::XmlElement>("OpenRefState");

    {
        std::lock_guard<std::mutex> lock(stateMutex);
        saveCurrentToSlotLocked(currentSlotIndex);

        if (activeCalProfile.isValid())
            xml->addChildElement(activeCalProfile.toXml("ActiveCalProfile").release());
        if (customTransProfile.isValid())
            xml->addChildElement(customTransProfile.toXml("CustomTransProfile").release());

        auto* slotsEl = xml->createNewChildElement("SlotSnapshots");
        slotsEl->setAttribute("currentSlot", currentSlotIndex);
        for (int i = 0; i < 4; ++i)
        {
            const auto& s = slotSnapshots[static_cast<size_t>(i)];
            auto* el = slotsEl->createNewChildElement("Slot");
            el->setAttribute("index", i);
            el->setAttribute("calAmount", s.calAmount);
            el->setAttribute("targetPreset", s.targetPreset);
            el->setAttribute("tilt", s.tilt);
            el->setAttribute("bass", s.bass);
            el->setAttribute("treble", s.treble);
            el->setAttribute("transEnabled", s.transEnabled);
            el->setAttribute("transPreset", s.transPreset);
            el->setAttribute("crossfeed", s.crossfeed);
            if (s.calProfile.isValid())
                el->addChildElement(s.calProfile.toXml("CalProfile").release());
            if (s.customTransProfile.isValid())
                el->addChildElement(s.customTransProfile.toXml("CustomTransProfile").release());
        }
    }

    copyXmlToBinary(*xml, destData);
}

void OpenRefAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (xml == nullptr)
        return;

    if (xml->hasTagName(apvts.state.getType()))
    {
        // Restore APVTS parameters without triggering unintended slot overwrite
        suppressingSlotSwitch = true;
        auto valueTreeCopy = juce::ValueTree::fromXml(*xml);
        // Strip non-APVTS custom sub-elements before replaceState
        for (int i = valueTreeCopy.getNumChildren() - 1; i >= 0; --i)
        {
            const auto childType = valueTreeCopy.getChild(i).getType().toString();
            if (childType == "ActiveCalProfile" ||
                childType == "CustomTransProfile" ||
                childType == "SlotSnapshots")
            {
                valueTreeCopy.removeChild(i, nullptr);
            }
        }
        apvts.replaceState(valueTreeCopy);
        suppressingSlotSwitch = false;
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex);
        if (const auto* calEl = xml->getChildByName("ActiveCalProfile"))
            activeCalProfile = ProfileData::fromXml(*calEl);
        else
            activeCalProfile = ProfileData{};

        if (const auto* trEl = xml->getChildByName("CustomTransProfile"))
            customTransProfile = ProfileData::fromXml(*trEl);
        else
            customTransProfile = ProfileData{};

        if (const auto* slotsEl = xml->getChildByName("SlotSnapshots"))
        {
            currentSlotIndex = std::clamp(slotsEl->getIntAttribute("currentSlot", 0), 0, 3);
            for (const auto* el : slotsEl->getChildIterator())
            {
                if (!el->hasTagName("Slot"))
                    continue;
                const int idx = el->getIntAttribute("index", -1);
                if (idx < 0 || idx >= 4)
                    continue;

                auto& s = slotSnapshots[static_cast<size_t>(idx)];
                s.calAmount = static_cast<float>(el->getDoubleAttribute("calAmount", 100.0));
                s.targetPreset = el->getIntAttribute("targetPreset", 0);
                s.tilt = static_cast<float>(el->getDoubleAttribute("tilt", 0.0));
                s.bass = static_cast<float>(el->getDoubleAttribute("bass", 0.0));
                s.treble = static_cast<float>(el->getDoubleAttribute("treble", 0.0));
                s.transEnabled = el->getBoolAttribute("transEnabled", false);
                s.transPreset = el->getIntAttribute("transPreset", 0);
                s.crossfeed = static_cast<float>(el->getDoubleAttribute("crossfeed", 0.0));
                if (const auto* cp = el->getChildByName("CalProfile"))
                    s.calProfile = ProfileData::fromXml(*cp);
                if (const auto* tp = el->getChildByName("CustomTransProfile"))
                    s.customTransProfile = ProfileData::fromXml(*tp);
            }
        }
    }

    syncRealtimeParams();
    triggerEngineRebuild();
}

juce::AudioProcessorEditor* OpenRefAudioProcessor::createEditor()
{
    return new OpenRefAudioProcessorEditor(*this);
}

} // namespace openref

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new openref::OpenRefAudioProcessor();
}
