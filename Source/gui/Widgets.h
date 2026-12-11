#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Theme.h"

namespace kq
{
/** Flat button drawn by a lambda (icons and plain-text buttons of the top and bottom bars). */
class FlatButton : public juce::Button
{
public:
    using Painter = std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)>;
    FlatButton (const juce::String& name, Painter p = {}) : juce::Button (name), painter (std::move (p)) {}
    juce::Colour normal = theme::text, onColour = theme::gold;
    float fontSize = 13.5f;
    juce::Justification just = juce::Justification::centred;

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto c = getToggleState() ? onColour : normal;
        if (! isEnabled()) c = c.withAlpha (0.35f);
        else if (over || down) c = c.brighter (0.5f);
        auto r = getLocalBounds().toFloat();
        if (painter) { painter (g, r, c); return; }
        g.setColour (c);
        g.setFont (juce::Font (juce::FontOptions (fontSize)));
        g.drawText (getButtonText(), r, just);
    }
    Painter painter;
};

/** Text read-out of a parameter: drag vertically to change, double-click to reset. */
class DragValue : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    DragValue (juce::RangedAudioParameter& p, float defaultValue, std::function<juce::String (float)> fmt, float pixelsPerUnit)
        : param (p), def (defaultValue), format (std::move (fmt)), ppu (pixelsPerUnit)
    {
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        startTimerHz (15);
    }
    std::function<void()> onHover;
    bool highlight = false;

    void paint (juce::Graphics& g) override
    {
        if (highlight)
        {
            g.setColour (juce::Colour (0xff2a2c34));
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1), 3);
        }
        g.setColour (isMouseOverOrDragging() ? theme::textBright : theme::textBright.withAlpha (0.85f));
        g.setFont (juce::Font (juce::FontOptions (13.5f)));
        g.drawText (format (current()), getLocalBounds(), juce::Justification::centred);
    }
    void mouseEnter (const juce::MouseEvent&) override { if (onHover) onHover(); repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override { start = current(); param.beginChangeGesture(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float fine = e.mods.isShiftDown() ? 0.1f : 1.0f;
        set (start - (float) e.getDistanceFromDragStartY() / ppu * fine);
    }
    void mouseUp (const juce::MouseEvent&) override { param.endChangeGesture(); }
    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        param.beginChangeGesture(); set (def); param.endChangeGesture();
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const float fine = e.mods.isShiftDown() ? 0.1f : 1.0f;
        param.beginChangeGesture(); set (current() + w.deltaY * 40.0f / ppu * fine); param.endChangeGesture();
    }

private:
    float current() const { return param.convertFrom0to1 (param.getValue()); }
    void set (float v) { param.setValueNotifyingHost (param.convertTo0to1 (param.getNormalisableRange().snapToLegalValue (v))); repaint(); }
    void timerCallback() override
    {
        const float v = param.getValue();
        if (v != last) { last = v; repaint(); }
    }
    juce::RangedAudioParameter& param;
    float def, start = 0, last = -1;
    std::function<juce::String (float)> format;
    float ppu;
};

