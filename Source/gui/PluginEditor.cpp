#include "PluginEditor.h"

namespace kq
{
namespace { constexpr int kTop = 36, kBottom = 28, kMeterW = 22; }

// ---------------------------------------------------------------- meter

void LevelMeter::timerCallback()
{
    for (int c = 0; c < 2; ++c)
    {
        const float pk = proc.peak[(size_t) c].exchange (0.0f);
        const float db = juce::Decibels::gainToDecibels (pk, -100.0f);
        level[c] = db > level[c] ? db : juce::jmax (-100.0f, level[c] - 1.2f);
        hold = juce::jmax (hold, db);
    }
    repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.fillAll (juce::Colour (0xff0e0f12));
    auto top = r.removeFromTop (22);
    g.setColour (hold > -0.1f ? juce::Colour (0xffff5a4a) : theme::text);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText (hold <= -99.0f ? "-inf" : juce::String (juce::roundToInt (hold)), top, juce::Justification::centred);
    r = r.reduced (4, 4);
    const float bw = (r.getWidth() - 2) / 2;
    for (int c = 0; c < 2; ++c)
    {
        auto bar = juce::Rectangle<float> (r.getX() + c * (bw + 2), r.getY(), bw, r.getHeight());
        g.setColour (juce::Colour (0xff1c1e24));
        g.fillRoundedRectangle (bar, 1.5f);
        const float norm = juce::jlimit (0.0f, 1.0f, (level[c] + 60.0f) / 66.0f);   // -60 .. +6 dB
        auto fill = bar.withTrimmedTop (bar.getHeight() * (1.0f - norm));
        g.setGradientFill (juce::ColourGradient (theme::goldLight, 0, bar.getY(), theme::goldDeep, 0, bar.getBottom(), false));
        g.fillRoundedRectangle (fill, 1.5f);
    }
}

// ---------------------------------------------------------------- output panel

OutputPanel::OutputPanel (Processor& p)
{
    gain.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    gain.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    gain.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    gain.setDoubleClickReturnValue (true, 0.0);
    gain.setTooltip ("Output gain");
    pan.setSliderStyle (juce::Slider::LinearHorizontal);
    pan.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    pan.setDoubleClickReturnValue (true, 0.0);
    pan.setColour (juce::Slider::trackColourId, theme::gold.withAlpha (0.0f));
    pan.setColour (juce::Slider::backgroundColourId, juce::Colour (0xff2a2c33));
    pan.setColour (juce::Slider::thumbColourId, theme::goldLight);
    addAndMakeVisible (gain);
    addAndMakeVisible (pan);
    gainA = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (p.apvts, id::outGain, gain);
    panA = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (p.apvts, id::outPan, pan);
    invert.setClickingTogglesState (true);
    invA = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, id::phaseInv, invert);
    addAndMakeVisible (invert);
    autoGain.setEnabled (false);          // not implemented yet
    autoGain.setTooltip ("Auto gain (coming)");
    addAndMakeVisible (autoGain);
    panMode.setEnabled (false);
    panMode.fontSize = 11.0f;
    addAndMakeVisible (panMode);
}

void OutputPanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1);
    g.setColour (juce::Colours::black.withAlpha (0.4f));
    g.fillRoundedRectangle (r.translated (0, 2), 10);
    g.setColour (juce::Colour (0xf41b1d22));
    g.fillRoundedRectangle (r, 10);
    g.setColour (juce::Colour (0xff34373f));
    g.drawRoundedRectangle (r, 10, 1);
}

void OutputPanel::resized()
{
    auto r = getLocalBounds().reduced (8);
    gain.setBounds (r.removeFromTop (96).withSizeKeepingCentre (96, 96));
    panMode.setBounds (getWidth() - 34, 86, 30, 14);
    r.removeFromTop (6);
    pan.setBounds (r.removeFromTop (18).reduced (6, 0));
    r.removeFromTop (8);
    const int w = r.getWidth() / 3;
    auto row = r.removeFromTop (24);
    invert.setBounds (row.removeFromLeft (w));
    autoGain.setBounds (row.removeFromLeft (w));
}

// ---------------------------------------------------------------- editor

