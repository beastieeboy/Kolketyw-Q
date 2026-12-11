#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>

namespace kq
{
constexpr int kNumBands = 24;

enum class Shape : int { Bell = 0, LowShelf, LowCut, HighShelf, HighCut, Notch, BandPass, TiltShelf, FlatTilt, AllPass };
enum class Placement : int { Stereo = 0, Left, Right, Mid, Side };

inline const juce::StringArray& shapeNames()
{
    static const juce::StringArray s { "Bell", "Low Shelf", "Low Cut", "High Shelf", "High Cut",
                                       "Notch", "Band Pass", "Tilt Shelf", "Flat Tilt", "All Pass" };
    return s;
}
inline const juce::StringArray& placementNames()
{
    static const juce::StringArray s { "Stereo", "Left", "Right", "Mid", "Side" };
    return s;
}

inline bool shapeHasGain (Shape s)
{
    return s == Shape::Bell || s == Shape::LowShelf || s == Shape::HighShelf || s == Shape::TiltShelf || s == Shape::FlatTilt;
}
inline bool shapeHasDynamics (Shape s) { return shapeHasGain (s); }
inline bool shapeHasSlope (Shape s)
{
    return s == Shape::LowCut || s == Shape::HighCut || s == Shape::Notch || s == Shape::BandPass;
}

namespace id
{
inline juce::String band (int b, const char* p) { return "b" + juce::String (b + 1) + "_" + p; }
inline juce::String used (int b)      { return band (b, "used"); }
inline juce::String enabled (int b)   { return band (b, "enabled"); }
inline juce::String freq (int b)      { return band (b, "freq"); }
inline juce::String gain (int b)      { return band (b, "gain"); }
inline juce::String q (int b)         { return band (b, "q"); }
inline juce::String shape (int b)     { return band (b, "shape"); }
inline juce::String slope (int b)     { return band (b, "slope"); }
inline juce::String placement (int b) { return band (b, "place"); }
inline juce::String dynOn (int b)     { return band (b, "dyn"); }
inline juce::String dynThr (int b)    { return band (b, "dthr"); }
inline juce::String dynRange (int b)  { return band (b, "drange"); }
inline juce::String dynAtk (int b)    { return band (b, "datk"); }
inline juce::String dynRel (int b)    { return band (b, "drel"); }
inline const char* outGain   = "out_gain";
inline const char* gainScale = "gain_scale";
inline const char* bypass    = "bypass";
inline const char* outPan    = "out_pan";
inline const char* phaseInv  = "phase_inv";
}

// Frequency 10 Hz .. 30 kHz, logarithmic: f = 10 * 3000^raw
inline juce::NormalisableRange<float> freqRange()
{
    return { 10.0f, 30000.0f,
             [] (float, float, float v) { return 10.0f * std::pow (3000.0f, v); },
             [] (float, float, float f) { return std::log (f / 10.0f) / std::log (3000.0f); } };
}
// Q 0.025 .. 40, logarithmic: Q = 0.025 * 1600^raw
inline juce::NormalisableRange<float> qRange()
{
    return { 0.025f, 40.0f,
             [] (float, float, float v) { return 0.025f * std::pow (1600.0f, v); },
             [] (float, float, float q) { return std::log (q / 0.025f) / std::log (1600.0f); } };
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;
    for (int b = 0; b < kNumBands; ++b)
    {
        const String pre = "Band " + String (b + 1) + " ";
        auto grp = std::make_unique<AudioProcessorParameterGroup> ("band" + String (b + 1), pre.trim(), "|");
        grp->addChild (std::make_unique<AudioParameterBool> (ParameterID { id::used (b), 1 }, pre + "Used", false));
        grp->addChild (std::make_unique<AudioParameterBool> (ParameterID { id::enabled (b), 1 }, pre + "Enabled", true));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { id::freq (b), 1 }, pre + "Frequency", freqRange(), 1000.0f,
                        AudioParameterFloatAttributes().withLabel ("Hz")
                            .withStringFromValueFunction ([] (float v, int) { return v >= 1000.0f ? String (v / 1000.0f, 2) + " kHz" : String (v, 1) + " Hz"; })));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { id::gain (b), 1 }, pre + "Gain", NormalisableRange<float> (-30.0f, 30.0f), 0.0f,
                        AudioParameterFloatAttributes().withLabel ("dB")
                            .withStringFromValueFunction ([] (float v, int) { return (v > 0.0f ? "+" : "") + String (v, 2) + " dB"; })));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { id::q (b), 1 }, pre + "Q", qRange(), 1.0f,
                        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, v < 10.0f ? 3 : 2); })));
        grp->addChild (std::make_unique<AudioParameterChoice> (ParameterID { id::shape (b), 1 }, pre + "Shape", shapeNames(), 0));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { id::slope (b), 1 }, pre + "Slope", NormalisableRange<float> (6.0f, 48.0f, 0.1f), 12.0f,
                        AudioParameterFloatAttributes().withLabel ("dB/oct")
                            .withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB/oct"; })));
        grp->addChild (std::make_unique<AudioParameterChoice> (ParameterID { id::placement (b), 1 }, pre + "Stereo Placement", placementNames(), 0));
        auto msRange = [] (float lo, float hi, float centre) { NormalisableRange<float> r (lo, hi); r.setSkewForCentre (centre); return r; };
        grp->addChild (std::make_unique<AudioParameterBool> (ParameterID { id::dynOn (b), 1 }, pre + "Dynamic", false));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { id::dynThr (b), 1 }, pre + "Threshold", NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -24.0f,
                        AudioParameterFloatAttributes().withLabel ("dB")
                            .withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; })));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { id::dynRange (b), 1 }, pre + "Dynamic Range", NormalisableRange<float> (-30.0f, 30.0f, 0.01f), -6.0f,
                        AudioParameterFloatAttributes().withLabel ("dB")
                            .withStringFromValueFunction ([] (float v, int) { return (v > 0.0f ? "+" : "") + String (v, 1) + " dB"; })));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { id::dynAtk (b), 1 }, pre + "Attack", msRange (0.1f, 500.0f, 10.0f), 5.0f,
                        AudioParameterFloatAttributes().withLabel ("ms")
                            .withStringFromValueFunction ([] (float v, int) { return String (v, v < 10.0f ? 1 : 0) + " ms"; })));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { id::dynRel (b), 1 }, pre + "Release", msRange (1.0f, 5000.0f, 150.0f), 100.0f,
                        AudioParameterFloatAttributes().withLabel ("ms")
                            .withStringFromValueFunction ([] (float v, int) { return String (v, 0) + " ms"; })));
        layout.add (std::move (grp));
    }
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id::outGain, 1 }, "Output Gain", NormalisableRange<float> (-36.0f, 36.0f), 0.0f,
                                                        AudioParameterFloatAttributes().withLabel ("dB")
                                                            .withStringFromValueFunction ([] (float v, int) { return (v > 0.0f ? "+" : "") + String (v, 1) + " dB"; })));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id::gainScale, 1 }, "Gain Scale", NormalisableRange<float> (-200.0f, 200.0f), 100.0f,
                                                        AudioParameterFloatAttributes().withLabel ("%")));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { id::bypass, 1 }, "Bypass", false));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id::outPan, 1 }, "Output Pan", NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 0.0f,
                                                        AudioParameterFloatAttributes().withLabel ("%")));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { id::phaseInv, 1 }, "Phase Invert", false));
    return layout;
}
} // namespace kq
