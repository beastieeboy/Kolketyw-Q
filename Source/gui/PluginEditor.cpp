#include "PluginEditor.h"

namespace kq
{
namespace { constexpr int kTop = 44, kBottom = 38; }

Editor::Editor (Processor& p) : AudioProcessorEditor (p), proc (p), graph (p), panel (p)
{
    setLookAndFeel (&laf);
    addAndMakeVisible (logo);
    addAndMakeVisible (graph);
    addChildComponent (panel);

    graph.onSelectionChanged = [this] (int b) { panel.setBand (b); layoutPanel(); };
    panel.onDelete = [this]
    {
        const int b = panel.getBand();
        if (b < 0) return;
        if (auto* prm = proc.apvts.getParameter (id::used (b))) prm->setValueNotifyingHost (0.0f);
        graph.setSelected (-1);
    };

    mode.addItem ("Zero Latency", 1);
    mode.setSelectedId (1, juce::dontSendNotification);
    mode.setTooltip ("Processing mode");
    addAndMakeVisible (mode);

    analyser.addItemList ({ "Analyzer: Off", "Analyzer: Post", "Analyzer: Pre+Post" }, 1);
    analyser.setSelectedId (2, juce::dontSendNotification);
    analyser.onChange = [this] { graph.setAnalyserMode ((EqGraph::AnalyserMode) (analyser.getSelectedId() - 1)); };
    addAndMakeVisible (analyser);

    range.addItemList ({ "3 dB", "6 dB", "12 dB", "30 dB" }, 1);
    range.setSelectedId (3, juce::dontSendNotification);
    range.onChange = [this]
    {
        const float r[] = { 3, 6, 12, 30 };
        graph.setDisplayRange (r[juce::jlimit (0, 3, range.getSelectedId() - 1)]);
    };
    addAndMakeVisible (range);

    outGain.setSliderStyle (juce::Slider::LinearHorizontal);
    outGain.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 18);
    outGain.setColour (juce::Slider::trackColourId, theme::gold);
    outGain.setColour (juce::Slider::thumbColourId, theme::goldLight);
    outGain.setColour (juce::Slider::backgroundColourId, theme::grid);
    outA = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, id::outGain, outGain);
    outGain.setDoubleClickReturnValue (true, 0.0);
    addAndMakeVisible (outGain);
    outLabel.setText ("OUTPUT", juce::dontSendNotification);
    outLabel.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
    outLabel.setColour (juce::Label::textColourId, theme::gold.withAlpha (0.8f));
    addAndMakeVisible (outLabel);

    bypass.setClickingTogglesState (true);
    bypassA = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, id::bypass, bypass);
    addAndMakeVisible (bypass);

    setResizable (true, true);
    setResizeLimits (760, 440, 2400, 1400);
    setSize (1000, 580);
}

Editor::~Editor() { setLookAndFeel (nullptr); }

void Editor::paint (juce::Graphics& g)
{
    g.fillAll (theme::bgBottom);
    auto top = getLocalBounds().removeFromTop (kTop).toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1b1d23), 0, 0, juce::Colour (0xff111216), 0, top.getBottom(), false));
    g.fillRect (top);
    g.setColour (theme::gold.withAlpha (0.25f));
    g.drawHorizontalLine (kTop - 1, 0, (float) getWidth());
    auto bottom = getLocalBounds().removeFromBottom (kBottom).toFloat();
    g.setColour (juce::Colour (0xff111216));
    g.fillRect (bottom);
    g.setColour (theme::gridStrong);
    g.drawHorizontalLine (getHeight() - kBottom, 0, (float) getWidth());
}

void Editor::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (kTop);
    logo.setBounds (top.removeFromLeft (220).reduced (12, 6));
    auto bottom = r.removeFromBottom (kBottom).reduced (10, 6);
    mode.setBounds (bottom.removeFromLeft (130));
    bottom.removeFromLeft (8);
    analyser.setBounds (bottom.removeFromLeft (150));
    bottom.removeFromLeft (8);
    range.setBounds (bottom.removeFromLeft (80));
    bypass.setBounds (bottom.removeFromRight (80));
    bottom.removeFromRight (12);
    outGain.setBounds (bottom.removeFromRight (200));
    outLabel.setBounds (bottom.removeFromRight (56));
    graph.setBounds (r);
    layoutPanel();
}

void Editor::layoutPanel()
{
    const auto g = graph.getBounds();
    const int w = juce::jmin (640, g.getWidth() - 20), h = BandPanel::kHeight;
    panel.setBounds (g.getCentreX() - w / 2, g.getBottom() - h - 24, w, h);
}
} // namespace kq
