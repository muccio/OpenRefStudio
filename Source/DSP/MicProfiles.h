#pragma once

#include "../Profiles/ProfileModels.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace openref
{

enum class MicPresetType
{
    CalibratedFile = 0,
    ShureSM58,
    LaptopMEMS,
    GenericMic
};

struct MicProfile
{
    MicPresetType type = MicPresetType::GenericMic;
    juce::String name = "Generic Dynamic / Studio Condenser";
    std::vector<FreqPoint> responseDb;
    double defaultFMinHz = 60.0;
    double defaultFMaxHz = 15000.0;

    double evaluateDb(double freqHz) const
    {
        return interpolateCurveLogFreq(responseDb, freqHz);
    }
};

inline MicProfile getBuiltInMicProfile(MicPresetType type)
{
    MicProfile mic;
    mic.type = type;

    switch (type)
    {
        case MicPresetType::CalibratedFile:
            mic.name = "Calibrated Mic (.cal/.txt)";
            mic.defaultFMinHz = 20.0;
            mic.defaultFMaxHz = 20000.0;
            mic.responseDb = {
                { 20.0, 0.0, 0.0 },
                { 1000.0, 0.0, 0.0 },
                { 20000.0, 0.0, 0.0 }
            };
            break;

        case MicPresetType::ShureSM58:
            mic.name = "Shure SM58 (On-Axis, 50cm+)";
            mic.defaultFMinHz = 75.0;
            mic.defaultFMaxHz = 11000.0;
            // On-axis far-field SM58 response: LF roll-off <150Hz, 4-6kHz presence peak (~+4.2dB), HF roll-off >12kHz
            mic.responseDb = {
                {    20.0, -15.0, 0.0 },
                {    35.0,  -9.5, 0.0 },
                {    50.0,  -6.0, 0.0 },
                {    75.0,  -3.2, 0.0 },
                {   100.0,  -1.8, 0.0 },
                {   125.0,  -0.9, 0.0 },
                {   150.0,  -0.3, 0.0 },
                {   250.0,   0.0, 0.0 },
                {   500.0,   0.0, 0.0 },
                {  1000.0,   0.0, 0.0 },
                {  2000.0,   1.0, 0.0 },
                {  3000.0,   2.5, 0.0 },
                {  4000.0,   3.9, 0.0 },
                {  5000.0,   4.2, 0.0 },
                {  6000.0,   3.8, 0.0 },
                {  7500.0,   2.2, 0.0 },
                {  9000.0,   0.6, 0.0 },
                { 10500.0,  -0.3, 0.0 },
                { 12000.0,  -1.6, 0.0 },
                { 14000.0,  -4.5, 0.0 },
                { 16000.0,  -8.0, 0.0 },
                { 20000.0, -14.0, 0.0 }
            };
            break;

        case MicPresetType::LaptopMEMS:
            mic.name = "Built-in Laptop / MEMS Mic";
            mic.defaultFMinHz = 90.0;
            mic.defaultFMaxHz = 13000.0;
            // Typical laptop MEMS capsule: steep LF roll-off <120Hz, mild upper-mid lift, HF drop >12kHz
            mic.responseDb = {
                {    20.0, -20.0, 0.0 },
                {    40.0, -13.0, 0.0 },
                {    65.0,  -7.5, 0.0 },
                {    90.0,  -3.8, 0.0 },
                {   120.0,  -1.8, 0.0 },
                {   180.0,  -0.4, 0.0 },
                {   350.0,   0.0, 0.0 },
                {  1000.0,   0.0, 0.0 },
                {  2500.0,   0.8, 0.0 },
                {  5000.0,   1.5, 0.0 },
                {  8000.0,   0.7, 0.0 },
                { 10000.0,  -0.2, 0.0 },
                { 12000.0,  -1.8, 0.0 },
                { 14000.0,  -4.5, 0.0 },
                { 16000.0,  -8.5, 0.0 },
                { 20000.0, -14.5, 0.0 }
            };
            break;

        case MicPresetType::GenericMic:
            mic.name = "Generic Dynamic / Studio Condenser";
            mic.defaultFMinHz = 60.0;
            mic.defaultFMaxHz = 15000.0;
            mic.responseDb = {
                { 20.0, 0.0, 0.0 },
                { 1000.0, 0.0, 0.0 },
                { 20000.0, 0.0, 0.0 }
            };
            break;
    }

    return mic;
}

inline MicProfile parseCalFile(const juce::String& text,
                               const juce::String& name = "Calibrated Mic")
{
    MicProfile mic;
    mic.type = MicPresetType::CalibratedFile;
    mic.name = name.isNotEmpty() ? name : "Calibrated Mic";
    mic.defaultFMinHz = 20.0;
    mic.defaultFMaxHz = 20000.0;

    auto lines = juce::StringArray::fromLines(text);
    for (const auto& rawLine : lines)
    {
        auto line = rawLine.trim();
        if (line.isEmpty())
            continue;

        const auto first = line[0];
        if (first == '#' || first == '*' || first == '"' || first == ';')
            continue;
        if (line.startsWith("//") || line.startsWithIgnoreCase("sens"))
            continue;

        // Strip trailing inline comments
        const int hashIdx = line.indexOfChar('#');
        if (hashIdx >= 0)
            line = line.substring(0, hashIdx).trim();
        if (line.isEmpty())
            continue;

        juce::StringArray tokens;
        if (line.containsAnyOf(" \t"))
        {
            tokens = juce::StringArray::fromTokens(line, " \t", "\"");
            tokens.removeEmptyStrings();
            for (auto& tok : tokens)
                tok = tok.replaceCharacter(',', '.');
        }
        else if (line.containsChar(','))
        {
            tokens = juce::StringArray::fromTokens(line, ",", "\"");
            tokens.removeEmptyStrings();
        }
        else
        {
            continue;
        }

        if (tokens.size() < 2)
            continue;

        auto isNumeric = [](const juce::String& s)
        {
            if (s.isEmpty())
                return false;
            const auto c = s[0];
            return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
        };

        if (!isNumeric(tokens[0]) || !isNumeric(tokens[1]))
            continue;

        const double freq = tokens[0].getDoubleValue();
        const double db = tokens[1].getDoubleValue();
        const double phase = (tokens.size() >= 3 && isNumeric(tokens[2]))
                                 ? tokens[2].getDoubleValue()
                                 : 0.0;

        if (freq >= 1.0 && freq <= 100000.0 && std::isfinite(freq) && std::isfinite(db))
            mic.responseDb.push_back({ freq, db, std::isfinite(phase) ? phase : 0.0 });
    }

    std::sort(mic.responseDb.begin(), mic.responseDb.end(),
              [](const FreqPoint& a, const FreqPoint& b) { return a.freqHz < b.freqHz; });

    // Deduplicate near-identical frequencies
    mic.responseDb.erase(
        std::unique(mic.responseDb.begin(), mic.responseDb.end(),
                    [](const FreqPoint& a, const FreqPoint& b)
                    { return std::abs(a.freqHz - b.freqHz) < 1.0e-6; }),
        mic.responseDb.end());

    if (mic.responseDb.empty())
    {
        mic.responseDb = {
            { 20.0, 0.0, 0.0 },
            { 1000.0, 0.0, 0.0 },
            { 20000.0, 0.0, 0.0 }
        };
    }

    return mic;
}

} // namespace openref