Editor::Editor (Processor& p) : AudioProcessorEditor (p), proc (p), graph (p), panel (p), meter (p), outPanel (p)
{
    setLookAndFeel (&laf);
    addAndMakeVisible (logo);
    addAndMakeVisible (graph);
    addAndMakeVisible (meter);
    addChildComponent (panel);
    addChildComponent (outPanel);

    // bottom band panel follows the selected band (as in Pro-Q 4)
    graph.onSelectionChanged = [this] (int b)
    {
        if (b != panelBand) { panelBand = b; panel.setBand (b); layoutPanel(); }
    };
    graph.onFrame = [this]
    {
        if (panelBand >= 0 && proc.apvts.getRawParameterValue (id::used (panelBand))->load() < 0.5f) { panelBand = -1; panel.setBand (-1); }
        if (panelBand >= 0) layoutPanel();
        // band panel is see-through while the cursor is elsewhere, solid under the cursor
        const bool over = panel.isVisible() && (panel.getBounds().contains (getMouseXYRelative()) || panel.isMouseButtonDown (true));
        const float target = over ? 1.0f : 0.4f, a = panel.getAlpha();
        if (std::abs (a - target) > 0.005f) panel.setAlpha (a + (target - a) * 0.25f);
    };
    graph.onTogglePanel = [this] (int b)
    {
        if (panelBand == b) { panelBand = -1; panel.setBand (-1); return; }
        panelBand = b; panel.setBand (b); layoutPanel();
    };
    graph.onUndo = [this] { undo(); };
    graph.onRedo = [this] { redo(); };
    panel.onDelete = [this]
    {
        const int b = panel.getBand();
        if (b < 0) return;
        if (auto* prm = proc.apvts.getParameter (id::used (b))) prm->setValueNotifyingHost (0.0f);
        panelBand = -1; panel.setBand (-1);
        graph.setSelected (-1);
    };

    // top bar
    for (auto* b : { &undoB, &redoB, &abB, &copyB, &prevB, &nextB, &presetB, &helpB, &fullB })
        addAndMakeVisible (*b);
    undoB.onClick = [this] { undo(); };
    redoB.onClick = [this] { redo(); };
    undoB.setTooltip ("Undo"); redoB.setTooltip ("Redo");
    abB.painter = [this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour)
    {
        g.setFont (juce::Font (juce::FontOptions (14.0f)));
        juce::AttributedString s;
        s.append ("A", g.getCurrentFont(), activeSlot == 0 ? theme::textBright : theme::text.withAlpha (0.6f));
        s.append ("/", g.getCurrentFont(), theme::text.withAlpha (0.6f));
        s.append ("B", g.getCurrentFont(), activeSlot == 1 ? theme::textBright : theme::text.withAlpha (0.6f));
        s.setJustification (juce::Justification::centred);
        s.draw (g, r);
    };
    abB.onClick = [this] { toggleAB(); };
    abB.setTooltip ("Switch between A and B");
    copyB.onClick = [this] { copyAB(); };
    copyB.setTooltip ("Copy the active setting to the other slot");
    prevB.onClick = [this] { loadPreset ((presetIndex + 3) % 4); };
    nextB.onClick = [this] { loadPreset ((presetIndex + 1) % 4); };
    presetB.normal = theme::textBright.withAlpha (0.8f);
    presetB.onClick = [this]
    {
        juce::PopupMenu m;
        const char* names[] = { "Default Setting", "Low Cut 80 Hz", "Vocal Presence", "Air" };
        for (int i = 0; i < 4; ++i) m.addItem (i + 1, names[i], true, i == presetIndex);
        juce::Component::SafePointer<Editor> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetB), [safe] (int r) { if (safe && r > 0) safe->loadPreset (r - 1); });
    };
    helpB.normal = theme::textBright.withAlpha (0.8f);
    helpB.onClick = [this] { showHelp(); };
    fullB.onClick = [this]
    {
        if (! fullScreen)
        {
            windowedBounds = getBounds();
            if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
            {
                const auto a = d->userArea;
                setSize (juce::jmin (2400, a.getWidth()), juce::jmin (1400, a.getHeight() - 40));
            }
        }
        else setSize (windowedBounds.getWidth(), windowedBounds.getHeight());
        fullScreen = ! fullScreen;
    };
    fullB.setTooltip ("Full screen");

    // bottom bar
    for (auto* b : { &midiB, &modeB, &nameB, &analyzerB, &charB, &bypassB })
        addAndMakeVisible (*b);
    midiB.setEnabled (false);
    midiB.setTooltip ("MIDI Learn (coming)");
    modeB.normal = theme::textBright.withAlpha (0.85f);
    modeB.onClick = [this] { showModeMenu(); };
    nameB.normal = theme::textBright.withAlpha (0.85f);
    nameB.setTooltip ("Instance list (coming)");
    analyzerB.normal = theme::textBright.withAlpha (0.85f);
    analyzerB.onClick = [this] { showAnalyzerMenu(); };
    charB.setEnabled (false);
    charB.setTooltip ("Character: Clean");
    bypassB.setClickingTogglesState (true);
    bypassB.onColour = juce::Colour (0xffff6a5a);
    bypassB.setTooltip ("Bypass");
    bypassA = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, id::bypass, bypassB);

    auto* scaleP = proc.apvts.getParameter (id::gainScale);
    auto* outP = proc.apvts.getParameter (id::outGain);
    scaleV = std::make_unique<DragValue> (*scaleP, 100.0f, [] (float v) { return juce::String (juce::roundToInt (v)) + "%"; }, 1.0f);
    outV = std::make_unique<DragValue> (*outP, 0.0f, [] (float v) { return (v > 0.05f ? "+" : "") + juce::String (v, 1) + " dB"; }, 4.0f);
    scaleV->setTooltip ("Gain scale");
    outV->setTooltip ("Output gain");
    outV->onHover = [this] { outPanel.setVisible (true); outPanel.toFront (false); };
    addAndMakeVisible (*scaleV);
    addAndMakeVisible (*outV);

    analyzerB.setButtonText ("Analyzer:  Pre+Post");
    lastState = currentState();
    history.add (lastState); historyPos = 0;
    slot[0] = lastState;

    setResizable (true, true);
    setResizeLimits (720, 480, 2400, 1400);
    setSize (880, 640);
    startTimerHz (5);
}

