#include "EqGraph.h"
#include "Theme.h"
#include "Widgets.h"
#include <map>

namespace kq
{
namespace
{
constexpr double kFMin = 10.0, kFMax = 30000.0;
constexpr float kNodeR = 6.0f;
constexpr float kAnaMin = -96.0f, kAnaMax = 0.0f;
}

EqGraph::EqGraph (Processor& p) : proc (p)
{
    setWantsKeyboardFocus (true);
    entry.setJustification (juce::Justification::centred);
    entry.setFont (juce::Font (juce::FontOptions (13.0f)));
    entry.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff111216));
    entry.setColour (juce::TextEditor::outlineColourId, theme::gold.withAlpha (0.6f));
    entry.onReturnKey = [this] { commitEntry(); };
    entry.onEscapeKey = [this] { entry.setVisible (false); entryBand = -1; grabKeyboardFocus(); };
    entry.onFocusLost = [this] { if (entry.isVisible()) commitEntry(); };
    entry.onTextChange = [] {};
    addChildComponent (entry);
    struct TabKeys : juce::KeyListener
    {
        std::function<bool (bool)> onTab;
        bool keyPressed (const juce::KeyPress& k, juce::Component*) override
        {
            if (k.getKeyCode() == juce::KeyPress::tabKey) return onTab (k.getModifiers().isShiftDown());
            return false;
        }
    };
    auto tk = std::make_unique<TabKeys>();
    tk->onTab = [this] (bool back)
    {
        // Tab / Shift+Tab: commit and move to the next / previous value of the band
        const int b = entryBand; const Field f = entryField;
        if (b < 0) return false;
        applyText (b, f, entry.getText());
        const Field order[] = { Field::Freq, Field::Gain, Field::Q };
        int i = f == Field::Freq ? 0 : f == Field::Gain ? 1 : 2;
        const auto s = proc.readBand (b);
        for (int n = 0; n < 3; ++n)
        {
            i = (i + (back ? 2 : 1)) % 3;
            if (order[i] != Field::Gain || shapeHasGain (s.shape) || shapeHasSlope (s.shape)) break;
        }
        entry.setVisible (false);
        openEntry (b, order[i]);
        return true;
    };
    entryKeys = std::move (tk);
    entry.addKeyListener (entryKeys.get());
    preRing.assign ((size_t) fftSize, 0.0f);
    postRing.assign ((size_t) fftSize, 0.0f);
    fftBuf.assign ((size_t) fftSize * 2, 0.0f);
    pullBuf.assign ((size_t) AnalyserFifo::kSize, 0.0f);
    startTimerHz (50);
}

EqGraph::~EqGraph() { stopTimer(); entry.removeKeyListener (entryKeys.get()); }

void EqGraph::resized()
{
    const auto w = (size_t) juce::jmax (1, getWidth());
    totalDb.assign (w, 0.0f);
    for (auto& v : bandDb) v.assign (w, 0.0f);
    for (auto& v : bandRangeDb) v.assign (w, 0.0f);
    for (auto& v : bandPhase) v.assign (w, 0.0f);
    preDisplay.assign (w, kAnaMin);
    postDisplay.assign (w, kAnaMin);
    computeCurves();
}

float EqGraph::xForFreq (double f) const
{
    return (float) (getWidth() * std::log (f / kFMin) / std::log (kFMax / kFMin));
}
double EqGraph::freqForX (float x) const
{
    return kFMin * std::pow (kFMax / kFMin, (double) x / juce::jmax (1, getWidth()));
}
float EqGraph::yForDb (double db) const
{
    const float h = (float) getHeight();
    return (float) (h * 0.5 - db / rangeDb * h * 0.45);
}
double EqGraph::dbForY (float y) const
{
    const float h = (float) getHeight();
    return (h * 0.5 - y) / (h * 0.45) * rangeDb;
}

void EqGraph::computeCurves()
{
    const int w = getWidth();
    if (w <= 0 || (int) totalDb.size() != w) return;
    const double fs = proc.currentSampleRate.load();
    const double nyq = fs * 0.5;
    std::fill (totalDb.begin(), totalDb.end(), 0.0f);
    for (int b = 0; b < kNumBands; ++b)
    {
        const bool used = proc.apvts.getRawParameterValue (id::used (b))->load() > 0.5f;
        bandUsed[(size_t) b] = used;
        if (! used) continue;
        const auto s = proc.readBand (b);
        const auto sec = designBand (s, fs);
        const bool dyn = proc.bandDynamic (b);
        const bool ap = s.shape == Shape::AllPass;
        bandDyn[(size_t) b] = dyn;
        bandAllPass[(size_t) b] = ap;
        SectionList hi, live = sec;
        if (dyn)
        {
            BandSettings ds = s;
            ds.gainDb = juce::jlimit (-60.0, 60.0, s.gainDb + proc.apvts.getRawParameterValue (id::dynRange (b))->load()
                                                    * proc.apvts.getRawParameterValue (id::gainScale)->load() / 100.0);
            hi = designBand (ds, fs);
            const double m = proc.dynAmount[(size_t) b].load();
            if (hi.count == sec.count)
                for (int k = 0; k < sec.count; ++k)
                {
                    auto& L = live.s[(size_t) k]; const auto& H = hi.s[(size_t) k];
                    L.b0 += m * (H.b0 - L.b0); L.b1 += m * (H.b1 - L.b1); L.b2 += m * (H.b2 - L.b2);
                    L.a1 += m * (H.a1 - L.a1); L.a2 += m * (H.a2 - L.a2);
                }
        }
        auto& v = bandDb[(size_t) b];
        auto& vr = bandRangeDb[(size_t) b];
        auto& ph = bandPhase[(size_t) b];
        const bool active = proc.bandActive (b);
        for (int x = 0; x < w; ++x)
        {
            const double f = std::min (freqForX ((float) x), nyq * 0.9999);
            v[(size_t) x] = (float) live.magnitudeDb (f, fs);
            if (dyn) vr[(size_t) x] = (float) hi.magnitudeDb (f, fs);
            if (ap)
            {
                std::complex<double> r (1.0, 0.0);
                const double wv = 2.0 * juce::MathConstants<double>::pi * f / fs;
                for (int k = 0; k < sec.count; ++k) r *= sec.s[(size_t) k].response (wv);
                ph[(size_t) x] = (float) std::arg (r);
            }
            if (active) totalDb[(size_t) x] += v[(size_t) x];
        }
    }
}

