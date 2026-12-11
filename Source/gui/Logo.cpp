#include "Logo.h"
#include "Theme.h"

namespace kq
{
void Logo::drawMark (juce::Graphics& g, juce::Rectangle<float> a)
{
    const float d = juce::jmin (a.getWidth(), a.getHeight());
    auto sq = juce::Rectangle<float> (d, d).withCentre (a.getCentre());
    const auto c = sq.getCentre();
    const float r = d * 0.36f;

    // ring, open at the lower right where the tail leaves
    juce::Path ring;
    ring.addCentredArc (c.x, c.y, r, r, 0.0f, 2.55f, 2.55f + juce::MathConstants<float>::twoPi * 0.86f, true);

    // tail: a small bell-curve swoosh (an EQ band) leaving the ring
    juce::Path tail;
    const float sx = c.x + r * 0.35f, sy = c.y + r * 0.35f;
    tail.startNewSubPath (sx, sy);
    tail.cubicTo (sx + r * 0.25f, sy + r * 0.05f, sx + r * 0.35f, sy + r * 0.75f, sx + r * 0.62f, sy + r * 0.72f);
    tail.cubicTo (sx + r * 0.85f, sy + r * 0.70f, sx + r * 0.95f, sy + r * 0.55f, sx + r * 1.12f, sy + r * 0.58f);

    const float w = juce::jmax (1.5f, d * 0.075f);
    for (auto* p : { &ring, &tail })
    {
        for (int i = 0; i < 3; ++i)
        {
            const float ww[] = { w * 4.0f, w * 2.4f, w * 1.5f };
            const float aa[] = { 0.07f, 0.14f, 0.28f };
            g.setColour (theme::gold.withAlpha (aa[i]));
            g.strokePath (*p, juce::PathStrokeType (ww[i], juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        juce::ColourGradient grad (theme::goldLight, c.x - r, c.y - r, theme::goldDeep, c.x + r, c.y + r, false);
        grad.addColour (0.5, theme::gold);
        g.setGradientFill (grad);
        g.strokePath (*p, juce::PathStrokeType (w, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    // spark at the tail end
    const juce::Point<float> tip (sx + r * 1.12f, sy + r * 0.58f);
    juce::ColourGradient spark (theme::goldLight.withAlpha (0.9f), tip.x, tip.y, theme::gold.withAlpha (0.0f), tip.x + w * 3.0f, tip.y, true);
    g.setGradientFill (spark);
    g.fillEllipse (juce::Rectangle<float> (w * 6.0f, w * 6.0f).withCentre (tip));
}

void Logo::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    const float h = b.getHeight();
    drawMark (g, b.removeFromLeft (h));
    b.removeFromLeft (h * 0.30f);

    juce::Font f (juce::FontOptions (h * 0.46f, juce::Font::bold));
    f.setExtraKerningFactor (0.18f);
    g.setFont (f);
    juce::ColourGradient grad (theme::goldLight, b.getX(), b.getY(), theme::goldDeep, b.getX(), b.getBottom(), false);
    g.setGradientFill (grad);
    g.drawText ("KOLEKTYW", b.removeFromTop (h * 0.62f), juce::Justification::bottomLeft, false);
    g.setColour (theme::text);
    juce::Font f2 (juce::FontOptions (h * 0.24f));
    f2.setExtraKerningFactor (0.45f);
    g.setFont (f2);
    g.drawText ("Q  EQUALIZER", b, juce::Justification::topLeft, false);
}
} // namespace kq
