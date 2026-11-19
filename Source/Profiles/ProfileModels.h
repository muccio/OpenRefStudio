#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <numbers>
#include <vector>

namespace openref
{

inline constexpr int kDisplayGridSize = 256;

struct FreqPoint
{
    double freqHz = 0.0;
    double db = 0.0;
    double phaseDeg = 0.0;
};

enum class FilterType
{
    Peaking = 0,
    LowShelf,
    HighShelf,
    LowPass,
    HighPass
};

struct BiquadBand
{
    FilterType type = FilterType::Peaking;
    double freqHz = 1000.0;
    double gainDb = 0.0;
    double q = 0.7071067811865476;
    bool enabled = true;
};

enum class ProfileSourceType
{
    Empty = 0,
    ParametricEQ,
    GraphicEQ,
    AutoEqCsv,
    WavIR,
    RoomMeasured,
    TranslationPreset
};

enum class DeviceCategory
{
    Unknown = 0,
    Headphone,
    Speaker,
    Room,
    ReferenceTarget
};

inline std::vector<double> buildLogFrequencyGrid(int numPoints = kDisplayGridSize,
                                                 double fMin = 20.0,
                                                 double fMax = 20000.0)
{
    std::vector<double> grid;
    if (numPoints <= 0)
        return grid;

    grid.resize(static_cast<size_t>(numPoints));
    if (numPoints == 1)
    {
        grid[0] = fMin;
        return grid;
    }

    const double logMin = std::log(fMin);
    const double logMax = std::log(fMax);
    for (int i = 0; i < numPoints; ++i)
    {
        const double t = static_cast<double>(i) / static_cast<double>(numPoints - 1);
        grid[static_cast<size_t>(i)] = std::exp(logMin + t * (logMax - logMin));
    }
    return grid;
}

inline double interpolateCurveLogFreq(const std::vector<FreqPoint>& pts, double freqHz)
{
    if (pts.empty())
        return 0.0;
    if (pts.size() == 1 || freqHz <= pts.front().freqHz)
        return pts.front().db;
    if (freqHz >= pts.back().freqHz)
        return pts.back().db;

    auto it = std::lower_bound(pts.begin(), pts.end(), freqHz,
                               [](const FreqPoint& p, double f) { return p.freqHz < f; });

    if (it == pts.begin())
        return it->db;
    if (it == pts.end())
        return pts.back().db;

    const auto& p1 = *it;
    const auto& p0 = *std::prev(it);

    if (p0.freqHz <= 0.0 || p1.freqHz <= p0.freqHz)
        return p0.db;

    const double denom = std::log(p1.freqHz / p0.freqHz);
    if (denom <= 1.0e-12)
        return 0.5 * (p0.db + p1.db);

    const double t = std::clamp(std::log(freqHz / p0.freqHz) / denom, 0.0, 1.0);
    return p0.db + t * (p1.db - p0.db);
}

inline juce::String filterTypeToString(FilterType type)
{
    switch (type)
    {
        case FilterType::Peaking:   return "PK";
        case FilterType::LowShelf:  return "LSC";
        case FilterType::HighShelf: return "HSC";
        case FilterType::LowPass:   return "LP";
        case FilterType::HighPass:  return "HP";
    }
    return "PK";
}

inline FilterType filterTypeFromString(const juce::String& s)
{
    const auto upper = s.trim().toUpperCase();
    if (upper.startsWith("LS")) return FilterType::LowShelf;
    if (upper.startsWith("HS")) return FilterType::HighShelf;
    if (upper.startsWith("LP")) return FilterType::LowPass;
    if (upper.startsWith("HP")) return FilterType::HighPass;
    return FilterType::Peaking;
}

struct ChannelCurve
{
    double preampDb = 0.0;
    std::vector<BiquadBand> bands;
    std::vector<FreqPoint> eqCurve;
    std::vector<FreqPoint> rawCurve;
    std::vector<FreqPoint> targetCurve;
    std::vector<float> impulseResponse;
    double irSampleRate = 0.0;

    bool hasData() const noexcept
    {
        return !bands.empty() || !eqCurve.empty() || !rawCurve.empty() || !impulseResponse.empty();
    }

    static juce::String serializeCurve(const std::vector<FreqPoint>& pts)
    {
        juce::String out;
        out.preallocateBytes(pts.size() * 24);
        char buf[96];
        for (size_t i = 0; i < pts.size(); ++i)
        {
            if (i > 0)
                out << ';';
            std::snprintf(buf, sizeof(buf), "%.9g,%.9g,%.9g",
                          pts[i].freqHz, pts[i].db, pts[i].phaseDeg);
            out << buf;
        }
        return out;
    }

    static std::vector<FreqPoint> deserializeCurve(const juce::String& str)
    {
        std::vector<FreqPoint> pts;
        if (str.isEmpty())
            return pts;

        auto items = juce::StringArray::fromTokens(str, ";", "");
        pts.reserve(static_cast<size_t>(items.size()));
        for (const auto& item : items)
        {
            auto fields = juce::StringArray::fromTokens(item, ",", "");
            if (fields.size() >= 2)
            {
                FreqPoint pt;
                pt.freqHz = fields[0].getDoubleValue();
                pt.db = fields[1].getDoubleValue();
                pt.phaseDeg = fields.size() >= 3 ? fields[2].getDoubleValue() : 0.0;
                if (pt.freqHz > 0.0 && std::isfinite(pt.freqHz) && std::isfinite(pt.db))
                    pts.push_back(pt);
            }
        }
        std::sort(pts.begin(), pts.end(),
                  [](const FreqPoint& a, const FreqPoint& b) { return a.freqHz < b.freqHz; });
        return pts;
    }