void EqGraph::runAnalyser (AnalyserFifo& fifo, std::vector<float>& ring, int& ringPos, int& fresh, std::vector<float>& display)
{
    const int n = fifo.pull (pullBuf.data(), (int) pullBuf.size());
    for (int i = 0; i < n; ++i)
    {
        ring[(size_t) ringPos] = pullBuf[(size_t) i];
        ringPos = (ringPos + 1) % fftSize;
    }
    fresh += n;
    const int w = getWidth();
    const float decay = 1.1f;
    if (fresh < fftSize / 4 || w <= 0)
    {
        for (auto& d : display) d = juce::jmax (kAnaMin, d - decay * 0.5f);
        return;
    }
    fresh = 0;
    for (int i = 0; i < fftSize; ++i) fftBuf[(size_t) i] = ring[(size_t) ((ringPos + i) % fftSize)];
    std::fill (fftBuf.begin() + fftSize, fftBuf.end(), 0.0f);
    window.multiplyWithWindowingTable (fftBuf.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform (fftBuf.data());

    const double fs = proc.currentSampleRate.load();
    const double binHz = fs / fftSize;
    const float norm = 4.0f / fftSize;   // hann coherent gain * 2 (one-sided)
    for (int x = 0; x < w; ++x)
    {
        const double fa = freqForX ((float) x), fb = freqForX ((float) x + 1.0f);
        int ka = (int) std::floor (fa / binHz), kb = (int) std::ceil (fb / binHz);
        ka = juce::jlimit (1, fftSize / 2 - 1, ka);
        kb = juce::jlimit (ka + 1, fftSize / 2, kb);
        float m = 0.0f;
        if (kb - ka <= 1)
        {
            const double kf = 0.5 * (fa + fb) / binHz;
            const int k0 = juce::jlimit (1, fftSize / 2 - 2, (int) kf);
            const float t = (float) (kf - k0);
            m = fftBuf[(size_t) k0] * (1.0f - t) + fftBuf[(size_t) k0 + 1] * t;
        }
        else
            for (int k = ka; k < kb; ++k) m = juce::jmax (m, fftBuf[(size_t) k]);
        const double fc = 0.5 * (fa + fb);
        float db = juce::Decibels::gainToDecibels (m * norm, -200.0f) + 4.5f * (float) std::log2 (fc / 1000.0);
        if (fc > fs * 0.5) db = kAnaMin;
        auto& d = display[(size_t) x];
        d = juce::jlimit (kAnaMin, kAnaMax + 12.0f, juce::jmax (db, d - decay));
    }
}

juce::Path EqGraph::analyserPath (const std::vector<float>& display, bool closed) const
{
    juce::Path p;
    const float h = (float) getHeight();
    // analyser scale: 0 dB near the top, -90 dB at 88 % of the height (as in the reference layout)
    auto yA = [&] (float db) { return h * (0.028f + (-db) / 90.0f * 0.852f); };
    const int w = (int) display.size();
    if (w == 0) return p;
    if (closed) p.startNewSubPath (0, h);
    else p.startNewSubPath (0, yA (display[0]));
    for (int x = 0; x < w; x += 2) p.lineTo ((float) x, yA (display[(size_t) x]));
    if (closed) { p.lineTo ((float) w, h); p.closeSubPath(); }
    return p;
}

void EqGraph::timerCallback()
{
    if (analyserMode != AnalyserMode::Off)
    {
        runAnalyser (proc.postFifo, postRing, postPos, postFresh, postDisplay);
        if (analyserMode == AnalyserMode::PrePost) runAnalyser (proc.preFifo, preRing, prePos, preFresh, preDisplay);
        else { float tmp[4096]; while (proc.preFifo.pull (tmp, 4096) > 0) {} }
    }
    else
    {
        float tmp[4096];
        while (proc.preFifo.pull (tmp, 4096) > 0) {}
        while (proc.postFifo.pull (tmp, 4096) > 0) {}
    }
    computeCurves();
    if (bubbleBand() < 0 && bubbleAlpha > 0.0f) bubbleAlpha = juce::jmax (0.0f, bubbleAlpha - 0.07f);
    if (onFrame) onFrame();
    repaint();
}

namespace
{
juce::String fmtFreq (double f)
{
    return f < 10000.0 ? juce::String (f, 1) + " Hz" : juce::String (f / 1000.0, 2) + " kHz";
}
juce::String fmtGain (double g) { return (g > 0.0 ? "+" : g < 0.0 ? "" : "+") + juce::String (g, 2) + " dB"; }
juce::String fmtQ (double q) { return juce::String (q, q < 10.0 ? 3 : 2); }

/** Parses "2k", "1500", "A4", "C#2+13", "2x" (multiply), "50%" (percent of current). */
bool parseValue (juce::String t, double current, bool isFreq, double& out)
{
    t = t.trim().toLowerCase().removeCharacters (" ");
    if (t.isEmpty()) return false;
    if (t.endsWith ("x")) { const double m = t.dropLastCharacters (1).getDoubleValue(); if (m <= 0) return false; out = current * m; return true; }
    if (t.endsWith ("%")) { out = current * t.dropLastCharacters (1).getDoubleValue() / 100.0; return true; }
    if (isFreq && juce::String ("abcdefg").containsChar (t[0]))
    {
        static const int semis[] = { 9, 11, 0, 2, 4, 5, 7 };   // a b c d e f g
        int n = semis[t[0] - 'a'];
        int i = 1;
        if (t[i] == '#') { ++n; ++i; }
        else if (t[i] == 'b') { --n; ++i; }
        juce::String rest = t.substring (i);
        int centsPos = juce::jmax (rest.indexOfChar (1, '+'), rest.indexOfChar (1, '-'));
        const int octave = (centsPos > 0 ? rest.substring (0, centsPos) : rest).getIntValue();
        const double cents = centsPos > 0 ? rest.substring (centsPos).getDoubleValue() : 0.0;
        const int midi = 12 * (octave + 1) + n;
        out = 440.0 * std::pow (2.0, (midi - 69 + cents / 100.0) / 12.0);
        return true;
    }
    for (auto suffix : { "khz", "hz", "db" })
        if (t.endsWith (suffix)) { const bool k = juce::String (suffix) == "khz"; t = t.dropLastCharacters ((int) std::strlen (suffix)); if (k) t << "k"; }
    double mul = 1.0;
    if (t.endsWith ("k")) { mul = 1000.0; t = t.dropLastCharacters (1); }
    if (! t.containsAnyOf ("0123456789")) return false;
    out = t.getDoubleValue() * mul;
    return true;
}
} // namespace

juce::Point<float> EqGraph::nodePos (int b) const
{
    const auto s = proc.readBand (b);
    const float x = xForFreq (juce::jlimit (kFMin, kFMax, s.freq));
    float y;
    const bool shelf = s.shape == Shape::LowShelf || s.shape == Shape::HighShelf || s.shape == Shape::TiltShelf;
    if (shelf) y = yForDb (raw (id::gain (b)) * 0.5);      // shelf node sits on the curve at half gain (as in Pro-Q 4)
    else if (shapeHasGain (s.shape)) y = yForDb (raw (id::gain (b)));
    else y = yForDb (0);                                     // cuts, notch, band pass, all pass: 0 dB
    return { x, juce::jlimit (kNodeR, (float) getHeight() - kNodeR, y) };
}

int EqGraph::hitNode (juce::Point<float> p) const
{
    int best = -1; float bestD = kNodeR * 2.0f;
    for (int b = 0; b < kNumBands; ++b)
    {
        if (! bandUsed[(size_t) b]) continue;
        const float d = nodePos (b).getDistanceFrom (p);
        if (d < bestD) { bestD = d; best = b; }
    }
    return best;
}

int EqGraph::firstFreeBand() const
{
    for (int b = 0; b < kNumBands; ++b)
        if (raw (id::used (b)) < 0.5f) return b;
    return -1;
}

void EqGraph::setParam (const juce::String& pid, float value)
{
    if (auto* prm = proc.apvts.getParameter (pid))
        prm->setValueNotifyingHost (prm->convertTo0to1 (value));
}

void EqGraph::beginGesture (int b)
{
    for (auto pid : { id::freq (b), id::gain (b), id::q (b) })
        if (auto* prm = proc.apvts.getParameter (pid)) prm->beginChangeGesture();
}
void EqGraph::endGesture (int b)
{
    for (auto pid : { id::freq (b), id::gain (b), id::q (b) })
        if (auto* prm = proc.apvts.getParameter (pid)) prm->endChangeGesture();
}

void EqGraph::setSelected (int b)
{
    if (selected == b) return;
    selected = b;
    if (entry.isVisible() && entryBand != b) { entry.setVisible (false); entryBand = -1; }
    if (onSelectionChanged) onSelectionChanged (b);
    repaint();
}

Shape EqGraph::shapeForPosition (juce::Point<float> p) const
{
    // measured in Pro-Q 4: below the lowest scale line = cut, edges = shelves, middle = bell
    const double f = freqForX (p.x);
    if (dbForY (p.y) < -rangeDb) return f < 3000.0 ? Shape::LowCut : Shape::HighCut;
    if (f <= 42.0) return Shape::LowShelf;
    if (f >= 10000.0) return Shape::HighShelf;
    return Shape::Bell;
}

void EqGraph::createBandAt (juce::Point<float> p, int forced)
{
    const int b = firstFreeBand();
    if (b < 0) return;
    const double fc = juce::jlimit (kFMin, kFMax, freqForX (p.x));
    const double db = juce::jlimit (-30.0, 30.0, dbForY (p.y));
    const Shape shape = forced >= 0 ? (Shape) forced : shapeForPosition (p);
    double f = fc;
    if (shape == Shape::LowShelf) f = fc * 2.0;          // shelf f0 = 2 x click (node sits at half gain)
    else if (shape == Shape::HighShelf) f = fc * 0.5;
    else if (shape == Shape::LowCut || shape == Shape::HighCut)
    {
        // 12 dB/oct, Q 1: choose f0 so that the curve passes through the clicked point
        const double k = std::pow (juce::jmax (1e-6, std::pow (10.0, -dbForY (p.y) / 10.0) - 1.0), 0.25);
        f = shape == Shape::LowCut ? fc * k : fc / k;
    }
    f = juce::jlimit (kFMin, kFMax, f);
    const bool dyn = juce::ModifierKeys::currentModifiers.isAltDown();
    for (auto& [pid, v] : std::initializer_list<std::pair<juce::String, float>> {
             { id::shape (b), (float) (int) shape }, { id::freq (b), (float) f },
             { id::gain (b), shapeHasGain (shape) ? (float) db : 0.0f },
             { id::q (b), 1.0f }, { id::slope (b), 12.0f }, { id::placement (b), 0.0f },
             { id::dynOn (b), dyn ? 1.0f : 0.0f },
             { id::enabled (b), 1.0f }, { id::used (b), 1.0f } })
        setParam (pid, v);
    computeCurves();
    clearMulti();
    setSelected (b);
}

void EqGraph::showShapeMenu (int b)
{
    juce::PopupMenu m;
    const auto s = proc.readBand (b);
    for (int i = 0; i < shapeNames().size(); ++i)
        m.addItem (100 + i, shapeNames()[i], true, (int) s.shape == i);
    juce::Component::SafePointer<EqGraph> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [safe, b] (int r)
    {
        if (safe == nullptr || r < 100) return;
        safe->setParam (id::shape (b), (float) (r - 100));
        safe->computeCurves(); safe->repaint();
    });
}

