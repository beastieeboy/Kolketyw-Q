#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace kq
{
/** Vector logo: a golden glowing "Q" ring with an EQ curve as its tail, and the word mark. */
class Logo : public juce::Component
{
public:
    void paint (juce::Graphics& g) override;
    static void drawMark (juce::Graphics& g, juce::Rectangle<float> area);
};
} // namespace kq
