#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "../PluginProcessor.h"
#include "Theme.h"
#include "EqGraph.h"
#include "BandPanel.h"
#include "Logo.h"

namespace kq
{
class Editor : public juce::AudioProcessorEditor
{
public:
    explicit Editor (Processor&);
    ~Editor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    EqGraph& getGraph() { return graph; }

private:
    void layoutPanel();

    Processor& proc;
    theme::LookAndFeel laf;
    Logo logo;
    EqGraph graph;
    BandPanel panel;
    juce::ComboBox mode, analyser, range;
    juce::Slider outGain;
    juce::Label outLabel;
    juce::TextButton bypass { "BYPASS" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outA;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassA;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Editor)
};
} // namespace kq