void EqGraph::showBandMenu (int b)
{
    juce::PopupMenu m, shapes, place, slopes;
    const auto s = proc.readBand (b);
    for (int i = 0; i < shapeNames().size(); ++i)
        shapes.addItem (100 + i, shapeNames()[i], true, (int) s.shape == i);
    for (int i = 0; i < placementNames().size(); ++i)
        place.addItem (200 + i, placementNames()[i], true, (int) proc.bandPlacement (b) == i);
    const int sl[] = { 6, 12, 18, 24, 30, 36, 48 };
    for (int v : sl) slopes.addItem (300 + v, juce::String (v) + " dB/oct", shapeHasSlope (s.shape), std::abs (s.slope - v) < 0.05);
    m.addSectionHeader ("Band " + juce::String (b + 1));
    m.addSubMenu ("Shape", shapes);
    m.addSubMenu ("Slope", slopes, shapeHasSlope (s.shape));
    m.addSubMenu ("Stereo placement", place);
    m.addItem (4, "Dynamic", shapeHasDynamics (s.shape), raw (id::dynOn (b)) > 0.5f);
    m.addSeparator();
    m.addItem (1, proc.bandActive (b) ? "Disable band" : "Enable band");
    m.addItem (2, "Reset gain", shapeHasGain (s.shape));
    m.addItem (5, "Copy");
    m.addItem (6, "Paste");
    m.addItem (3, "Delete band");
    juce::Component::SafePointer<EqGraph> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [safe, b] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& g = *safe;
        if (r >= 100 && r < 200) g.setParam (id::shape (b), (float) (r - 100));
        else if (r >= 200 && r < 300) g.setParam (id::placement (b), (float) (r - 200));
        else if (r >= 300) g.setParam (id::slope (b), (float) (r - 300));
        else if (r == 1) g.setParam (id::enabled (b), g.proc.bandActive (b) ? 0.0f : 1.0f);
        else if (r == 2) g.setParam (id::gain (b), 0.0f);
        else if (r == 3) { g.setParam (id::used (b), 0.0f); if (g.selected == b) g.setSelected (-1); }
        else if (r == 4) g.setParam (id::dynOn (b), g.raw (id::dynOn (b)) > 0.5f ? 0.0f : 1.0f);
        else if (r == 5) g.copyBands();
        else if (r == 6) g.pasteBands();
        g.computeCurves(); g.repaint();
    });
}

// ---------------------------------------------------------------- bubble

int EqGraph::bubbleBand() const
{
    // as measured in Pro-Q 4: the small bubble belongs to the hovered node and travels with it while dragging
    if (rubber || rangeDrag >= 0) return -1;
    int b = dragging >= 0 ? dragging : dragField != Field::None ? fieldBand : bubbleOwner;
    return (b >= 0 && bandUsed[(size_t) b]) ? b : -1;
}

EqGraph::Bubble EqGraph::bubbleFor (int b) const
{
    Bubble u;
    const auto n = nodePos (b);
    const float bw = 164.0f, bh = 56.0f;
    float y = n.y - kNodeR - 12.0f - bh;
    if (y < 4.0f) { y = n.y + kNodeR + 12.0f; u.below = true; }
    float x = juce::jlimit (4.0f, plotW() - kScaleW - bw, n.x - bw * 0.5f);
    u.box = { x, y, bw, bh };
    const float r1 = y + 3, r2 = y + 20, r3 = y + 37, rh = 17;
    u.power = { x + 4, r1, 20, rh };
    u.freq  = { x + 24, r1, 96, rh };
    u.solo  = { x + 122, r1, 18, rh };
    u.close = { x + 143, r1, 18, rh };
    u.gain  = { x + 24, r2, 116, rh };
    u.shape = { x + 4, r3, 20, rh };
    u.q     = { x + 24, r3, 116, rh };
    u.more  = { x + 143, r3, 18, rh };
    return u;
}

EqGraph::Field EqGraph::hitBubble (juce::Point<float> p) const
{
    const int b = bubbleBand();
    if (b < 0) return Field::None;
    const auto u = bubbleFor (b);
    if (! u.box.contains (p)) return Field::None;
    const bool gain = shapeHasGain (proc.readBand (b).shape) || shapeHasSlope (proc.readBand (b).shape);
    if (u.power.contains (p)) return Field::Power;
    if (u.freq.contains (p)) return Field::Freq;
    if (u.solo.contains (p)) return Field::Solo;
    if (u.close.contains (p)) return Field::Close;
    if (gain && u.gain.contains (p)) return Field::Gain;
    if (u.shape.contains (p)) return Field::Shape;
    if (u.q.contains (p)) return Field::Q;
    if (u.more.contains (p)) return Field::More;
    return Field::None;
}