    std::unique_ptr<juce::XmlElement> toXml(const juce::String& tagName) const
    {
        auto xml = std::make_unique<juce::XmlElement>(tagName);
        xml->setAttribute("preampDb", preampDb);
        xml->setAttribute("irSampleRate", irSampleRate);

        for (const auto& b : bands)
        {
            auto* bEl = xml->createNewChildElement("Band");
            bEl->setAttribute("type", filterTypeToString(b.type));
            bEl->setAttribute("freqHz", b.freqHz);
            bEl->setAttribute("gainDb", b.gainDb);
            bEl->setAttribute("q", b.q);
            bEl->setAttribute("enabled", b.enabled);
        }

        if (!eqCurve.empty())
        {
            auto* el = xml->createNewChildElement("EqCurve");
            el->addTextElement(serializeCurve(eqCurve));
        }
        if (!rawCurve.empty())
        {
            auto* el = xml->createNewChildElement("RawCurve");
            el->addTextElement(serializeCurve(rawCurve));
        }
        if (!targetCurve.empty())
        {
            auto* el = xml->createNewChildElement("TargetCurve");
            el->addTextElement(serializeCurve(targetCurve));
        }
        if (!impulseResponse.empty())
        {
            auto* el = xml->createNewChildElement("ImpulseResponse");
            el->setAttribute("numSamples", static_cast<int>(impulseResponse.size()));
            juce::MemoryBlock mb(impulseResponse.data(), impulseResponse.size() * sizeof(float));
            el->addTextElement(mb.toBase64Encoding());
        }

        return xml;
    }

    static ChannelCurve fromXml(const juce::XmlElement& xml)
    {
        ChannelCurve ch;
        ch.preampDb = xml.getDoubleAttribute("preampDb", 0.0);
        ch.irSampleRate = xml.getDoubleAttribute("irSampleRate", 0.0);

        for (const auto* child : xml.getChildIterator())
        {
            if (child->hasTagName("Band"))
            {
                BiquadBand b;
                b.type = filterTypeFromString(child->getStringAttribute("type", "PK"));
                b.freqHz = child->getDoubleAttribute("freqHz", 1000.0);
                b.gainDb = child->getDoubleAttribute("gainDb", 0.0);
                b.q = child->getDoubleAttribute("q", 0.7071067811865476);
                b.enabled = child->getBoolAttribute("enabled", true);
                ch.bands.push_back(b);
            }
            else if (child->hasTagName("EqCurve"))
            {
                ch.eqCurve = deserializeCurve(child->getAllSubText());
            }
            else if (child->hasTagName("RawCurve"))
            {
                ch.rawCurve = deserializeCurve(child->getAllSubText());
            }
            else if (child->hasTagName("TargetCurve"))
            {
                ch.targetCurve = deserializeCurve(child->getAllSubText());
            }
            else if (child->hasTagName("ImpulseResponse"))
            {
                const int numSamples = child->getIntAttribute("numSamples", 0);
                juce::MemoryBlock mb;
                if (numSamples > 0 && mb.fromBase64Encoding(child->getAllSubText()))
                {
                    const size_t available = mb.getSize() / sizeof(float);
                    const size_t count = std::min(static_cast<size_t>(numSamples), available);
                    ch.impulseResponse.resize(count);
                    std::memcpy(ch.impulseResponse.data(), mb.getData(), count * sizeof(float));
                }
            }
        }
        return ch;
    }
};

struct ProfileData
{
    juce::String name = "Flat (No Profile)";
    juce::String source = "Built-in";
    DeviceCategory category = DeviceCategory::Unknown;
    ProfileSourceType sourceType = ProfileSourceType::Empty;
    ChannelCurve left;
    ChannelCurve right;
    bool dualMono = false;

    const ChannelCurve& getRight() const noexcept { return dualMono ? right : left; }
    ChannelCurve& getRightMutable() noexcept { return dualMono ? right : left; }

    bool isValid() const noexcept
    {
        return sourceType != ProfileSourceType::Empty && (left.hasData() || (dualMono && right.hasData()));
    }

    std::unique_ptr<juce::XmlElement> toXml(const juce::String& tagName = "Profile") const
    {
        auto xml = std::make_unique<juce::XmlElement>(tagName);
        xml->setAttribute("name", name);
        xml->setAttribute("source", source);
        xml->setAttribute("category", static_cast<int>(category));
        xml->setAttribute("sourceType", static_cast<int>(sourceType));
        xml->setAttribute("dualMono", dualMono);

        xml->addChildElement(left.toXml("Left").release());
        if (dualMono)
            xml->addChildElement(right.toXml("Right").release());

        return xml;
    }

    static ProfileData fromXml(const juce::XmlElement& xml)
    {
        ProfileData p;
        p.name = xml.getStringAttribute("name", "Flat (No Profile)");
        p.source = xml.getStringAttribute("source", "Built-in");
        p.category = static_cast<DeviceCategory>(xml.getIntAttribute("category", 0));
        p.sourceType = static_cast<ProfileSourceType>(xml.getIntAttribute("sourceType", 0));
        p.dualMono = xml.getBoolAttribute("dualMono", false);

        if (const auto* leftEl = xml.getChildByName("Left"))
            p.left = ChannelCurve::fromXml(*leftEl);
        if (p.dualMono)
        {
            if (const auto* rightEl = xml.getChildByName("Right"))
                p.right = ChannelCurve::fromXml(*rightEl);
        }
        return p;
    }
};

} // namespace openref
