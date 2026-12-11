#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "../PluginProcessor.h"

namespace kq
{
/** Floating panel with the controls of the selected band. */
class BandPanel : public juce::Component, private juce::Timer
{
public:
    explicit BandPanel (Processor& p);
    void setBand (int b);
    int getBand() const { return band; }
    void paint (juce::Graphics&) override;
    void resized() override;
    std::function<void()> onDelete;

private:
    void timerCallback() override;
    void updateVisibility();

    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;

    Processor& proc;
    int band = -1;
    juce::Slider freq, gain, q, slope;
    juce::Label freqL, gainL, qL, slopeL;
    juce::ComboBox shape, place;
    juce::TextButton power { "ON" }, del { "X" };
    std::unique_ptr<SA> freqA, gainA, qA, slopeA;
    std::unique_ptr<CA> shapeA, placeA;
    std::unique_ptr<BA> powerA;
    int lastShape = -1;
};
} // namespace kq