void EqGraph::paintBubble (juce::Graphics& g, int b)
{
    const auto u = bubbleFor (b);
    const auto n = nodePos (b);
    const auto s = proc.readBand (b);
    const auto col = theme::bandColour (b);
    juce::Path box;
    box.addRoundedRectangle (u.box, 6.0f);
    const float px = juce::jlimit (u.box.getX() + 10, u.box.getRight() - 10, n.x);
    if (u.below) box.addTriangle (px - 6, u.box.getY(), px + 6, u.box.getY(), px, u.box.getY() - 6);
    else         box.addTriangle (px - 6, u.box.getBottom(), px + 6, u.box.getBottom(), px, u.box.getBottom() + 6);
    g.setColour (juce::Colour (0xf0202228));
    g.fillPath (box);
    g.setColour (juce::Colour (0xff3a3d46));
    g.strokePath (box, juce::PathStrokeType (1.0f));

    const auto mouse = getMouseXYRelative().toFloat();
    auto iconCol = [&] (juce::Rectangle<float> r, bool on) {
        return (on ? theme::gold : theme::text).brighter (r.contains (mouse) ? 0.4f : 0.0f);
    };
    g.setColour (iconCol (u.power, proc.bandActive (b)));
    g.strokePath (icon::power (u.power), juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (iconCol (u.solo, proc.soloBand.load() == b));
    g.strokePath (icon::headphones (u.solo), juce::PathStrokeType (1.3f));
    g.setColour (juce::Colour (0xff3a3d46));
    g.drawVerticalLine ((int) u.close.getX() - 1, u.box.getY() + 3, u.box.getY() + 20);
    g.setColour (iconCol (u.close, false));
    g.strokePath (icon::cross (u.close), juce::PathStrokeType (1.4f));
    g.setColour (iconCol (u.shape, false));
    g.strokePath (icon::shape ((int) s.shape, u.shape), juce::PathStrokeType (1.3f));
    g.setColour (iconCol (u.more, false));
    g.strokePath (icon::chevronDown (u.more), juce::PathStrokeType (1.4f));

    auto text = [&] (juce::Rectangle<float> r, const juce::String& t, Field f)
    {
        const bool hot = r.contains (mouse) || dragField == f;
        g.setColour (hot ? juce::Colours::white : theme::textBright.withAlpha (0.88f));
        g.drawText (t, r, juce::Justification::centred);
    };
    g.setFont (juce::Font (juce::FontOptions (13.0f)));
    text (u.freq, fmtFreq (s.freq), Field::Freq);
    if (shapeHasGain (s.shape)) text (u.gain, fmtGain (raw (id::gain (b))), Field::Gain);
    else if (shapeHasSlope (s.shape)) text (u.gain, juce::String (s.slope, 1) + " dB/oct", Field::Gain);
    // Q row with the modifier hint
    {
        const bool hot = u.q.contains (mouse) || dragField == Field::Q;
        g.setColour (hot ? juce::Colours::white : theme::textBright.withAlpha (0.88f));
        g.drawText ("Q: " + fmtQ (s.q), u.q.withTrimmedRight (32), juce::Justification::centredRight);
        g.setColour (theme::text.withAlpha (0.6f));
        g.drawText ("Cmd", u.q.withTrimmedLeft (u.q.getWidth() - 28), juce::Justification::centredLeft);
    }
    juce::ignoreUnused (col);
}

void EqGraph::openEntry (int b, Field f)
{
    if (b < 0) return;
    const auto u = bubbleFor (b);
    const auto s = proc.readBand (b);
    juce::Rectangle<float> r; juce::String t;
    if (f == Field::Freq) { r = u.freq; t = juce::String (s.freq, 1); }
    else if (f == Field::Gain)
    {
        r = u.gain;
        t = shapeHasSlope (s.shape) ? juce::String (s.slope, 1) : juce::String (raw (id::gain (b)), 2);
    }
    else if (f == Field::Q) { r = u.q; t = fmtQ (s.q); }
    else return;
    entryBand = b; entryField = f;
    entry.setBounds (r.toNearestInt().expanded (2, 1));
    entry.setText (t, false);
    entry.setVisible (true);
    entry.selectAll();
    entry.grabKeyboardFocus();
}

bool EqGraph::applyText (int b, Field f, juce::String t)
{
    const auto s = proc.readBand (b);
    double v = 0;
    if (f == Field::Freq)
    {
        if (! parseValue (t, s.freq, true, v)) return false;
        setParam (id::freq (b), (float) juce::jlimit (kFMin, kFMax, v));
    }
    else if (f == Field::Gain && shapeHasSlope (s.shape))
    {
        if (! parseValue (t, s.slope, false, v)) return false;
        setParam (id::slope (b), (float) juce::jlimit (6.0, 48.0, v));
    }
    else if (f == Field::Gain)
    {
        if (! parseValue (t, raw (id::gain (b)), false, v)) return false;
        setParam (id::gain (b), (float) juce::jlimit (-30.0, 30.0, v));
    }
    else if (f == Field::Q)
    {
        if (! parseValue (t, s.q, false, v)) return false;
        setParam (id::q (b), (float) juce::jlimit (0.025, 40.0, v));
    }
    return true;
}

void EqGraph::commitEntry()
{
    if (entryBand >= 0 && entry.isVisible()) applyText (entryBand, entryField, entry.getText());
    entry.setVisible (false);
    entryBand = -1;
    grabKeyboardFocus();
}

// ---------------------------------------------------------------- copy / paste / ranges

namespace { std::vector<std::map<juce::String, float>> bandClipboard; }

void EqGraph::copyBands()
{
    bandClipboard.clear();
    for (int b = 0; b < kNumBands; ++b)
    {
        if (! isSelected (b) || ! bandUsed[(size_t) b]) continue;
        std::map<juce::String, float> m;
        for (auto* p : { "enabled", "freq", "gain", "q", "shape", "slope", "place", "dyn", "dthr", "drange", "datk", "drel" })
            m[p] = raw (id::band (b, p));
        bandClipboard.push_back (m);
    }
}

void EqGraph::pasteBands()
{
    clearMulti();
    int first = -1;
    for (auto& m : bandClipboard)
    {
        const int b = firstFreeBand();
        if (b < 0) break;
        for (auto& [k, v] : m) setParam (id::band (b, k.toRawUTF8()), v);
        setParam (id::used (b), 1.0f);
        multi[(size_t) b] = true;
        if (first < 0) first = b;
    }
    computeCurves();
    if (first >= 0) setSelected (first);
}

void EqGraph::selectRange (int b)
{
    if (selected < 0) { setSelected (b); return; }
    const double f0 = proc.readBand (selected).freq, f1 = proc.readBand (b).freq;
    const double lo = std::min (f0, f1), hi = std::max (f0, f1);
    for (int k = 0; k < kNumBands; ++k)
        if (bandUsed[(size_t) k]) { const double f = proc.readBand (k).freq; if (f >= lo && f <= hi) multi[(size_t) k] = true; }
    repaint();
}

// ---------------------------------------------------------------- dynamic range handle

juce::Point<float> EqGraph::rangeHandlePos (int b) const
{
    const auto n = nodePos (b);
    const auto s = proc.readBand (b);
    const bool shelf = s.shape == Shape::LowShelf || s.shape == Shape::HighShelf || s.shape == Shape::TiltShelf;
    if (raw (id::dynOn (b)) > 0.5f)
        return { n.x, juce::jlimit (4.0f, (float) getHeight() - 4.0f,
                                    yForDb (dbForY (n.y) + raw (id::dynRange (b)) * (shelf ? 0.5 : 1.0))) };
    return { n.x, n.y + (n.y > getHeight() * 0.5f ? -22.0f : 22.0f) };   // idle handle next to the node
}

int EqGraph::hitRangeHandle (juce::Point<float> p) const
{
    if (selected < 0 || ! bandUsed[(size_t) selected] || ! shapeHasDynamics (proc.readBand (selected).shape)) return -1;
    for (int k = 0; k < kNumBands; ++k) if (k != selected && multi[(size_t) k]) return -1;
    return rangeHandlePos (selected).getDistanceFrom (p) < 7.0f ? selected : -1;
}

// ---------------------------------------------------------------- mouse

juce::Rectangle<float> EqGraph::rangeButton() const
{
    return { plotW() - kScaleW + 4.0f, 8.0f, 44.0f, 20.0f };
}
juce::Rectangle<float> EqGraph::pianoButton() const
{
    return { 6.0f, (float) getHeight() - 22.0f, 20.0f, 18.0f };
}

void EqGraph::mouseMove (const juce::MouseEvent& e)
{
    const int h = hitNode (e.position);
    if (h >= 0) bubbleOwner = h;
    else if (bubbleOwner >= 0)
    {
        const auto u = bubbleFor (bubbleOwner);
        const auto n = nodePos (bubbleOwner);
        const auto bridge = juce::Rectangle<float> (n, u.box.getCentre()).expanded (12.0f);
        if (! u.box.expanded (6.0f).contains (e.position) && ! bridge.contains (e.position)) bubbleOwner = -1;
    }
    const auto f = hitBubble (e.position);
    if (hitRangeHandle (e.position) >= 0) { setMouseCursor (juce::MouseCursor::UpDownResizeCursor); ghostVisible = false; repaint(); return; }
    if (h != hover) hover = h;
    const bool overUi = f != Field::None || rangeButton().contains (e.position) || pianoButton().contains (e.position)
                        || e.position.x > plotW() - kScaleW + 2;
    const int cx = juce::jlimit (0, juce::jmax (0, (int) totalDb.size() - 1), (int) e.position.x);
    const bool onCurve = ! totalDb.empty() && std::abs (e.position.y - yForDb (totalDb[(size_t) cx])) < 8.0f;
    ghostVisible = h < 0 && ! overUi && (selected < 0 || onCurve) && firstFreeBand() >= 0;
    ghost = onCurve ? juce::Point<float> (e.position.x, yForDb (totalDb[(size_t) cx])) : e.position;
    ghostOnCurve = onCurve;
    if (f == Field::Freq || f == Field::Gain || f == Field::Q) setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    else if (f != Field::None || overUi) setMouseCursor (juce::MouseCursor::PointingHandCursor);
    else setMouseCursor (h >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void EqGraph::mouseExit (const juce::MouseEvent&) { hover = -1; ghostVisible = false; if (dragging < 0 && ! entry.isVisible()) bubbleOwner = -1; repaint(); }

void EqGraph::mouseDown (const juce::MouseEvent& e)
{
    if (entry.isVisible()) commitEntry();
    grabKeyboardFocus();
    moved = false; altClick = false; pendingCreate = false; dragField = Field::None;

    if (rangeButton().contains (e.position))
    {
        juce::PopupMenu m;
        const float r[] = { 3, 6, 12, 30 };
        for (int i = 0; i < 4; ++i) m.addItem (i + 1, juce::String ((int) r[i]) + " dB", true, rangeDb == r[i]);
        juce::Component::SafePointer<EqGraph> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (rangeButton().toNearestInt())),
                         [safe] (int i) { const float rr[] = { 3, 6, 12, 30 }; if (safe && i > 0) safe->setDisplayRange (rr[i - 1]); });
        return;
    }
    if (pianoButton().contains (e.position)) { piano = ! piano; repaint(); return; }

    // bubble
    if (const auto f = hitBubble (e.position); f != Field::None)
    {
        const int b = bubbleBand();
        fieldBand = b;
        if (f != Field::Close) { if (! isSelected (b)) clearMulti(); setSelected (b); }
        switch (f)
        {
            case Field::Power: setParam (id::enabled (b), proc.bandActive (b) ? 0.0f : 1.0f); break;
            case Field::Solo:  proc.soloBand.store (proc.soloBand.load() == b ? -1 : b); break;
            case Field::Close: setParam (id::used (b), 0.0f); if (proc.soloBand.load() == b) proc.soloBand.store (-1); setSelected (-1); break;
            case Field::Shape: showShapeMenu (b); break;
            case Field::More:  showBandMenu (b); break;
            case Field::Freq: case Field::Gain: case Field::Q:
            {
                dragField = f;
                const auto s = proc.readBand (b);
                fieldStart = f == Field::Freq ? (float) std::log (s.freq)
                           : f == Field::Q ? (float) std::log (s.q)
                           : shapeHasSlope (s.shape) ? (float) s.slope : raw (id::gain (b));
                beginGesture (b);
                if (shapeHasSlope (s.shape)) if (auto* prm = proc.apvts.getParameter (id::slope (b))) prm->beginChangeGesture();
                break;
            }
            default: break;
        }
        repaint();
        return;
    }

    if (const int rb = hitRangeHandle (e.position); rb >= 0)
    {
        rangeDrag = rb;
        if (auto* prm = proc.apvts.getParameter (id::dynRange (rb))) prm->beginChangeGesture();
        return;
    }
    const int b = hitNode (e.position);
    if (e.mods.isPopupMenu())
    {
        if (b >= 0) { if (! isSelected (b)) clearMulti(); setSelected (b); showBandMenu (b); }
        return;
    }
    if (b < 0)
    {
        const bool hadSelection = selected >= 0;
        const int cx = juce::jlimit (0, juce::jmax (0, (int) totalDb.size() - 1), (int) e.position.x);
        const bool onCurve = ! totalDb.empty() && std::abs (e.position.y - yForDb (totalDb[(size_t) cx])) < 8.0f;
        if (! e.mods.isShiftDown() && ! e.mods.isCommandDown()) { clearMulti(); setSelected (-1); }
        if (onCurve && ! e.mods.isShiftDown() && ! e.mods.isCommandDown() && firstFreeBand() >= 0)
        {
            curveCreate = true;            // press on the curve + drag = new bell dragged along (Pro-Q 4)
            return;
        }
        // click in empty space adds a band only when nothing was selected
        pendingCreate = ! hadSelection && ! e.mods.isShiftDown() && ! e.mods.isCommandDown();
        rubber = true;
        rubberRect = juce::Rectangle<float> (e.position, e.position);
        return;
    }
    if (e.mods.isAltDown()) altClick = true;               // decided on mouse up (click = bypass, drag = axis lock)
    if (e.mods.isCommandDown() && ! e.mods.isAltDown())
    {
        multi[(size_t) b] = ! multi[(size_t) b];
        if (selected >= 0) multi[(size_t) selected] = true;
        setSelected (b);
        repaint();
        return;
    }
    if (e.mods.isShiftDown() && ! e.mods.isAltDown()) { selectRange (b); setSelected (b); }
    else if (! isSelected (b)) clearMulti();
    setSelected (b);
    startNodeDrag (b, e.position);
}

void EqGraph::startNodeDrag (int b, juce::Point<float> pos)
{
    dragging = b;
    bubbleOwner = b;
    for (int k = 0; k < kNumBands; ++k)
    {
        mFreq0[(size_t) k] = raw (id::freq (k));
        mGain0[(size_t) k] = raw (id::gain (k));
        if (multi[(size_t) k] && k != b) beginGesture (k);
    }
    dragStart = pos;
    lastDragX = pos.x; lastDragY = pos.y;
    const auto s = proc.readBand (b);
    dragFreq0 = s.freq;
    dragGain0 = raw (id::gain (b));
    dragQ0 = s.q;
    accFreqLog = std::log (dragFreq0); accGain = dragGain0; accQLog = std::log (dragQ0);
    beginGesture (b);
}

void EqGraph::mouseDrag (const juce::MouseEvent& e)
{
    if (e.getDistanceFromDragStart() > 3) moved = true;
    if (curveCreate)
    {
        if (! moved) return;
        curveCreate = false;
        createBandAt (e.mouseDownPosition, (int) Shape::Bell);
        if (selected >= 0) startNodeDrag (selected, e.mouseDownPosition);
    }
    if (dragField != Field::None && fieldBand >= 0)
    {
        const int b = fieldBand;
        const float fine = e.mods.isShiftDown() ? 0.1f : 1.0f;
        const float dy = (float) -e.getDistanceFromDragStartY() * fine;
        const auto s = proc.readBand (b);
        if (dragField == Field::Freq) setParam (id::freq (b), (float) juce::jlimit (kFMin, kFMax, std::exp (fieldStart + dy * 0.01)));
        else if (dragField == Field::Q) setParam (id::q (b), (float) juce::jlimit (0.025, 40.0, std::exp (fieldStart + dy * 0.015)));
        else if (shapeHasSlope (s.shape)) setParam (id::slope (b), (float) juce::jlimit (6.0, 48.0, std::round ((fieldStart + dy * 0.1) / 6.0) * 6.0));
        else setParam (id::gain (b), (float) juce::jlimit (-30.0, 30.0, fieldStart + dy * 0.05));
        repaint();
        return;
    }
    if (rangeDrag >= 0)
    {
        const int b = rangeDrag;
        const auto s = proc.readBand (b);
        const bool shelf = s.shape == Shape::LowShelf || s.shape == Shape::HighShelf || s.shape == Shape::TiltShelf;
        const double r = (dbForY (e.position.y) - dbForY (nodePos (b).y)) * (shelf ? 2.0 : 1.0);
        setParam (id::dynRange (b), (float) juce::jlimit (-30.0, 30.0, r));
        if (raw (id::dynOn (b)) < 0.5f && std::abs (r) > 0.2) setParam (id::dynOn (b), 1.0f);
        repaint();
        return;
    }
    if (rubber)
    {
        if (! moved) return;
        pendingCreate = false;
        rubberRect = juce::Rectangle<float> (e.mouseDownPosition, e.position);
        for (int k = 0; k < kNumBands; ++k)
            multi[(size_t) k] = bandUsed[(size_t) k] && rubberRect.contains (nodePos (k));
        int first = -1;
        for (int k = 0; k < kNumBands; ++k) if (multi[(size_t) k]) { first = k; break; }
        if (first != selected) { selected = first; if (onSelectionChanged) onSelectionChanged (first); }
        repaint();
        return;
    }
    if (dragging < 0 || ! moved) return;
    const int b = dragging;
    const float fine = e.mods.isShiftDown() ? 0.1f : 1.0f;
    const float dx = (e.position.x - lastDragX) * fine, dy = (e.position.y - lastDragY) * fine;
    lastDragX = e.position.x; lastDragY = e.position.y;
    const auto s = proc.readBand (b);

    // Cmd + vertical drag = Q of the selected bands
    if (e.mods.isCommandDown())
    {
        accQLog -= dy * 0.02;
        const double ratio = std::exp (accQLog) / dragQ0;
        for (int k = 0; k < kNumBands; ++k)
            if (k == b || multi[(size_t) k])
                setParam (id::q (k), (float) juce::jlimit (0.025, 40.0, (k == b ? dragQ0 : (double) raw (id::q (k))) * (k == b ? ratio : std::exp (-dy * 0.02))));
        return;
    }
    // Alt = lock to the dominant axis
    const bool lockFreq = e.mods.isAltDown() && std::abs (e.position.y - dragStart.y) > std::abs (e.position.x - dragStart.x);
    const bool lockGain = e.mods.isAltDown() && ! lockFreq;
    if (! lockFreq)
    {
        accFreqLog += dx * std::log (kFMax / kFMin) / juce::jmax (1, getWidth());
        setParam (id::freq (b), (float) juce::jlimit (kFMin, kFMax, std::exp (accFreqLog)));
        const double ratio = std::exp (accFreqLog) / dragFreq0;
        for (int k = 0; k < kNumBands; ++k)
            if (k != b && multi[(size_t) k])
                setParam (id::freq (k), (float) juce::jlimit (kFMin, kFMax, mFreq0[(size_t) k] * ratio));
    }
    if (! lockGain)
    {
        if (shapeHasGain (s.shape))
        {
            const bool shelf = s.shape == Shape::LowShelf || s.shape == Shape::HighShelf || s.shape == Shape::TiltShelf;
            accGain -= dy / (getHeight() * 0.45) * rangeDb * (shelf ? 2.0 : 1.0);
            setParam (id::gain (b), (float) juce::jlimit (-30.0, 30.0, accGain));
            for (int k = 0; k < kNumBands; ++k)
                if (k != b && multi[(size_t) k])
                    setParam (id::gain (k), (float) juce::jlimit (-30.0, 30.0, mGain0[(size_t) k] + (accGain - dragGain0)));
        }
        else
        {
            accQLog -= dy * 0.02;
            setParam (id::q (b), (float) juce::jlimit (0.025, 40.0, std::exp (accQLog)));
        }
    }
}

void EqGraph::mouseUp (const juce::MouseEvent& e)
{
    curveCreate = false;
    if (rangeDrag >= 0)
    {
        if (auto* prm = proc.apvts.getParameter (id::dynRange (rangeDrag))) prm->endChangeGesture();
        rangeDrag = -1;
        repaint();
        return;
    }
    if (dragField != Field::None)
    {
        if (fieldBand >= 0)
        {
            endGesture (fieldBand);
            if (shapeHasSlope (proc.readBand (fieldBand).shape)) if (auto* prm = proc.apvts.getParameter (id::slope (fieldBand))) prm->endChangeGesture();
        }
        dragField = Field::None;
        return;
    }
    if (dragging >= 0)
    {
        endGesture (dragging);
        for (int k = 0; k < kNumBands; ++k) if (multi[(size_t) k] && k != dragging) endGesture (k);
        if (altClick && ! moved)
        {
            const int b = dragging;
            const auto s = proc.readBand (b);
            if (e.mods.isCommandDown()) setParam (id::shape (b), (float) (((int) s.shape + 1) % shapeNames().size()));   // Cmd+Alt click: next shape
            else if (e.mods.isShiftDown() && shapeHasSlope (s.shape))                                                    // Alt+Shift click: next slope
                setParam (id::slope (b), (float) (s.slope >= 47.9 ? 6.0 : std::min (48.0, (std::floor (s.slope / 6.0 + 1e-6) + 1.0) * 6.0)));
            else setParam (id::enabled (b), proc.bandActive (b) ? 0.0f : 1.0f);                                         // Alt click: bypass
        }
    }
    dragging = -1;
    if (rubber)
    {
        rubber = false;
        if (pendingCreate && ! moved) createBandAt (e.mouseDownPosition);
        repaint();
    }
    pendingCreate = false;
}

void EqGraph::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (const auto f = hitBubble (e.position); f == Field::Freq || f == Field::Gain || f == Field::Q)
    {
        openEntry (bubbleBand(), f);
        return;
    }
    if (rangeButton().contains (e.position) || pianoButton().contains (e.position)) return;
    const int b = hitNode (e.position);
    if (b < 0) createBandAt (e.position);
    else { setSelected (b); openEntry (b, Field::Freq); }
}

