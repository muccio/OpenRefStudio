#include "ProfileParser.h"

#include "../DSP/BiquadCascade.h"
#include "../DSP/MicProfiles.h"
#include "../DSP/RoomMeasurer.h"
#include "TranslationPresets.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>

namespace openref
{

namespace
{
double parseLocaleDouble(const juce::String& token)
{
    return token.trim().replaceCharacter(',', '.').getDoubleValue();
}

bool looksLikeNumber(const juce::String& token)
{
    const auto t = token.trim();
    if (t.isEmpty())
        return false;
    const auto c = t[0];
    return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
}

double bwOctavesToQ(double bwOct) noexcept
{
    const double bw = std::clamp(bwOct, 0.01, 6.0);
    const double twoPowBw = std::pow(2.0, bw);
    const double denom = twoPowBw - 1.0;
    if (denom <= 1.0e-9)
        return 0.7071067811865476;
    return std::sqrt(twoPowBw) / denom;
}
} // namespace

ProfileParser::ParseResult ProfileParser::parseFile(const juce::File& file)
{
    if (!file.existsAsFile())
        return { false, {}, "File does not exist: " + file.getFullPathName() };

    const auto ext = file.getFileExtension().toLowerCase();
    const auto baseName = file.getFileNameWithoutExtension();

    if (ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac")
        return parseWavIR(file, baseName);

    const auto content = file.loadFileAsString();
    if (content.trim().isEmpty())
        return { false, {}, "File is empty: " + file.getFileName() };

    if (ext == ".cal")
    {
        const auto mic = parseCalFile(content, baseName);
        ProfileData p;
        p.name = baseName;
        p.source = "Calibrated Mic (.cal)";
        p.sourceType = ProfileSourceType::GraphicEQ;
        p.left.eqCurve = mic.responseDb;
        p.left.bands = RoomMeasurer::fitParametricEQ(p.left.eqCurve, 10, 48000.0, -18.0, 18.0);
        return { true, p, {} };
    }

    return parseText(content, baseName, ext.trimCharactersAtStart("."));
}

ProfileParser::ParseResult ProfileParser::parseText(const juce::String& text,
                                                    const juce::String& nameHint,
                                                    const juce::String& extHint)
{
    const auto trimmed = text.trim();
    if (trimmed.isEmpty())
        return { false, {}, "Input text is empty." };

    const auto extLower = extHint.toLowerCase();

    if (trimmed.containsIgnoreCase("GraphicEQ:"))
        return parseGraphicEq(trimmed, nameHint);

    if (extLower == "csv")
    {
        auto csvRes = parseAutoEqCsv(trimmed, nameHint);
        if (csvRes.ok)
            return csvRes;
    }

    if (trimmed.containsIgnoreCase("Filter") || trimmed.containsIgnoreCase("Preamp:"))
    {
        auto apoRes = parseEqualizerApo(trimmed, nameHint);
        if (apoRes.ok)
            return apoRes;
    }

    if (trimmed.containsIgnoreCase("frequency"))
    {
        auto csvRes = parseAutoEqCsv(trimmed, nameHint);
        if (csvRes.ok)
            return csvRes;
    }

    // Fallback: try EqualizerAPO then CSV then GraphicEQ
    auto apoRes = parseEqualizerApo(trimmed, nameHint);
    if (apoRes.ok)
        return apoRes;

    auto csvRes = parseAutoEqCsv(trimmed, nameHint);
    if (csvRes.ok)
        return csvRes;

    return { false, {}, "Unrecognized EQ / profile format." };
}

ProfileParser::ParseResult ProfileParser::parseEqualizerApo(const juce::String& text,
                                                            const juce::String& name)
{
    ProfileData p;
    p.name = name.isNotEmpty() ? name : "ParametricEQ";
    p.source = "EqualizerAPO / REW";
    p.sourceType = ProfileSourceType::ParametricEQ;

    auto lines = juce::StringArray::fromLines(text);
    bool foundAnything = false;

    for (const auto& rawLine : lines)
    {
        auto line = rawLine;
        const int hashIdx = line.indexOfChar('#');
        if (hashIdx >= 0)
            line = line.substring(0, hashIdx);
        line = line.trim();
        if (line.isEmpty())
            continue;

        if (line.startsWithIgnoreCase("Preamp:"))
        {
            const auto afterColon = line.fromFirstOccurrenceOf(":", false, false).trim();
            auto tokens = juce::StringArray::fromTokens(afterColon, " \t", "\"");
            tokens.removeEmptyStrings();
            if (!tokens.isEmpty() && looksLikeNumber(tokens[0].replaceCharacter(',', '.')))
            {
                p.left.preampDb = parseLocaleDouble(tokens[0]);
                foundAnything = true;
            }
            continue;
        }

        if (!line.startsWithIgnoreCase("Filter"))
            continue;

        const auto afterColon = line.fromFirstOccurrenceOf(":", false, false).trim();
        if (afterColon.isEmpty())
            continue;

        auto tokens = juce::StringArray::fromTokens(afterColon, " \t", "\"");
        tokens.removeEmptyStrings();
        if (tokens.size() < 2)
            continue;

        int idx = 0;
        bool enabled = true;
        if (tokens[0].equalsIgnoreCase("ON"))
        {
            enabled = true;
            idx = 1;
        }
        else if (tokens[0].equalsIgnoreCase("OFF"))
        {
            enabled = false;
            idx = 1;
        }

        if (idx >= tokens.size())
            continue;

        const auto typeStr = tokens[idx].toUpperCase();
        if (typeStr == "NONE")
            continue;

        BiquadBand band;
        band.enabled = enabled;
        band.type = filterTypeFromString(typeStr);
        ++idx;

        bool hasFreq = false;
        while (idx < tokens.size())
        {
            const auto key = tokens[idx].toUpperCase();
            if (key == "FC" && idx + 1 < tokens.size())
            {
                band.freqHz = parseLocaleDouble(tokens[idx + 1]);
                hasFreq = true;
                idx += 2;
            }
            else if (key == "GAIN" && idx + 1 < tokens.size())
            {
                band.gainDb = parseLocaleDouble(tokens[idx + 1]);
                idx += 2;
            }
            else if (key == "Q" && idx + 1 < tokens.size())
            {
                band.q = std::max(0.05, parseLocaleDouble(tokens[idx + 1]));
                idx += 2;
            }
            else if (key == "BW" && idx + 2 < tokens.size() && tokens[idx + 1].equalsIgnoreCase("OCT"))
            {
                band.q = bwOctavesToQ(parseLocaleDouble(tokens[idx + 2]));
                idx += 3;
            }
            else
            {
                ++idx;
            }
        }

        if (hasFreq && band.freqHz > 0.0 && std::isfinite(band.freqHz) && std::isfinite(band.gainDb))
        {
            p.left.bands.push_back(band);
            foundAnything = true;
        }
    }

    if (!foundAnything)
        return { false, {}, "No valid Preamp or Filter entries found." };

    populateEqCurveFromBands(p.left, 48000.0);
    return { true, p, {} };
}

ProfileParser::ParseResult ProfileParser::parseGraphicEq(const juce::String& text,
                                                         const juce::String& name)
{
    ProfileData p;
    p.name = name.isNotEmpty() ? name : "GraphicEQ";
    p.source = "EqualizerAPO GraphicEQ";
    p.sourceType = ProfileSourceType::GraphicEQ;

    auto lines = juce::StringArray::fromLines(text);
    juce::String geqPayload;

    for (const auto& rawLine : lines)
    {
        auto line = rawLine;
        const int hashIdx = line.indexOfChar('#');
        if (hashIdx >= 0)
            line = line.substring(0, hashIdx);
        line = line.trim();
        if (line.isEmpty())
            continue;

        if (line.startsWithIgnoreCase("Preamp:"))
        {
            const auto afterColon = line.fromFirstOccurrenceOf(":", false, false).trim();
            auto tokens = juce::StringArray::fromTokens(afterColon, " \t", "\"");
            tokens.removeEmptyStrings();
            if (!tokens.isEmpty())
                p.left.preampDb = parseLocaleDouble(tokens[0]);
            continue;
        }

        if (line.startsWithIgnoreCase("GraphicEQ:"))
            geqPayload << " " << line.fromFirstOccurrenceOf(":", false, false).trim();
        else if (geqPayload.isNotEmpty() && line.containsChar(';'))
            geqPayload << ";" << line;
    }

    if (geqPayload.trim().isEmpty())
        return { false, {}, "No GraphicEQ: directive found." };

    auto pairs = juce::StringArray::fromTokens(geqPayload, ";", "\"");
    for (const auto& pairStr : pairs)
    {
        auto fields = juce::StringArray::fromTokens(pairStr.trim(), " \t", "\"");
        fields.removeEmptyStrings();
        if (fields.size() >= 2)
        {
            const double f = parseLocaleDouble(fields[0]);
            const double g = parseLocaleDouble(fields[1]);
            if (f > 0.0 && std::isfinite(f) && std::isfinite(g))
                p.left.eqCurve.push_back({ f, g, 0.0 });
        }
    }

    if (p.left.eqCurve.size() < 2)
        return { false, {}, "GraphicEQ contained fewer than 2 frequency points." };

    std::sort(p.left.eqCurve.begin(), p.left.eqCurve.end(),
              [](const FreqPoint& a, const FreqPoint& b) { return a.freqHz < b.freqHz; });

    p.left.bands = RoomMeasurer::fitParametricEQ(p.left.eqCurve, 10, 48000.0, -18.0, 18.0);
    return { true, p, {} };
}

ProfileParser::ParseResult ProfileParser::parseAutoEqCsv(const juce::String& text,
                                                         const juce::String& name)
{
    auto lines = juce::StringArray::fromLines(text);
    if (lines.size() < 2)
        return { false, {}, "CSV has fewer than 2 lines." };

    int headerIdx = -1;
    juce::String delimiter = ",";
    for (int i = 0; i < lines.size(); ++i)
    {
        const auto l = lines[i].trim();
        if (l.isEmpty() || l.startsWithChar('#'))
            continue;
        if (l.containsIgnoreCase("frequency"))
        {
            headerIdx = i;
            if (!l.containsChar(',') && l.containsChar(';'))
                delimiter = ";";
            break;
        }
    }

    if (headerIdx < 0)
        return { false, {}, "CSV header with 'frequency' column not found." };

    auto headers = juce::StringArray::fromTokens(lines[headerIdx], delimiter, "\"");
    for (auto& h : headers)
        h = h.trim().toLowerCase();

    const int colFreq = headers.indexOf("frequency");
    if (colFreq < 0)
        return { false, {}, "Missing 'frequency' column in CSV." };

    const int colRaw = headers.indexOf("raw");
    const int colTarget = headers.indexOf("target");
    int colEq = headers.indexOf("equalization");
    if (colEq < 0) colEq = headers.indexOf("parametric_eq");
    if (colEq < 0) colEq = headers.indexOf("fixed_band_eq");

    ProfileData p;
    p.name = name.isNotEmpty() ? name : "AutoEq CSV";
    p.source = "AutoEq CSV";
    p.category = DeviceCategory::Headphone;
    p.sourceType = ProfileSourceType::AutoEqCsv;

    for (int i = headerIdx + 1; i < lines.size(); ++i)
    {
        const auto line = lines[i].trim();
        if (line.isEmpty() || line.startsWithChar('#'))
            continue;

        auto cols = juce::StringArray::fromTokens(line, delimiter, "\"");
        if (cols.size() <= colFreq)
            continue;

        const double freq = parseLocaleDouble(cols[colFreq]);
        if (freq <= 0.0 || !std::isfinite(freq))
            continue;

        double rawVal = 0.0;
        bool hasRaw = false;
        if (colRaw >= 0 && colRaw < cols.size() && looksLikeNumber(cols[colRaw]))
        {
            rawVal = parseLocaleDouble(cols[colRaw]);
            if (std::isfinite(rawVal))
            {
                p.left.rawCurve.push_back({ freq, rawVal, 0.0 });
                hasRaw = true;
            }
        }

        double targetVal = 0.0;
        bool hasTarget = false;
        if (colTarget >= 0 && colTarget < cols.size() && looksLikeNumber(cols[colTarget]))
        {
            targetVal = parseLocaleDouble(cols[colTarget]);
            if (std::isfinite(targetVal))
            {
                p.left.targetCurve.push_back({ freq, targetVal, 0.0 });
                hasTarget = true;
            }
        }

        if (colEq >= 0 && colEq < cols.size() && looksLikeNumber(cols[colEq]))
        {
            const double eqVal = parseLocaleDouble(cols[colEq]);
            if (std::isfinite(eqVal))
                p.left.eqCurve.push_back({ freq, eqVal, 0.0 });
        }
        else if (hasRaw && hasTarget)
        {
            p.left.eqCurve.push_back({ freq, targetVal - rawVal, 0.0 });
        }
    }

    auto sortByFreq = [](std::vector<FreqPoint>& vec)
    {
        std::sort(vec.begin(), vec.end(),
                  [](const FreqPoint& a, const FreqPoint& b) { return a.freqHz < b.freqHz; });
    };
    sortByFreq(p.left.rawCurve);
    sortByFreq(p.left.targetCurve);
    sortByFreq(p.left.eqCurve);

    if (p.left.eqCurve.empty() && p.left.rawCurve.empty())
        return { false, {}, "No numeric rows found in CSV." };

    if (!p.left.eqCurve.empty())
        p.left.bands = RoomMeasurer::fitParametricEQ(p.left.eqCurve, 10, 48000.0, -18.0, 18.0);

    return { true, p, {} };
}

ProfileParser::ParseResult ProfileParser::parseWavIR(const juce::File& file,
                                                     const juce::String& nameHint)
{
    if (!file.existsAsFile())
        return { false, {}, "Impulse response file not found." };

    juce::AudioFormatManager formatManager;
    formatManager.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
    if (reader == nullptr)
        return { false, {}, "Could not decode audio file: " + file.getFileName() };

    if (reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
        return { false, {}, "Audio IR file is empty or has invalid sample rate." };

    constexpr juce::int64 kMaxIrSamples = 131072;
    const int numSamples = static_cast<int>(std::min(reader->lengthInSamples, kMaxIrSamples));
    const int numChannels = static_cast<int>(std::min<unsigned int>(reader->numChannels, 2u));

    juce::AudioBuffer<float> buf(numChannels, numSamples);
    if (!reader->read(&buf, 0, numSamples, 0, true, numChannels > 1))
        return { false, {}, "Failed reading samples from IR file." };

    ProfileData p;
    p.name = nameHint.isNotEmpty() ? nameHint : file.getFileNameWithoutExtension();
    p.source = "WAV Impulse Response";
    p.sourceType = ProfileSourceType::WavIR;

    p.left.irSampleRate = reader->sampleRate;
    p.left.impulseResponse.assign(buf.getReadPointer(0), buf.getReadPointer(0) + numSamples);
    p.left.eqCurve = RoomMeasurer::computeMagnitudeResponse(p.left.impulseResponse, reader->sampleRate, kDisplayGridSize);
    p.left.bands = RoomMeasurer::fitParametricEQ(p.left.eqCurve, 10, reader->sampleRate, -18.0, 18.0);

    if (numChannels > 1)
    {
        p.dualMono = true;
        p.right.irSampleRate = reader->sampleRate;
        p.right.impulseResponse.assign(buf.getReadPointer(1), buf.getReadPointer(1) + numSamples);
        p.right.eqCurve = RoomMeasurer::computeMagnitudeResponse(p.right.impulseResponse, reader->sampleRate, kDisplayGridSize);
        p.right.bands = RoomMeasurer::fitParametricEQ(p.right.eqCurve, 10, reader->sampleRate, -18.0, 18.0);
    }

    return { true, p, {} };
}

void ProfileParser::mergeCsvWithParametricEq(ProfileData& peqProfile, const ProfileData& csvProfile)
{
    if (!csvProfile.left.rawCurve.empty())
        peqProfile.left.rawCurve = csvProfile.left.rawCurve;
    if (!csvProfile.left.targetCurve.empty())
        peqProfile.left.targetCurve = csvProfile.left.targetCurve;
    if (peqProfile.left.eqCurve.empty() && !csvProfile.left.eqCurve.empty())
        peqProfile.left.eqCurve = csvProfile.left.eqCurve;

    if (csvProfile.category != DeviceCategory::Unknown)
        peqProfile.category = csvProfile.category;
}

} // namespace openref
