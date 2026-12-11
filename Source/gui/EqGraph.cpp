#include "EqGraph.h"
#include "Theme.h"

namespace kq
{
namespace
{
constexpr double kFMin = 10.0, kFMax = 30000.0;
constexpr float kNodeR = 7.5f;
constexpr float kAnaMin = -96.0f, kAnaMax = 0.0f;
}

EqGraph::EqGraph (Processor& p) : proc (p)
{
    setWantsKeyboardFocus (true);
    preRing.assign ((size_t) fftSize, 0.0f);
    postRing.assign ((size_t) fftSize, 0.0f);
    fftBuf.assign ((size_t) fftSize * 2, 0.0f);
    pullBuf.assign ((size_t) AnalyserFifo::kSize, 0.0f);
    startTimerHz (50);
}

EqGraph::~EqGraph() { stopTimer(); }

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
    auto yA = [&] (float db) { return h * (kAnaMax - db) / (kAnaMax - kAnaMin); };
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
    repaint();
}

juce::Point<float> EqGraph::nodePos (int b) const
{
    const auto s = proc.readBand (b);
    const float x = xForFreq (juce::jlimit (kFMin, kFMax, s.freq));
    float y;
    if (shapeHasGain (s.shape)) y = yForDb (proc.apvts.getRawParameterValue (id::gain (b))->load());
    else if (s.shape == Shape::LowCut || s.shape == Shape::HighCut)
        y = yForDb (analogMagnitudeDb (s, s.freq));   // smooth: level of the analog prototype at f0 (rises with Q)
    else y = yForDb (0);
    return { x, juce::jlimit (kNodeR, (float) getHeight() - kNodeR, y) };
}

int EqGraph::hitNode (juce::Point<float> p) const
{
    int best = -1; float bestD = kNodeR * 1.8f;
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
        if (proc.apvts.getRawParameterValue (id::used (b))->load() < 0.5f) return b;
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
    if (onSelectionChanged) onSelectionChanged (b);
    repaint();
}

void EqGraph::createBandAt (juce::Point<float> p)
{
    const int b = firstFreeBand();
    if (b < 0) return;
    const double f = juce::jlimit (kFMin, kFMax, freqForX (p.x));
    Shape shape = Shape::Bell;
    if (f < 40.0) shape = Shape::LowShelf;
    else if (f > 12000.0) shape = Shape::HighShelf;
    for (auto& [pid, v] : std::initializer_list<std::pair<juce::String, float>> {
             { id::shape (b), (float) (int) shape }, { id::freq (b), (float) f },
             { id::gain (b), shapeHasGain (shape) ? (float) juce::jlimit (-30.0, 30.0, dbForY (p.y)) : 0.0f },
             { id::q (b), 1.0f }, { id::slope (b), 12.0f }, { id::placement (b), 0.0f },
             { id::enabled (b), 1.0f }, { id::used (b), 1.0f } })
        setParam (pid, v);
    computeCurves();
    setSelected (b);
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
    m.addSeparator();
    m.addItem (1, proc.bandActive (b) ? "Disable band" : "Enable band");
    m.addItem (2, "Reset gain", shapeHasGain (s.shape));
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
        g.computeCurves(); g.repaint();
    });
}

void EqGraph::mouseMove (const juce::MouseEvent& e)
{
    const int h = hitNode (e.position);
    if (h != hover) { hover = h; repaint(); }
    setMouseCursor (h >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::CrosshairCursor);
}

void EqGraph::mouseExit (const juce::MouseEvent&) { hover = -1; repaint(); }

void EqGraph::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const int b = hitNode (e.position);
    if (e.mods.isPopupMenu())
    {
        if (b >= 0) { setSelected (b); showBandMenu (b); }
        return;
    }
    if (b < 0)
    {
        if (! e.mods.isShiftDown()) { clearMulti(); setSelected (-1); }
        rubber = true;
        rubberRect = juce::Rectangle<float> (e.position, e.position);
        return;
    }
    if (e.mods.isCommandDown() && ! e.mods.isAltDown())
    {
        multi[(size_t) b] = ! multi[(size_t) b];
        if (selected >= 0) multi[(size_t) selected] = true;
        setSelected (b);
        repaint();
    }
    if (e.mods.isAltDown())
    {
        setParam (id::enabled (b), proc.bandActive (b) ? 0.0f : 1.0f);
        return;
    }
    if (! isSelected (b)) { clearMulti(); }
    setSelected (b);
    dragging = b;
    for (int k = 0; k < kNumBands; ++k)
    {
        mFreq0[(size_t) k] = proc.apvts.getRawParameterValue (id::freq (k))->load();
        mGain0[(size_t) k] = proc.apvts.getRawParameterValue (id::gain (k))->load();
        if (multi[(size_t) k] && k != b) beginGesture (k);
    }
    dragStart = e.position;
    lastDragX = e.position.x; lastDragY = e.position.y;
    const auto s = proc.readBand (b);
    dragFreq0 = s.freq;
    dragGain0 = proc.apvts.getRawParameterValue (id::gain (b))->load();
    dragQ0 = s.q;
    accFreqLog = std::log (dragFreq0); accGain = dragGain0; accQLog = std::log (dragQ0);
    beginGesture (b);
}