void EqGraph::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    int b = hitNode (e.position);
    if (b < 0) b = selected;
    if (b < 0) return;
    const float fine = e.mods.isShiftDown() ? 0.1f : 1.0f;
    const auto s = proc.readBand (b);
    auto change = [&] (const juce::String& pid, float v)
    {
        if (auto* prm = proc.apvts.getParameter (pid))
        {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (prm->convertTo0to1 (prm->getNormalisableRange().snapToLegalValue (v)));
            prm->endChangeGesture();
        }
    };
    if (e.mods.isAltDown() && shapeHasDynamics (s.shape))           // Alt+wheel: dynamic range
    {
        const float r = raw (id::dynRange (b)) + w.deltaY * 12.0f * fine;
        change (id::dynRange (b), r);
        if (raw (id::dynOn (b)) < 0.5f) change (id::dynOn (b), 1.0f);
        return;
    }
    if (e.mods.isCommandDown() && shapeHasGain (s.shape))           // Cmd+wheel: gain
    {
        change (id::gain (b), raw (id::gain (b)) + w.deltaY * 12.0f * fine);
        return;
    }
    if (shapeHasSlope (s.shape) && ! e.mods.isShiftDown())          // cuts: wheel steps the slope
    {
        const double sl = juce::jlimit (6.0, 48.0, (std::round (s.slope / 6.0) + (w.deltaY > 0 ? 1.0 : -1.0)) * 6.0);
        change (id::slope (b), (float) sl);
        return;
    }
    change (id::q (b), (float) juce::jlimit (0.025, 40.0, s.q * std::exp (w.deltaY * 1.5 * fine)));
}

