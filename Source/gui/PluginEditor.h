#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "../PluginProcessor.h"
#include "Theme.h"
#include "Widgets.h"
#include "EqGraph.h"
#include "BandPanel.h"
#include "Logo.h"

namespace kq
{
/** Output level meter (two bars with peak read-out), on the right edge of the display. */
class LevelMeter : public juce::Component, private juce::Timer
{
public:
    explicit LevelMeter (Processor& p) : proc (p) { startTimerHz (30); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { hold = -100.0f; }
private:
    void timerCallback() override;
    Processor& proc;
    float level[2] { -100.0f, -100.0f }, hold = -100.0f;
};

/** Panel that pops up over the output read-out: gain knob, pan, polarity. */
class OutputPanel : public juce::Component
{
public:
    explicit OutputPanel (Processor& p);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    juce::Slider gain, pan;
    FlatButton invert { "phase", [] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
                        { g.setColour (c); g.setFont (juce::Font (juce::FontOptions (15.0f))); g.drawText (juce::CharPointer_UTF8 ("\xc3\x98"), r, juce::Justification::centred); } };
    FlatButton autoGain { "A" }, panMode { "L/R" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> gainA, panA;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> invA;
};

class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor (Processor&);
    ~Editor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    EqGraph& getGraph() { return graph; }

private:
    void timerCallback() override;
    void layoutPanel();
    void undo();
    void redo();
    void restore (const juce::String& xml);
    juce::String currentState() const;
    void toggleAB();
    void copyAB();
    void loadPreset (int index);
    void showHelp();
    void showModeMenu();
    void showAnalyzerMenu();

    Processor& proc;
    theme::LookAndFeel laf;
    Logo logo;
    EqGraph graph;
    BandPanel panel;
    LevelMeter meter;
    OutputPanel outPanel;
    int panelBand = -1;

    // top bar
    FlatButton undoB { "undo", [] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c) { g.setColour (c); g.strokePath (icon::undo (r, false), juce::PathStrokeType (1.4f)); } };
    FlatButton redoB { "redo", [] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c) { g.setColour (c); g.strokePath (icon::undo (r, true), juce::PathStrokeType (1.4f)); } };
    FlatButton abB { "A/B" }, copyB { "Copy" };
    FlatButton prevB { "prev", [] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c) { g.setColour (c); g.strokePath (icon::chevron (r, true), juce::PathStrokeType (1.6f)); } };
    FlatButton nextB { "next", [] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c) { g.setColour (c); g.strokePath (icon::chevron (r, false), juce::PathStrokeType (1.6f)); } };
    FlatButton presetB { "Default Setting" }, helpB { "Help" };
    FlatButton fullB { "full", [] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c) { g.setColour (c); g.strokePath (icon::fullScreen (r), juce::PathStrokeType (1.5f)); } };

    // bottom bar
    FlatButton midiB { "MIDI Learn" }, modeB { "Zero Latency" }, nameB { "Kolektyw Q" }, analyzerB { "Analyzer:  Pre+Post" };
    FlatButton charB { "character", [] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c) { g.setColour (c); g.strokePath (icon::character (r), juce::PathStrokeType (1.3f)); } };
    FlatButton bypassB { "bypass", [] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c) { g.setColour (c); g.strokePath (icon::bypass (r), juce::PathStrokeType (1.3f)); } };
    std::unique_ptr<DragValue> scaleV, outV;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassA;

    // state: undo history and A/B
    juce::StringArray history; int historyPos = -1; juce::String lastState;
    bool restoring = false;
    juce::String slot[2]; int activeSlot = 0;
    int presetIndex = 0;
    juce::Rectangle<int> windowedBounds;
    bool fullScreen = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Editor)
};
} // namespace kq