Editor::~Editor() { setLookAndFeel (nullptr); }

void Editor::paint (juce::Graphics& g)
{
    g.fillAll (theme::bgBottom);
    auto top = getLocalBounds().removeFromTop (kTop).toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1d1f25), 0, 0, juce::Colour (0xff15161b), 0, top.getBottom(), false));
    g.fillRect (top);
    // logo plate with a soft curved edge
    juce::Path plate;
    plate.startNewSubPath (0, 0);
    plate.lineTo (240, 0);
    plate.cubicTo (270, 0, 262, top.getBottom(), 300, top.getBottom());
    plate.lineTo (0, top.getBottom());
    plate.closeSubPath();
    g.setColour (juce::Colour (0xff23252c));
    g.fillPath (plate);
    g.setColour (theme::gold.withAlpha (0.18f));
    g.drawHorizontalLine (kTop - 1, 0, (float) getWidth());
    // version next to the logo
    g.setColour (theme::gold.withAlpha (0.75f));
    g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    g.drawText ("v" KQ_VERSION, juce::Rectangle<int> (logo.getRight() - 62, 0, 60, kTop), juce::Justification::centredRight);

    auto bottom = getLocalBounds().removeFromBottom (kBottom).toFloat();
    g.setColour (juce::Colour (0xff15161b));
    g.fillRect (bottom);
    g.setColour (juce::Colour (0xff2a2c33));
    g.drawHorizontalLine (getHeight() - kBottom, 0, (float) getWidth());
    // centre tab behind the instance name
    const auto nb = nameB.getBounds().toFloat();
    juce::Path tab;
    tab.startNewSubPath (nb.getX() - 18, bottom.getBottom());
    tab.cubicTo (nb.getX() - 6, bottom.getBottom(), nb.getX() - 8, bottom.getY() + 2, nb.getX() + 6, bottom.getY() + 2);
    tab.lineTo (nb.getRight() - 6, bottom.getY() + 2);
    tab.cubicTo (nb.getRight() + 8, bottom.getY() + 2, nb.getRight() + 6, bottom.getBottom(), nb.getRight() + 18, bottom.getBottom());
    g.setColour (juce::Colour (0xff1f2127));
    g.fillPath (tab);
    g.setColour (juce::Colour (0xff34373f));
    g.strokePath (tab, juce::PathStrokeType (1.0f));
    // separators around the gain scale / output block
    g.setColour (juce::Colour (0xff2a2c33));
    g.drawVerticalLine (scaleV->getX() - 4, bottom.getY() + 5, bottom.getBottom() - 5);
}