void EqGraph::mouseDrag (const juce::MouseEvent& e)
{
    if (rubber)
    {
        rubberRect = juce::Rectangle<float> (e.mouseDownPosition, e.position);
        for (int k = 0; k < kNumBands; ++k)
            multi[(size_t) k] = bandUsed[(size_t) k] && rubberRect.contains (nodePos (k));
        int first = -1;
        for (int k = 0; k < kNumBands; ++k) if (multi[(size_t) k]) { first = k; break; }
        if (first != selected) { selected = first; if (onSelectionChanged) onSelectionChanged (first); }
        repaint();
        return;
    }
    if (dragging < 0) return;
    const int b = dragging;
    const float fine = e.mods.isShiftDown() ? 0.1f : 1.0f;
    const float dx = (e.position.x - lastDragX) * fine, dy = (e.position.y - lastDragY) * fine;
    lastDragX = e.position.x; lastDragY = e.position.y;
    const auto s = proc.readBand (b);
    const bool lockFreq = e.mods.isCommandDown() && std::abs (e.position.y - dragStart.y) > std::abs (e.position.x - dragStart.x);
    const bool lockGain = e.mods.isCommandDown() && ! lockFreq;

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
            accGain -= dy / (getHeight() * 0.45) * rangeDb;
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

void EqGraph::mouseUp (const juce::MouseEvent&)
{
    if (dragging >= 0)
    {
        endGesture (dragging);
        for (int k = 0; k < kNumBands; ++k) if (multi[(size_t) k] && k != dragging) endGesture (k);
    }
    dragging = -1;
    if (rubber) { rubber = false; repaint(); }
}

void EqGraph::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int b = hitNode (e.position);
    if (b < 0) createBandAt (e.position);
    else if (shapeHasGain (proc.readBand (b).shape)) setParam (id::gain (b), 0.0f);
}

void EqGraph::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    int b = hitNode (e.position);
    if (b < 0) b = selected;
    if (b < 0) return;
    const float fine = e.mods.isShiftDown() ? 0.1f : 1.0f;
    if (e.mods.isAltDown() && shapeHasSlope (proc.readBand (b).shape))
    {
        const double sl = proc.readBand (b).slope + (w.deltaY > 0 ? 6.0 : -6.0);
        setParam (id::slope (b), (float) juce::jlimit (6.0, 48.0, sl));
        return;
    }
    const double q = proc.readBand (b).q * std::exp (w.deltaY * 1.5 * fine);
    if (auto* prm = proc.apvts.getParameter (id::q (b)))
    {
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 ((float) juce::jlimit (0.025, 40.0, q)));
        prm->endChangeGesture();
    }
}