bool EqGraph::keyPressed (const juce::KeyPress& k)
{
    const auto cmd = juce::ModifierKeys::commandModifier;
    if (selected >= 0 && (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey))
    {
        for (int b = 0; b < kNumBands; ++b)
            if (isSelected (b)) { setParam (id::used (b), 0.0f); if (proc.soloBand.load() == b) proc.soloBand.store (-1); }
        clearMulti();
        setSelected (-1);
        return true;
    }
    if (k == juce::KeyPress ('a', cmd, 0))
    {
        for (int b = 0; b < kNumBands; ++b) multi[(size_t) b] = bandUsed[(size_t) b];
        repaint();
        return true;
    }
    if (k == juce::KeyPress ('c', cmd, 0)) { copyBands(); return true; }
    if (k == juce::KeyPress ('v', cmd, 0)) { pasteBands(); return true; }
    if (k == juce::KeyPress ('z', cmd, 0)) { if (onUndo) onUndo(); return true; }
    if (k == juce::KeyPress ('z', cmd | juce::ModifierKeys::shiftModifier, 0) || k == juce::KeyPress ('y', cmd, 0)) { if (onRedo) onRedo(); return true; }
    if (k == juce::KeyPress::escapeKey) { clearMulti(); setSelected (-1); return true; }
    return false;
}