void Editor::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (kTop);
    logo.setBounds (top.removeFromLeft (230).reduced (10, 3));
    fullB.setBounds (top.removeFromRight (40));
    helpB.setBounds (top.removeFromRight (60));
    top.removeFromRight (20);
    const int presetW = juce::jmin (420, top.getWidth() - 230);
    auto preset = top.removeFromRight (presetW);
    prevB.setBounds (preset.removeFromLeft (30));
    nextB.setBounds (preset.removeFromRight (30));
    presetB.setBounds (preset);
    top.removeFromLeft (10);
    undoB.setBounds (top.removeFromLeft (30));
    top.removeFromLeft (4);
    redoB.setBounds (top.removeFromLeft (30));
    top.removeFromLeft (20);
    abB.setBounds (top.removeFromLeft (36));
    copyB.setBounds (top.removeFromLeft (44));

    auto bottom = r.removeFromBottom (kBottom);
    bottom.removeFromRight (20);                 // resize corner
    outV->setBounds (bottom.removeFromRight (64));
    scaleV->setBounds (bottom.removeFromRight (50));
    bottom.removeFromRight (8);
    bypassB.setBounds (bottom.removeFromRight (34));
    charB.setBounds (bottom.removeFromRight (40));
    bottom.removeFromLeft (8);
    midiB.setBounds (bottom.removeFromLeft (90));
    modeB.setBounds (bottom.removeFromLeft (150));
    analyzerB.setBounds (bottom.removeFromRight (170));
    nameB.setBounds (bottom.withSizeKeepingCentre (juce::jmin (200, bottom.getWidth() - 40), bottom.getHeight()));
    midiB.just = juce::Justification::centredLeft;

    meter.setBounds (r.removeFromRight (kMeterW));
    graph.setBounds (r);
    outPanel.setBounds (outV->getRight() - 150, getHeight() - kBottom - 190, 150, 186);
    layoutPanel();
}

void Editor::layoutPanel()
{
    const auto g = graph.getBounds();
    const int w = juce::jmin (640, g.getWidth() - EqGraph::kScaleW - 12), h = BandPanel::kHeight;
    const int cx = panelBand >= 0 ? g.getX() + (int) graph.nodeX (panelBand) : g.getCentreX();
    const int x = juce::jlimit (g.getX() + 6, g.getRight() - EqGraph::kScaleW - w, cx - w / 2);
    const juce::Rectangle<int> r (x, g.getBottom() - h - 26, w, h);
    if (panel.getBounds() != r) panel.setBounds (r);
}

// ---------------------------------------------------------------- state / undo / A-B / presets

juce::String Editor::currentState() const
{
    return proc.apvts.copyState().toXmlString (juce::XmlElement::TextFormat().singleLine());
}

void Editor::restore (const juce::String& xml)
{
    if (auto x = juce::parseXML (xml))
    {
        restoring = true;
        proc.apvts.replaceState (juce::ValueTree::fromXml (*x));
        lastState = xml;
        restoring = false;
        graph.refreshCurves();
        graph.repaint();
    }
}

void Editor::timerCallback()
{
    // output panel stays while the mouse is over it or over the read-out
    if (outPanel.isVisible())
    {
        const auto m = getMouseXYRelative();
        if (! outPanel.getBounds().expanded (10).contains (m) && ! outV->getBounds().expanded (4).contains (m)
            && ! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown())
            outPanel.setVisible (false);
    }
    // undo history: snapshot whenever the state settled after a change
    if (juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()) return;
    const auto s = currentState();
    if (s == lastState) return;
    lastState = s;
    while (history.size() > historyPos + 1) history.remove (history.size() - 1);
    history.add (s);
    if (history.size() > 100) history.remove (0);
    historyPos = history.size() - 1;
}

