#pragma once

#include "ProfileModels.h"

namespace openref
{

class ProfileParser
{
public:
    struct ParseResult
    {
        bool ok = false;
        ProfileData profile;
        juce::String error;
    };

    static ParseResult parseFile(const juce::File& file);
    static ParseResult parseText(const juce::String& text,
                                 const juce::String& nameHint = "Imported Profile",
                                 const juce::String& extHint = "txt");

    static ParseResult parseEqualizerApo(const juce::String& text,
                                         const juce::String& name = "ParametricEQ Profile");
    static ParseResult parseGraphicEq(const juce::String& text,
                                      const juce::String& name = "GraphicEQ Profile");
    static ParseResult parseAutoEqCsv(const juce::String& text,
                                      const juce::String& name = "AutoEq CSV Profile");
    static ParseResult parseWavIR(const juce::File& file,
                                  const juce::String& nameHint = {});

    static void mergeCsvWithParametricEq(ProfileData& peqProfile, const ProfileData& csvProfile);
};

} // namespace openref
