#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace kq::theme
{
using juce::Colour;
inline const Colour bgTop      { 0xff15161b };
inline const Colour bgBottom   { 0xff0b0c0f };
inline const Colour panel      { 0xf01a1c22 };
inline const Colour panelEdge  { 0xff2c2f38 };
inline const Colour grid       { 0xff23262e };
inline const Colour gridStrong { 0xff30343e };
inline const Colour text       { 0xff9ba1ad };
inline const Colour textBright { 0xffe6e2d8 };
inline const Colour gold       { 0xffe8b64a };
inline const Colour goldLight  { 0xffffd98a };
inline const Colour goldDeep   { 0xffa8761e };
inline const Colour analyserPost { 0xff4a5568 };
inline const Colour analyserPre  { 0xff2b3240 };

inline Colour bandColour (int band)
{
    static const juce::uint32 c[] = { 0xffffc857, 0xffff8f5a, 0xffff6b8b, 0xffd884ff, 0xff8c9bff, 0xff59c3ff,
                                      0xff4fe0c0, 0xff9be36b, 0xffe8e06a, 0xffffa94d, 0xffff7aa8, 0xffb98cff };
    return Colour (c[band % 12]);
}

/** Draws a path with a soft multi-layer glow and a bright core. */
inline void glowStroke (juce::Graphics& g, const juce::Path& p, Colour c, float core = 1.6f, float strength = 1.0f)
{
    const float widths[] = { 12.0f, 7.0f, 4.0f };
    const float alphas[] = { 0.05f, 0.10f, 0.22f };
    for (int i = 0; i < 3; ++i)
    {
        g.setColour (c.withAlpha (alphas[i] * strength));
        g.strokePath (p, juce::PathStrokeType (widths[i], juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour (c.brighter (0.25f));
    g.strokePath (p, juce::PathStrokeType (core, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
    {
        setColour (juce::ComboBox::backgroundColourId, Colour (0xff121318));
        setColour (juce::ComboBox::outlineColourId, panelEdge);
        setColour (juce::ComboBox::textColourId, textBright);
        setColour (juce::ComboBox::arrowColourId, gold);
        setColour (juce::PopupMenu::backgroundColourId, Colour (0xff15161b));
        setColour (juce::PopupMenu::textColourId, textBright);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, goldDeep.withAlpha (0.55f));
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour (juce::Slider::textBoxTextColourId, textBright);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        setColour (juce::TextEditor::focusedOutlineColourId, gold.withAlpha (0.5f));
        setColour (juce::TextEditor::backgroundColourId, Colour (0xff121318));
        setColour (juce::TextEditor::textColourId, textBright);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::Label::textColourId, text);
        setColour (juce::TextButton::buttonColourId, Colour (0xff121318));
        setColour (juce::TextButton::buttonOnColourId, goldDeep);
        setColour (juce::TextButton::textColourOffId, text);
        setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s) override
    {
        auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (6.0f);
        const float radius = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f;
        const auto c = r.getCentre();
        const float ang = a0 + pos * (a1 - a0);

        // body
        juce::ColourGradient body (Colour (0xff2a2c33), c.x, c.y - radius, Colour (0xff0f1013), c.x, c.y + radius, false);
        g.setGradientFill (body);
        g.fillEllipse (juce::Rectangle<float> (radius * 1.5f, radius * 1.5f).withCentre (c));
        g.setColour (panelEdge);
        g.drawEllipse (juce::Rectangle<float> (radius * 1.5f, radius * 1.5f).withCentre (c), 1.0f);

        // track
        juce::Path track; track.addCentredArc (c.x, c.y, radius, radius, 0, a0, a1, true);
        g.setColour (Colour (0xff262931));
        g.strokePath (track, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // value arc from centre for bipolar ranges
        const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
        const float from = bipolar ? a0 + (float) ((0.0 - s.getMinimum()) / (s.getMaximum() - s.getMinimum())) * (a1 - a0) : a0;
        juce::Path arc; arc.addCentredArc (c.x, c.y, radius, radius, 0, juce::jmin (from, ang), juce::jmax (from, ang), true);
        if (std::abs (ang - from) > 0.001f) glowStroke (g, arc, gold, 2.6f, 0.8f);

        // pointer
        juce::Path ptr; ptr.addRoundedRectangle (-1.2f, -radius * 0.72f, 2.4f, radius * 0.38f, 1.2f);
        g.setColour (goldLight);
        g.fillPath (ptr, juce::AffineTransform::rotation (ang).translated (c.x, c.y));
    }

    void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box) override
    {
        auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
        g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (box.hasKeyboardFocus (true) ? gold.withAlpha (0.6f) : panelEdge);
        g.drawRoundedRectangle (r, 5.0f, 1.0f);
        juce::Path arrow;
        const float ax = (float) w - 12.0f, ay = (float) h * 0.5f;
        arrow.addTriangle (ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3);
        g.setColour (gold);
        g.fillPath (arrow);
    }

    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (juce::FontOptions (13.0f)); }
    juce::Font getPopupMenuFont() override { return juce::Font (juce::FontOptions (14.0f)); }
    juce::Font getLabelFont (juce::Label&) override { return juce::Font (juce::FontOptions (12.0f)); }
};
} // namespace kq::theme