/** Small vector icons (own drawings). */
namespace icon
{
inline juce::Path power (juce::Rectangle<float> r)
{
    juce::Path p;
    const auto c = r.getCentre();
    const float rad = juce::jmin (r.getWidth(), r.getHeight()) * 0.36f;
    p.addCentredArc (c.x, c.y, rad, rad, 0, 0.6f, juce::MathConstants<float>::twoPi - 0.6f, true);
    p.startNewSubPath (c.x, c.y - rad * 1.25f);
    p.lineTo (c.x, c.y - rad * 0.2f);
    return p;
}
inline juce::Path headphones (juce::Rectangle<float> r)
{
    juce::Path p;
    const auto c = r.getCentre();
    const float rad = juce::jmin (r.getWidth(), r.getHeight()) * 0.36f;
    p.addCentredArc (c.x, c.y + rad * 0.2f, rad, rad, 0, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
    p.addRoundedRectangle (c.x - rad - 1.0f, c.y + rad * 0.1f, rad * 0.55f, rad * 0.9f, 1.0f);
    p.addRoundedRectangle (c.x + rad * 0.45f + 1.0f, c.y + rad * 0.1f, rad * 0.55f, rad * 0.9f, 1.0f);
    return p;
}
inline juce::Path cross (juce::Rectangle<float> r)
{
    juce::Path p;
    auto s = r.withSizeKeepingCentre (r.getHeight() * 0.45f, r.getHeight() * 0.45f);
    p.startNewSubPath (s.getTopLeft()); p.lineTo (s.getBottomRight());
    p.startNewSubPath (s.getTopRight()); p.lineTo (s.getBottomLeft());
    return p;
}
inline juce::Path chevronDown (juce::Rectangle<float> r)
{
    juce::Path p;
    auto s = r.withSizeKeepingCentre (r.getHeight() * 0.5f, r.getHeight() * 0.28f);
    p.startNewSubPath (s.getTopLeft()); p.lineTo (s.getCentreX(), s.getBottom()); p.lineTo (s.getTopRight());
    return p;
}
inline juce::Path chevron (juce::Rectangle<float> r, bool left)
{
    juce::Path p;
    auto s = r.withSizeKeepingCentre (r.getHeight() * 0.25f, r.getHeight() * 0.5f);
    if (left) { p.startNewSubPath (s.getTopRight()); p.lineTo (s.getX(), s.getCentreY()); p.lineTo (s.getBottomRight()); }
    else      { p.startNewSubPath (s.getTopLeft()); p.lineTo (s.getRight(), s.getCentreY()); p.lineTo (s.getBottomLeft()); }
    return p;
}
inline juce::Path undo (juce::Rectangle<float> r, bool redo)
{
    juce::Path p;
    const auto c = r.getCentre();
    const float k = r.getHeight() * 0.2f;
    p.startNewSubPath (c.x + k * 1.2f, c.y + k * 1.1f);
    p.quadraticTo (c.x + k * 1.4f, c.y - k * 0.9f, c.x - k * 1.1f, c.y - k * 0.6f);
    p.startNewSubPath (c.x - k * 0.45f, c.y - k * 1.35f);
    p.lineTo (c.x - k * 1.1f, c.y - k * 0.6f);
    p.lineTo (c.x - k * 0.35f, c.y + k * 0.05f);
    if (redo) p.applyTransform (juce::AffineTransform::scale (-1.0f, 1.0f, c.x, c.y));
    return p;
}
inline juce::Path fullScreen (juce::Rectangle<float> r)
{
    juce::Path p;
    auto s = r.withSizeKeepingCentre (r.getHeight() * 0.5f, r.getHeight() * 0.5f);
    const float k = s.getWidth() * 0.32f;
    p.startNewSubPath (s.getX(), s.getY() + k); p.lineTo (s.getX(), s.getY()); p.lineTo (s.getX() + k, s.getY());
    p.startNewSubPath (s.getRight() - k, s.getY()); p.lineTo (s.getRight(), s.getY()); p.lineTo (s.getRight(), s.getY() + k);
    p.startNewSubPath (s.getRight(), s.getBottom() - k); p.lineTo (s.getRight(), s.getBottom()); p.lineTo (s.getRight() - k, s.getBottom());
    p.startNewSubPath (s.getX() + k, s.getBottom()); p.lineTo (s.getX(), s.getBottom()); p.lineTo (s.getX(), s.getBottom() - k);
    return p;
}
inline juce::Path piano (juce::Rectangle<float> r)
{
    juce::Path p;
    auto s = r.withSizeKeepingCentre (r.getHeight() * 0.6f, r.getHeight() * 0.5f);
    p.addRectangle (s);
    const float w = s.getWidth() / 3.0f;
    for (int i = 1; i < 3; ++i) { p.startNewSubPath (s.getX() + w * i, s.getCentreY()); p.lineTo (s.getX() + w * i, s.getBottom()); }
    for (int i = 0; i < 3; ++i) p.addRectangle (s.getX() + w * i + w * 0.62f, s.getY(), w * 0.5f, s.getHeight() * 0.55f);
    return p;
}
inline juce::Path character (juce::Rectangle<float> r)
{
    // a small half-dial (character / drive)
    juce::Path p;
    auto s = r.withSizeKeepingCentre (r.getHeight() * 0.55f, r.getHeight() * 0.55f);
    p.addCentredArc (s.getCentreX(), s.getBottom(), s.getWidth() * 0.5f, s.getHeight() * 0.8f, 0, -1.6f, 1.6f, true);
    p.startNewSubPath (s.getCentreX(), s.getBottom()); p.lineTo (s.getCentreX() + s.getWidth() * 0.2f, s.getY() + s.getHeight() * 0.35f);
    return p;
}
inline juce::Path bypass (juce::Rectangle<float> r)
{
    juce::Path p;
    auto s = r.withSizeKeepingCentre (r.getHeight() * 0.42f, r.getHeight() * 0.5f);
    p.addRectangle (s.withTrimmedTop (s.getHeight() * 0.35f));
    p.startNewSubPath (s.getX() - 1.5f, s.getY() + s.getHeight() * 0.18f); p.lineTo (s.getRight() + 1.5f, s.getY() + s.getHeight() * 0.18f);
    p.startNewSubPath (s.getCentreX(), s.getY()); p.lineTo (s.getCentreX(), s.getY() + s.getHeight() * 0.18f);
    return p;
}
inline juce::Path shape (int sh, juce::Rectangle<float> r)
{
    juce::Path p;
    auto s = r.withSizeKeepingCentre (r.getHeight() * 0.85f, r.getHeight() * 0.5f);
    const float x0 = s.getX(), x1 = s.getRight(), y0 = s.getY(), y1 = s.getBottom(), xm = s.getCentreX(), ym = s.getCentreY();
    switch (sh)
    {
        case 0: p.startNewSubPath (x0, y1); p.quadraticTo (xm - 2, y1, xm, y0); p.quadraticTo (xm + 2, y1, x1, y1); break;          // bell
        case 1: p.startNewSubPath (x0, y0); p.lineTo (xm - 3, y0); p.quadraticTo (xm, y0, xm + 3, y1); p.lineTo (x1, y1); break;  // low shelf
        case 2: p.startNewSubPath (x0 + 2, y1); p.quadraticTo (xm - 2, y0, xm + 1, y0); p.lineTo (x1, y0); break;                 // low cut
        case 3: p.startNewSubPath (x0, y1); p.lineTo (xm - 3, y1); p.quadraticTo (xm, y1, xm + 3, y0); p.lineTo (x1, y0); break;  // high shelf
        case 4: p.startNewSubPath (x0, y0); p.lineTo (xm - 1, y0); p.quadraticTo (xm + 2, y0, x1 - 2, y1); break;                 // high cut
        case 5: p.startNewSubPath (x0, y0); p.lineTo (xm - 2, y0); p.lineTo (xm, y1); p.lineTo (xm + 2, y0); p.lineTo (x1, y0); break; // notch
        case 6: p.startNewSubPath (x0, y1); p.quadraticTo (xm - 1, y0, xm, y0); p.quadraticTo (xm + 1, y0, x1, y1); break;        // band pass
        case 7: p.startNewSubPath (x0, y1); p.lineTo (xm - 4, y1); p.lineTo (xm + 4, y0); p.lineTo (x1, y0); break;               // tilt shelf
        case 8: p.startNewSubPath (x0, y1); p.lineTo (x1, y0); break;                                                            // flat tilt
        default: p.startNewSubPath (x0, ym); p.lineTo (xm - 3, ym); p.addEllipse (xm - 3, ym - 3, 6, 6); p.startNewSubPath (xm + 3, ym); p.lineTo (x1, ym); break; // all pass
    }
    return p;
}
} // namespace icon
} // namespace kq
