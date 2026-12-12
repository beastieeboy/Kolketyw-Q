#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_dsp/juce_dsp.h>
#include "../PluginProcessor.h"

namespace kq
{
class EqGraph : public juce::Component, private juce::Timer
{
public:
    explicit EqGraph (Processor& p);
    ~EqGraph() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

    int getSelected() const { return selected; }
    void setSelected (int b);
    std::function<void (int)> onSelectionChanged;
    std::function<void (int)> onTogglePanel;      // chevron in the band bubble
    std::function<void()> onUndo, onRedo;
    std::function<void()> onFrame;            // called every display frame (panel follows the node)
    float nodeX (int b) const { return nodePos (b).x; }
    /** Width reserved on the right for the dB / analyser scales (drawn by the graph itself). */
    static constexpr int kScaleW = 74;

    void setDisplayRange (float db) { rangeDb = db; repaint(); }
    void setPiano (bool on) { piano = on; repaint(); }
    float getDisplayRange() const { return rangeDb; }
    enum class AnalyserMode { Off, Post, PrePost };
    void setAnalyserMode (AnalyserMode m) { analyserMode = m; }
    AnalyserMode getAnalyserMode() const { return analyserMode; }

    /** Draws one static frame (used by the offline snapshot test). */
    void refreshCurves() { computeCurves(); }
    void tick() { timerCallback(); }

private:
    void timerCallback() override;
    void computeCurves();
    void runAnalyser (AnalyserFifo& fifo, std::vector<float>& ring, int& ringPos, int& fresh, std::vector<float>& display);
    juce::Path analyserPath (const std::vector<float>& display, bool closed) const;

    float xForFreq (double f) const;
    double freqForX (float x) const;
    float yForDb (double db) const;
    double dbForY (float y) const;
    juce::Point<float> nodePos (int b) const;
    int hitNode (juce::Point<float> p) const;
    int firstFreeBand() const;
    void createBandAt (juce::Point<float> p, int forcedShape = -1);
    void startNodeDrag (int b, juce::Point<float> pos);
    int bubbleOwner = -1, fieldBand = -1, fadeBand = -1;
    float bubbleAlpha = 0.0f;
    bool curveCreate = false, ghostOnCurve = false;
    void showBandMenu (int b);

    void setParam (const juce::String& pid, float value);
    float raw (const juce::String& pid) const { return proc.apvts.getRawParameterValue (pid)->load(); }

    // band bubble (value read-out at the selected node)
    struct Bubble { juce::Rectangle<float> box, power, freq, solo, close, gain, shape, q, more; bool below = false; };
    Bubble bubbleFor (int b) const;
    int bubbleBand() const;
    enum class Field { None, Power, Freq, Solo, Close, Gain, Shape, Q, More };
    Field hitBubble (juce::Point<float> p) const;
    void paintBubble (juce::Graphics& g, int b);
    void openEntry (int b, Field f);
    void commitEntry();
    bool applyText (int b, Field f, juce::String t);
    void showShapeMenu (int b);
    Field dragField = Field::None;
    float fieldStart = 0;
    juce::TextEditor entry;
    std::unique_ptr<juce::KeyListener> entryKeys;
    int entryBand = -1; Field entryField = Field::None;

    // ghost node + creation
    bool ghostVisible = false;
    juce::Point<float> ghost;
    bool pendingCreate = false, moved = false, altClick = false;
    Shape shapeForPosition (juce::Point<float> p) const;

    // scales and range button
    juce::Rectangle<float> rangeButton() const;
    juce::Rectangle<float> pianoButton() const;
    bool piano = false;
    float plotW() const { return (float) getWidth(); }
    void copyBands();
    void pasteBands();
    void selectRange (int b);
    int rangeDrag = -1;
    juce::Point<float> rangeHandlePos (int b) const;
    int hitRangeHandle (juce::Point<float> p) const;
    void beginGesture (int b);
    void endGesture (int b);

    Processor& proc;
    int selected = -1, hover = -1, dragging = -1;
    std::array<bool, kNumBands> multi {};      // multi-selection (rubber band)
    bool rubber = false;
    juce::Rectangle<float> rubberRect;
    std::array<double, kNumBands> mFreq0 {}, mGain0 {};
    bool isSelected (int b) const { return b == selected || multi[(size_t) b]; }
    void clearMulti() { multi.fill (false); }
    float rangeDb = 12.0f;
    AnalyserMode analyserMode = AnalyserMode::PrePost;

    // drag state
    juce::Point<float> dragStart;
    double dragFreq0 = 1000, dragGain0 = 0, dragQ0 = 1;
    float lastDragX = 0, lastDragY = 0;
    double accFreqLog = 0, accGain = 0, accQLog = 0;

    // curves
    std::vector<float> totalDb;
    std::array<std::vector<float>, kNumBands> bandDb, bandRangeDb, bandPhase;
    std::array<bool, kNumBands> bandDyn {}, bandAllPass {};
    std::array<bool, kNumBands> bandUsed {};

    // analyser
    static constexpr int fftOrder = 13, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann, true };
    std::vector<float> preRing, postRing, fftBuf, pullBuf, preDisplay, postDisplay;
    int prePos = 0, postPos = 0, preFresh = 0, postFresh = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EqGraph)
};
} // namespace kq
