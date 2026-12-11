#include "BandPanel.h"
#include "Theme.h"

namespace kq
{
BandPanel::BandPanel (Processor& p) : proc (p)
{
    auto setupKnob = [this] (juce::Slider& s, juce::Label& l, const char* name)
    {
        s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 16);
        s.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        s.setVelocityBasedMode (false);
        addAndMakeVisible (s);
        l.setText (name, juce::dontSendNotification);
        l.setJustificationType (juce::Justification::centred);
        l.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
        l.setColour (juce::Label::textColourId, theme::gold.withAlpha (0.8f));
        addAndMakeVisible (l);
    };
    setupKnob (freq, freqL, "FREQ");
    setupKnob (gain, gainL, "GAIN");
    setupKnob (q, qL, "Q");
    setupKnob (slope, slopeL, "SLOPE");
    shape.addItemList (shapeNames(), 1);
    place.addItemList (placementNames(), 1);
    addAndMakeVisible (shape);
    addAndMakeVisible (place);
    power.setClickingTogglesState (true);
    addAndMakeVisible (power);
    addAndMakeVisible (del);
    del.onClick = [this] { if (onDelete) onDelete(); };
    setVisible (false);
    startTimerHz (10);
}

void BandPanel::setBand (int b)
{
    freqA.reset(); gainA.reset(); qA.reset(); slopeA.reset(); shapeA.reset(); placeA.reset(); powerA.reset();
    band = b;
    if (b < 0) { setVisible (false); return; }
    auto& s = proc.apvts;
    freqA = std::make_unique<SA> (s, id::freq (b), freq);
    gainA = std::make_unique<SA> (s, id::gain (b), gain);
    qA = std::make_unique<SA> (s, id::q (b), q);
    slopeA = std::make_unique<SA> (s, id::slope (b), slope);
    shapeA = std::make_unique<CA> (s, id::shape (b), shape);
    placeA = std::make_unique<CA> (s, id::placement (b), place);
    powerA = std::make_unique<BA> (s, id::enabled (b), power);
    lastShape = -1;
    updateVisibility();
    setVisible (true);
    repaint();
}

void BandPanel::timerCallback() { if (band >= 0) updateVisibility(); }

void BandPanel::updateVisibility()
{
    const int sh = shape.getSelectedId() - 1;
    if (sh == lastShape) return;
    lastShape = sh;
    const auto s = (Shape) juce::jmax (0, sh);
    gain.setEnabled (shapeHasGain (s));
    gain.setAlpha (shapeHasGain (s) ? 1.0f : 0.3f);
    slope.setEnabled (shapeHasSlope (s));
    slope.setAlpha (shapeHasSlope (s) ? 1.0f : 0.3f);
    repaint();
}

void BandPanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (r.translated (0, 3), 10.0f);
    g.setColour (theme::panel);
    g.fillRoundedRectangle (r, 10.0f);
    const auto col = band >= 0 ? theme::bandColour (band) : theme::gold;
    g.setColour (col.withAlpha (0.55f));
    g.drawRoundedRectangle (r, 10.0f, 1.2f);
    g.setColour (col);
    g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
    g.drawText ("BAND " + juce::String (band + 1), juce::Rectangle<float> (12, 8, 80, 16), juce::Justification::left);
}

void BandPanel::resized()
{
    auto r = getLocalBounds().reduced (10, 8);
    auto left = r.removeFromLeft (120);
    left.removeFromTop (20);
    shape.setBounds (left.removeFromTop (24));
    left.removeFromTop (6);
    place.setBounds (left.removeFromTop (24));

    auto right = r.removeFromRight (40);
    power.setBounds (right.removeFromTop (30).reduced (2));
    right.removeFromTop (8);
    del.setBounds (right.removeFromTop (30).reduced (2));

    r.removeFromLeft (8);
    const int kw = r.getWidth() / 4;
    for (auto [s, l] : { std::pair { &freq, &freqL }, { &gain, &gainL }, { &q, &qL }, { &slope, &slopeL } })
    {
        auto c = r.removeFromLeft (kw);
        l->setBounds (c.removeFromTop (14));
        s->setBounds (c);
    }
}
} // namespace kq
