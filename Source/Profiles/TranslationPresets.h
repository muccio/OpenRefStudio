#pragma once

#include "../DSP/BiquadCascade.h"
#include "ProfileModels.h"

#include <array>
#include <cmath>
#include <vector>

namespace openref
{

enum class TranslationPresetId
{
    NS10 = 0,
    Auratone,
    Car,
    Phone,
    Laptop,
    ClubPA,
    TV,
    CustomProfile
};

inline juce::StringArray getTranslationPresetNames()
{
    return {
        "Yamaha NS-10M",
        "Auratone 5C Cube",
        "Car Stereo (Cabin)",
        "Smartphone Speaker",
        "Laptop Speakers",
        "Club PA System",
        "Living Room TV"
    };
}

inline void populateEqCurveFromBands(ChannelCurve& ch, double sampleRate = 48000.0)
{
    BiquadCascade cascade;
    cascade.setBands(ch.bands, sampleRate, 1.0, ch.preampDb);
    const auto freqs = buildLogFrequencyGrid(kDisplayGridSize, 20.0, 20000.0);
    ch.eqCurve.clear();
    ch.eqCurve.reserve(freqs.size());
    for (double f : freqs)
        ch.eqCurve.push_back({ f, cascade.magnitudeDbAt(f, sampleRate), 0.0 });
}

inline ProfileData getBuiltInTranslationPreset(TranslationPresetId id)
{
    ProfileData p;
    p.source = "Built-in Translation";
    p.category = DeviceCategory::ReferenceTarget;
    p.sourceType = ProfileSourceType::TranslationPreset;

    switch (id)
    {
        case TranslationPresetId::NS10:
            p.name = "Yamaha NS-10M";
            p.left.bands = {
                { FilterType::HighPass,   55.0,  0.0, 0.71, true },
                { FilterType::Peaking,   120.0,  1.5, 1.10, true },
                { FilterType::Peaking,  2100.0,  3.5, 0.90, true },
                { FilterType::HighShelf, 13000.0, -3.0, 0.70, true }
            };
            break;

        case TranslationPresetId::Auratone:
            p.name = "Auratone 5C Cube";
            p.left.bands = {
                { FilterType::HighPass,  110.0,  0.0, 0.80, true },
                { FilterType::LowShelf,  180.0, -4.0, 0.70, true },
                { FilterType::Peaking,  1100.0,  4.5, 0.75, true },
                { FilterType::HighShelf, 6500.0, -6.5, 0.70, true },
                { FilterType::LowPass,  11000.0, 0.0, 0.71, true }
            };
            break;

        case TranslationPresetId::Car:
            p.name = "Car Stereo (Cabin)";
            p.left.bands = {
                { FilterType::Peaking,    62.0,  5.5, 1.40, true },
                { FilterType::Peaking,   240.0, -2.5, 1.20, true },
                { FilterType::Peaking,  1800.0, -3.0, 1.30, true },
                { FilterType::Peaking,  6000.0,  2.0, 1.00, true },
                { FilterType::HighShelf, 13500.0, -3.5, 0.70, true }
            };
            break;

        case TranslationPresetId::Phone:
            p.name = "Smartphone Speaker";
            p.left.bands = {
                { FilterType::HighPass,  320.0,  0.0, 0.90, true },
                { FilterType::LowShelf,  420.0, -6.0, 0.70, true },
                { FilterType::Peaking,  2800.0,  6.0, 1.10, true },
                { FilterType::Peaking,  5500.0,  3.0, 1.80, true },
                { FilterType::LowPass,  12000.0, 0.0, 0.80, true }
            };
            break;

        case TranslationPresetId::Laptop:
            p.name = "Laptop Speakers";
            p.left.bands = {
                { FilterType::HighPass,  190.0,  0.0, 0.85, true },
                { FilterType::LowShelf,  280.0, -4.5, 0.70, true },
                { FilterType::Peaking,  2200.0,  4.0, 1.00, true },
                { FilterType::HighShelf, 10500.0, -4.5, 0.70, true }
            };
            break;

        case TranslationPresetId::ClubPA:
            p.name = "Club PA System";
            p.left.bands = {
                { FilterType::HighPass,   32.0,  0.0, 0.75, true },
                { FilterType::LowShelf,   95.0,  5.5, 0.70, true },
                { FilterType::Peaking,    60.0,  2.5, 1.40, true },
                { FilterType::Peaking,   450.0, -2.5, 0.80, true },
                { FilterType::Peaking,  9000.0,  3.5, 0.80, true }
            };
            break;

        case TranslationPresetId::TV:
            p.name = "Living Room TV";
            p.left.bands = {
                { FilterType::HighPass,  130.0,  0.0, 0.80, true },
                { FilterType::Peaking,   220.0,  3.5, 1.50, true },
                { FilterType::Peaking,  3200.0,  3.0, 1.10, true },
                { FilterType::HighShelf, 9500.0, -4.0, 0.70, true }
            };
            break;

        case TranslationPresetId::CustomProfile:
            p.name = "Custom Device Profile";
            p.sourceType = ProfileSourceType::Empty;
            return p;
    }

    populateEqCurveFromBands(p.left, 48000.0);
    return p;
}

inline ChannelCurve invertChannelCurveForEmulation(const ChannelCurve& src)
{
    ChannelCurve dst;
    dst.preampDb = -src.preampDb;

    dst.bands.reserve(src.bands.size());
    for (const auto& b : src.bands)
    {
        if (!b.enabled)
            continue;
        if (b.type == FilterType::Peaking ||
            b.type == FilterType::LowShelf ||
            b.type == FilterType::HighShelf)
        {
            BiquadBand inv = b;
            inv.gainDb = -b.gainDb;
            dst.bands.push_back(inv);
        }
    }

    if (!src.eqCurve.empty())
    {
        dst.eqCurve.reserve(src.eqCurve.size());
        for (const auto& pt : src.eqCurve)
            dst.eqCurve.push_back({ pt.freqHz, -pt.db, -pt.phaseDeg });
    }
    else if (!src.rawCurve.empty())
    {
        const auto freqs = buildLogFrequencyGrid(kDisplayGridSize, 20.0, 20000.0);
        dst.eqCurve.reserve(freqs.size());
        for (double f : freqs)
        {
            const double rawDb = interpolateCurveLogFreq(src.rawCurve, f);
            const double targetDb = src.targetCurve.empty()
                                        ? 0.0
                                        : interpolateCurveLogFreq(src.targetCurve, f);
            dst.eqCurve.push_back({ f, rawDb - targetDb, 0.0 });
        }
    }
    else if (!dst.bands.empty())
    {
        populateEqCurveFromBands(dst, 48000.0);
    }

    return dst;
}

inline ProfileData makeInvertedDeviceProfile(const ProfileData& deviceProfile)
{
    ProfileData out;
    out.name = deviceProfile.name + " (Emulated)";
    out.source = deviceProfile.source;
    out.category = DeviceCategory::ReferenceTarget;
    out.sourceType = deviceProfile.isValid() ? ProfileSourceType::TranslationPreset
                                             : ProfileSourceType::Empty;
    out.dualMono = deviceProfile.dualMono;
    out.left = invertChannelCurveForEmulation(deviceProfile.left);
    if (deviceProfile.dualMono)
        out.right = invertChannelCurveForEmulation(deviceProfile.right);
    return out;
}

} // namespace openref