void Editor::undo()
{
    timerCallback();       // record a pending change first
    if (historyPos <= 0) return;
    restore (history[--historyPos]);
}

void Editor::redo()
{
    if (historyPos + 1 >= history.size()) return;
    restore (history[++historyPos]);
}

void Editor::toggleAB()
{
    slot[activeSlot] = currentState();
    activeSlot ^= 1;
    if (slot[activeSlot].isEmpty()) slot[activeSlot] = slot[activeSlot ^ 1];
    restore (slot[activeSlot]);
    abB.repaint();
}

void Editor::copyAB()
{
    slot[activeSlot ^ 1] = currentState();
}

void Editor::loadPreset (int index)
{
    presetIndex = index;
    const char* names[] = { "Default Setting", "Low Cut 80 Hz", "Vocal Presence", "Air" };
    presetB.setButtonText (names[index]);
    presetB.repaint();
    for (auto* prm : proc.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
            r->setValueNotifyingHost (r->getDefaultValue());
    auto set = [this] (const juce::String& pid, float v)
    {
        if (auto* prm = proc.apvts.getParameter (pid)) prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    };
    auto band = [&] (int b, Shape s, float f, float g, float q, float slope = 12.0f)
    {
        set (id::shape (b), (float) (int) s); set (id::freq (b), f); set (id::gain (b), g); set (id::q (b), q);
        set (id::slope (b), slope); set (id::used (b), 1.0f);
    };
    if (index == 1) band (0, Shape::LowCut, 80.0f, 0.0f, 0.707f, 12.0f);
    if (index == 2)
    {
        band (0, Shape::LowCut, 100.0f, 0.0f, 0.707f, 24.0f);
        band (1, Shape::Bell, 300.0f, -2.0f, 1.2f);
        band (2, Shape::Bell, 3000.0f, 2.5f, 0.9f);
        band (3, Shape::HighShelf, 10000.0f, 2.0f, 0.7f);
    }
    if (index == 3) band (0, Shape::HighShelf, 12000.0f, 3.0f, 0.7f);
    graph.setSelected (-1);
    graph.refreshCurves();
}

void Editor::showHelp()
{
    juce::PopupMenu m;
    m.addSectionHeader ("Kolektyw Q v" KQ_VERSION);
    const char* lines[] = {
        "Click empty space: new band (Alt: dynamic)",
        "Double-click empty space: new band",
        "Drag empty space: select several bands",
        "Cmd+click: add to selection   Shift+click: range",
        "Drag node: frequency + gain   Shift: fine",
        "Alt+drag: lock to one axis   Cmd+drag: Q",
        "Wheel: Q (cuts: slope)   Cmd+wheel: gain",
        "Alt+wheel: dynamic range",
        "Alt+click: band on/off   Cmd+Alt+click: shape",
        "Alt+Shift+click: slope",
        "Double-click node or value: type a value (Tab = next)",
        "Values: 2k, A4, C#2+13, 2x, 50%",
        "Cmd+C / Cmd+V: copy / paste bands",
        "Cmd+Z / Cmd+Shift+Z: undo / redo",
        "Delete: remove selected bands" };
    for (auto* l : lines) m.addItem (l, false, false, nullptr);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&helpB));
}

void Editor::showModeMenu()
{
    juce::PopupMenu m;
    m.addItem (1, "Zero Latency", true, true);
    m.addItem (2, "Natural Phase (coming)", false, false);
    m.addItem (3, "Linear Phase (coming)", false, false);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&modeB));
}

void Editor::showAnalyzerMenu()
{
    juce::PopupMenu m;
    const char* names[] = { "Off", "Post", "Pre+Post" };
    for (int i = 0; i < 3; ++i) m.addItem (i + 1, names[i], true, (int) graph.getAnalyserMode() == i);
    juce::Component::SafePointer<Editor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&analyzerB), [safe, names] (int r)
    {
        if (safe == nullptr || r == 0) return;
        safe->graph.setAnalyserMode ((EqGraph::AnalyserMode) (r - 1));
        safe->analyzerB.setButtonText (juce::String ("Analyzer:  ") + names[r - 1]);
        safe->analyzerB.repaint();
    });
}
} // namespace kq