// ---------------------------------------------------------------- paint

void EqGraph::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const float w = bounds.getWidth(), h = bounds.getHeight();
    const double fs = proc.currentSampleRate.load();

    g.setGradientFill (juce::ColourGradient (theme::bgTop, 0, 0, theme::bgBottom, 0, h, false));
    g.fillRect (bounds);

    // analyser
    if (analyserMode != AnalyserMode::Off && ! postDisplay.empty())
    {
        if (analyserMode == AnalyserMode::PrePost)
        {
            g.setColour (theme::analyserPre.withAlpha (0.9f));
            g.strokePath (analyserPath (preDisplay, false), juce::PathStrokeType (1.0f));
        }
        auto p = analyserPath (postDisplay, true);
        g.setGradientFill (juce::ColourGradient (theme::analyserPost.withAlpha (0.55f), 0, h * 0.3f,
                                                 theme::analyserPost.withAlpha (0.05f), 0, h, false));
        g.fillPath (p);
    }

    // grid
    const double gridF[] = { 20, 30, 40, 50, 60, 70, 80, 90, 100, 200, 300, 400, 500, 600, 700, 800, 900,
                             1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 20000 };
    for (double f : gridF)
    {
        const bool major = (f == 100 || f == 1000 || f == 10000);
        g.setColour (major ? theme::gridStrong : theme::grid);
        g.drawVerticalLine ((int) xForFreq (f), 0, h);
    }
    const float step = rangeDb <= 3 ? 1.0f : rangeDb <= 6 ? 2.0f : rangeDb <= 12 ? 3.0f : 6.0f;
    for (float db = -rangeDb; db <= rangeDb + 0.01f; db += step)
    {
        const float y = yForDb (db);
        g.setColour (std::abs (db) < 0.01f ? theme::gridStrong.brighter (0.3f) : theme::grid);
        g.drawHorizontalLine ((int) y, 0, w);
    }
    if (fs * 0.5 < kFMax)
    {
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (xForFreq (fs * 0.5), 0, w, h));
    }

    // piano strip
    if (piano)
    {
        const float top = h - 40.0f, kh = 16.0f;
        for (int m = 12; m < 136; ++m)
        {
            const double f0 = 440.0 * std::pow (2.0, (m - 69 - 0.5) / 12.0), f1 = 440.0 * std::pow (2.0, (m - 69 + 0.5) / 12.0);
            if (f1 < kFMin || f0 > kFMax) continue;
            const int pc = m % 12;
            const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
            const float x0 = xForFreq (f0), x1 = xForFreq (f1);
            g.setColour (black ? juce::Colour (0xff0d0e11) : juce::Colour (0xff4a4d55));
            g.fillRect (juce::Rectangle<float> (x0, top, juce::jmax (0.5f, x1 - x0 - 0.5f), kh));
            if (pc == 0 && x1 - x0 > 2.5f)
            {
                g.setColour (theme::text.withAlpha (0.8f));
                g.setFont (juce::Font (juce::FontOptions (9.0f)));
                g.drawText ("C" + juce::String (m / 12 - 1), juce::Rectangle<float> (x0, top - 11, 24, 10), juce::Justification::left);
            }
        }
    }

    // per-band curves
    const float y0 = yForDb (0);
    auto curvePath = [&] (const std::vector<float>& v)
    {
        juce::Path p;
        for (size_t x = 0; x < v.size(); ++x)
        {
            const float y = juce::jlimit (-50.0f, h + 50.0f, yForDb (v[x]));
            if (x == 0) p.startNewSubPath (0, y); else p.lineTo ((float) x, y);
        }
        return p;
    };
    bool anySelected = false;
    for (int b = 0; b < kNumBands; ++b) anySelected |= bandUsed[(size_t) b] && isSelected (b);
    for (int b = 0; b < kNumBands; ++b)
    {
        if (! bandUsed[(size_t) b]) continue;
        const auto col = proc.bandActive (b) ? theme::bandColour (b) : theme::text.withAlpha (0.5f);
        auto p = curvePath (bandDb[(size_t) b]);
        if (bandDyn[(size_t) b])
        {
            auto pr = curvePath (bandRangeDb[(size_t) b]);
            {
                // fill the area between the static curve and the dynamic-range curve
                juce::Path area;
                const auto& vs = bandDb[(size_t) b]; const auto& vr = bandRangeDb[(size_t) b];
                for (size_t x = 0; x < vr.size(); ++x)
                {
                    const float y = juce::jlimit (-50.0f, h + 50.0f, yForDb (vr[x]));
                    if (x == 0) area.startNewSubPath (0, y); else area.lineTo ((float) x, y);
                }
                for (size_t x = vs.size(); x-- > 0;) area.lineTo ((float) x, juce::jlimit (-50.0f, h + 50.0f, yForDb (vs[x])));
                area.closeSubPath();
                g.setColour (col.withAlpha (0.16f));
                g.fillPath (area);
            }
            const float dashes[] = { 4.0f, 3.0f };
            juce::Path dashed;
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, pr, dashes, 2);
            g.setColour (col.withAlpha (0.55f));
            g.fillPath (dashed);
        }
        if (bandAllPass[(size_t) b])
        {
            juce::Path pp;
            const auto& ph = bandPhase[(size_t) b];
            for (size_t x = 0; x < ph.size(); ++x)
            {
                const float y = h * 0.5f - ph[x] / juce::MathConstants<float>::pi * h * 0.45f;
                if (x == 0) pp.startNewSubPath (0, y); else pp.lineTo ((float) x, y);
            }
            g.setColour (col.withAlpha (b == selected ? 0.9f : 0.5f));
            g.strokePath (pp, juce::PathStrokeType (1.3f));
            g.setFont (juce::Font (juce::FontOptions (10.0f)));
            g.drawText ("phase +180", 30, (int) (h * 0.05f) - 2, 80, 12, juce::Justification::left);
            g.drawText ("phase -180", 30, (int) (h * 0.95f) - 10, 80, 12, juce::Justification::left);
        }
        if (isSelected (b) || b == hover)
        {
            juce::Path fill (p);
            fill.lineTo (w, y0); fill.lineTo (0, y0); fill.closeSubPath();
            g.setColour (col.withAlpha (b == selected ? 0.22f : 0.10f));
            g.fillPath (fill);
            g.setColour (col.withAlpha (0.9f));
            g.strokePath (p, juce::PathStrokeType (1.3f));
        }
        else
        {
            g.setColour (col.withAlpha (0.45f));
            g.strokePath (p, juce::PathStrokeType (1.0f));
        }
    }

    // total curve with golden glow; filled only when nothing is selected
    {
        auto p = curvePath (totalDb);
        if (! anySelected)
        {
            juce::Path fill (p);
            fill.lineTo (w, y0); fill.lineTo (0, y0); fill.closeSubPath();
            g.setColour (theme::gold.withAlpha (0.09f));
            g.fillPath (fill);
        }
        theme::glowStroke (g, p, theme::gold, 2.0f, 1.0f);
    }

    // nodes
    for (int b = 0; b < kNumBands; ++b)
    {
        if (! bandUsed[(size_t) b]) continue;
        const auto pos = nodePos (b);
        const bool active = proc.bandActive (b);
        const auto col = active ? theme::bandColour (b) : theme::text;
        const float r = (isSelected (b) || b == hover) ? kNodeR + 1.0f : kNodeR;
        if (isSelected (b))
        {
            juce::ColourGradient glow (col.withAlpha (0.5f), pos.x, pos.y, col.withAlpha (0.0f), pos.x + r * 3.0f, pos.y, true);
            g.setGradientFill (glow);
            g.fillEllipse (juce::Rectangle<float> (r * 6.0f, r * 6.0f).withCentre (pos));
        }
        if (! shapeHasGain (proc.readBand (b).shape) && ! bandAllPass[(size_t) b])
        {
            // thin stem from the node to the curve start, like a handle
            g.setColour (col.withAlpha (0.5f));
            g.drawVerticalLine ((int) pos.x, pos.y, juce::jlimit (0.0f, h, yForDb (bandDb[(size_t) b][(size_t) juce::jlimit (0, (int) w - 1, (int) pos.x)])));
        }
        g.setColour (col.withAlpha (active ? 1.0f : 0.4f));
        g.fillEllipse (juce::Rectangle<float> (r * 2, r * 2).withCentre (pos));
        g.setColour (isSelected (b) ? juce::Colours::white.withAlpha (0.95f) : col.brighter (0.6f).withAlpha (0.8f));
        g.drawEllipse (juce::Rectangle<float> (r * 2, r * 2).withCentre (pos), isSelected (b) ? 1.5f : 1.0f);
        if (bandDyn[(size_t) b])
        {
            const float liveY = juce::jlimit (0.0f, h, yForDb (proc.readBand (b).gainDb
                                  + proc.dynAmount[(size_t) b].load() * raw (id::dynRange (b))));
            g.setColour (col.withAlpha (0.9f));
            g.drawEllipse (juce::Rectangle<float> (r * 2 + 6, r * 2 + 6).withCentre (pos), 1.2f);
            g.drawLine (pos.x, pos.y, pos.x, liveY, 1.5f);
            g.fillEllipse (juce::Rectangle<float> (5, 5).withCentre ({ pos.x, liveY }));
        }
        if (proc.soloBand.load() == b)
        {
            g.setColour (theme::gold);
            g.strokePath (icon::headphones ({ pos.x - 7, pos.y - r - 16, 14, 13 }), juce::PathStrokeType (1.2f));
        }
    }

    // ghost node for creating a band
    if (ghostVisible && dragging < 0 && ! rubber)
    {
        const int fb = firstFreeBand();
        const auto col = theme::bandColour (juce::jmax (0, fb));
        g.setColour (col.withAlpha (0.35f));
        g.fillEllipse (juce::Rectangle<float> (kNodeR * 2, kNodeR * 2).withCentre (ghost));
        g.setColour (col.withAlpha (0.6f));
        g.drawEllipse (juce::Rectangle<float> (kNodeR * 2, kNodeR * 2).withCentre (ghost), 1.0f);
        const int sh = ghostOnCurve ? (int) Shape::Bell : (int) shapeForPosition (ghost);
        g.setColour (theme::textBright.withAlpha (0.8f));
        g.strokePath (icon::shape (sh, { ghost.x - 9, ghost.y - 24, 18, 14 }), juce::PathStrokeType (1.2f));
    }

    if (rubber && moved)
    {
        g.setColour (theme::gold.withAlpha (0.10f));
        g.fillRect (rubberRect);
        g.setColour (theme::gold.withAlpha (0.6f));
        g.drawRect (rubberRect, 1.0f);
    }

    // scales on the right: EQ dB (gold) and analyser dB (grey)
    {
        g.setFont (juce::Font (juce::FontOptions (12.5f)));
        const float xs = w - kScaleW;
        for (float db = -rangeDb; db <= rangeDb + 0.01f; db += step)
        {
            if (std::abs (db) > rangeDb - 0.01f && std::abs (db) > 0.01f) continue;
            const float y = yForDb (db);
            g.setColour (theme::gold.withAlpha (0.85f));
            g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), juce::Rectangle<float> (xs, y - 8, 40, 16), juce::Justification::right);
        }
        g.setColour (theme::text.withAlpha (0.55f));
        for (int db = 0; db >= -90; db -= 10)
        {
            const float y = h * (0.028f + (-db) / 90.0f * 0.852f);
            if (db == 0 && y < rangeButton().getBottom() + 2 && false) continue;
            g.drawText (juce::String (db), juce::Rectangle<float> (xs + 40, y - 8, 30, 16), juce::Justification::right);
        }
        // range button
        const auto rb = rangeButton();
        g.setColour (juce::Colour (0xff23252c));
        g.fillRoundedRectangle (rb, 4.0f);
        g.setColour (theme::gold.withAlpha (rb.contains (getMouseXYRelative().toFloat()) ? 1.0f : 0.85f));
        g.drawText (juce::String ((int) rangeDb) + " dB", rb, juce::Justification::centred);
    }

    // frequency labels along the bottom with the mouse frequency
    {
        g.setFont (juce::Font (juce::FontOptions (12.5f)));
        const auto m = getMouseXYRelative().toFloat();
        const bool showMouse = isMouseOver() && m.x > 0 && m.x < w - kScaleW && hitBubble (m) == Field::None;
        juce::Rectangle<float> mouseBox;
        if (showMouse || dragging >= 0)
        {
            const double f = dragging >= 0 ? proc.readBand (dragging).freq : freqForX (m.x);
            const float x = dragging >= 0 ? xForFreq (f) : m.x;
            const auto t = fmtFreq (f);
            mouseBox = { x - 40, h - 20, 80, 16 };
            g.setColour (theme::textBright);
            g.drawText (t, mouseBox, juce::Justification::centred);
        }
        for (auto [f, label] : std::initializer_list<std::pair<double, const char*>> {
                 { 20, "20" }, { 50, "50" }, { 100, "100" }, { 200, "200" }, { 500, "500" }, { 1000, "1k" },
                 { 2000, "2k" }, { 5000, "5k" }, { 10000, "10k" }, { 20000, "20k" } })
        {
            const juce::Rectangle<float> r (xForFreq (f) - 20, h - 20, 40, 16);
            if (r.getRight() > w - kScaleW + 10) continue;
            g.setColour (theme::text.withAlpha (r.intersects (mouseBox) ? 0.2f : 0.7f));
            g.drawText (label, r, juce::Justification::centred);
        }
        // piano toggle
        const auto pb = pianoButton();
        g.setColour (piano ? theme::gold : theme::text.withAlpha (pb.contains (m) ? 1.0f : 0.6f));
        g.strokePath (icon::piano (pb), juce::PathStrokeType (1.1f));
    }

    if (selected >= 0 && bandUsed[(size_t) selected] && shapeHasDynamics (proc.readBand (selected).shape) && ! rubber)
    {
        const auto hp = rangeHandlePos (selected), n = nodePos (selected);
        const auto col = theme::bandColour (selected);
        const bool on = raw (id::dynOn (selected)) > 0.5f;
        const bool hot = rangeDrag >= 0 || hp.getDistanceFrom (getMouseXYRelative().toFloat()) < 7.0f;
        if (on) { g.setColour (col.withAlpha (0.6f)); g.drawLine (n.x, n.y, hp.x, hp.y, 1.0f); }
        juce::Path d;
        d.addTriangle (hp.x - 4.5f, hp.y - 1.5f, hp.x + 4.5f, hp.y - 1.5f, hp.x, hp.y - 7.0f);
        d.addTriangle (hp.x - 4.5f, hp.y + 1.5f, hp.x + 4.5f, hp.y + 1.5f, hp.x, hp.y + 7.0f);
        g.setColour (col.withAlpha (hot ? 1.0f : on ? 0.85f : 0.45f));
        g.fillPath (d);
        if (hot)
        {
            g.setColour (theme::textBright);
            g.setFont (juce::Font (juce::FontOptions (11.5f)));
            const float r = raw (id::dynRange (selected));
            g.drawText (on ? juce::String ("Range ") + (r > 0 ? "+" : "") + juce::String (r, 1) + " dB" : juce::String ("Drag: dynamic"),
                        juce::Rectangle<float> (hp.x + 8, hp.y - 8, 110, 16), juce::Justification::left);
        }
    }
    // bubble fades out after the cursor leaves the node (Pro-Q 4)
    if (const int bb = bubbleBand(); bb >= 0) { fadeBand = bb; bubbleAlpha = 1.0f; }
    if (fadeBand >= 0 && bandUsed[(size_t) fadeBand] && bubbleAlpha > 0.01f)
    {
        g.beginTransparencyLayer (bubbleAlpha);
        paintBubble (g, fadeBand);
        g.endTransparencyLayer();
    }
}
} // namespace kq