bool EqGraph::keyPressed (const juce::KeyPress& k)
{
    if (selected >= 0 && (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey))
    {
        for (int b = 0; b < kNumBands; ++b)
            if (isSelected (b)) setParam (id::used (b), 0.0f);
        clearMulti();
        setSelected (-1);
        return true;
    }
    if (k == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0))
    {
        for (int b = 0; b < kNumBands; ++b) multi[(size_t) b] = bandUsed[(size_t) b];
        repaint();
        return true;
    }
    return false;
}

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
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    for (auto [f, label] : std::initializer_list<std::pair<double, const char*>> {
             { 20, "20" }, { 50, "50" }, { 100, "100" }, { 200, "200" }, { 500, "500" }, { 1000, "1k" },
             { 2000, "2k" }, { 5000, "5k" }, { 10000, "10k" }, { 20000, "20k" } })
    {
        g.setColour (theme::text.withAlpha (0.75f));
        g.drawText (label, (int) xForFreq (f) + 3, (int) h - 16, 40, 14, juce::Justification::left);
    }
    const float step = rangeDb <= 3 ? 1.0f : rangeDb <= 6 ? 2.0f : rangeDb <= 12 ? 3.0f : 6.0f;
    for (float db = -rangeDb; db <= rangeDb + 0.01f; db += step)
    {
        const float y = yForDb (db);
        g.setColour (std::abs (db) < 0.01f ? theme::gridStrong.brighter (0.3f) : theme::grid);
        g.drawHorizontalLine ((int) y, 0, w);
        if (std::abs (db) > rangeDb - 0.01f) continue;
        g.setColour (theme::gold.withAlpha (0.55f));
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), (int) w - 34, (int) y - 7, 30, 14, juce::Justification::right);
    }
    if (fs * 0.5 < kFMax)
    {
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (xForFreq (fs * 0.5), 0, w, h));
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
    for (int b = 0; b < kNumBands; ++b)
    {
        if (! bandUsed[(size_t) b]) continue;
        const auto col = proc.bandActive (b) ? theme::bandColour (b) : theme::text.withAlpha (0.5f);
        auto p = curvePath (bandDb[(size_t) b]);
        if (bandDyn[(size_t) b])
        {
            auto pr = curvePath (bandRangeDb[(size_t) b]);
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
            g.drawText ("phase +180", 6, (int) (h * 0.05f) - 2, 80, 12, juce::Justification::left);
            g.drawText ("phase -180", 6, (int) (h * 0.95f) - 10, 80, 12, juce::Justification::left);
        }
        if (isSelected (b) || b == hover)
        {
            juce::Path fill (p);
            fill.lineTo (w, y0); fill.lineTo (0, y0); fill.closeSubPath();
            g.setColour (col.withAlpha (b == selected ? 0.20f : 0.10f));
            g.fillPath (fill);
            g.setColour (col.withAlpha (0.85f));
            g.strokePath (p, juce::PathStrokeType (1.4f));
        }
        else
        {
            g.setColour (col.withAlpha (0.30f));
            g.strokePath (p, juce::PathStrokeType (1.0f));
        }
    }

    // total curve with golden glow
    {
        auto p = curvePath (totalDb);
        juce::Path fill (p);
        fill.lineTo (w, y0); fill.lineTo (0, y0); fill.closeSubPath();
        g.setGradientFill (juce::ColourGradient (theme::gold.withAlpha (0.16f), 0, yForDb (rangeDb),
                                                 theme::gold.withAlpha (0.02f), 0, y0, false));
        g.fillPath (fill);
        theme::glowStroke (g, p, theme::gold, 2.0f, 1.0f);
    }

    // nodes
    for (int b = 0; b < kNumBands; ++b)
    {
        if (! bandUsed[(size_t) b]) continue;
        const auto pos = nodePos (b);
        const bool active = proc.bandActive (b);
        const auto col = active ? theme::bandColour (b) : theme::text;
        const float r = (isSelected (b) || b == hover) ? kNodeR + 1.5f : kNodeR;
        if (isSelected (b))
        {
            juce::ColourGradient glow (col.withAlpha (0.55f), pos.x, pos.y, col.withAlpha (0.0f), pos.x + r * 3.2f, pos.y, true);
            g.setGradientFill (glow);
            g.fillEllipse (juce::Rectangle<float> (r * 6.4f, r * 6.4f).withCentre (pos));
        }
        g.setColour (col.withAlpha (active ? 0.95f : 0.4f));
        g.fillEllipse (juce::Rectangle<float> (r * 2, r * 2).withCentre (pos));
        g.setColour (isSelected (b) ? juce::Colours::white : juce::Colours::black.withAlpha (0.6f));
        g.drawEllipse (juce::Rectangle<float> (r * 2, r * 2).withCentre (pos), isSelected (b) ? 1.6f : 1.0f);
        if (bandDyn[(size_t) b])
        {
            // dynamic ring + live position marker
            const float liveY = juce::jlimit (0.0f, h, yForDb (proc.readBand (b).gainDb
                                  + proc.dynAmount[(size_t) b].load() * proc.apvts.getRawParameterValue (id::dynRange (b))->load()));
            g.setColour (col.withAlpha (0.9f));
            g.drawEllipse (juce::Rectangle<float> (r * 2 + 6, r * 2 + 6).withCentre (pos), 1.2f);
            g.drawLine (pos.x, pos.y, pos.x, liveY, 1.5f);
            g.fillEllipse (juce::Rectangle<float> (5, 5).withCentre ({ pos.x, liveY }));
        }
        g.setColour (juce::Colours::black.withAlpha (0.85f));
        g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
        g.drawText (juce::String (b + 1), juce::Rectangle<float> (r * 2, r * 2).withCentre (pos), juce::Justification::centred);
    }

    if (rubber)
    {
        g.setColour (theme::gold.withAlpha (0.10f));
        g.fillRect (rubberRect);
        g.setColour (theme::gold.withAlpha (0.6f));
        g.drawRect (rubberRect, 1.0f);
    }

    // readout for hovered / dragged node
    const int info = dragging >= 0 ? dragging : hover;
    if (info >= 0)
    {
        const auto s = proc.readBand (info);
        const auto pos = nodePos (info);
        juce::String t = s.freq >= 1000 ? juce::String (s.freq / 1000.0, 2) + " kHz" : juce::String (s.freq, 1) + " Hz";
        if (shapeHasGain (s.shape)) t << "   " << (s.gainDb >= 0 ? "+" : "") << juce::String (s.gainDb, 1) << " dB";
        t << "   Q " << juce::String (s.q, 2);
        auto r = juce::Rectangle<float> (0, 0, 190, 22).withCentre ({ pos.x, pos.y - 26 });
        r = r.constrainedWithin (bounds.reduced (4));
        g.setColour (theme::panel);
        g.fillRoundedRectangle (r, 5);
        g.setColour (theme::gold.withAlpha (0.5f));
        g.drawRoundedRectangle (r, 5, 1);
        g.setColour (theme::textBright);
        g.setFont (juce::Font (juce::FontOptions (12.0f)));
        g.drawText (t, r, juce::Justification::centred);
    }
}
} // namespace kq
