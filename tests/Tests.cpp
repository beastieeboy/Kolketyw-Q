// Offline tests for Kolektyw Q: null test, analog match, stability, CPU, editor snapshot.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <random>
#include <cstdio>
#include "PluginProcessor.h"
#include "gui/PluginEditor.h"

using namespace kq;

static int failures = 0;
static void check (bool ok, const juce::String& what)
{
    std::printf ("[%s] %s\n", ok ? " OK " : "FAIL", what.toRawUTF8());
    if (! ok) ++failures;
}

static void setP (Processor& p, const juce::String& pid, float v)
{
    auto* prm = p.apvts.getParameter (pid);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

static void testNull()
{
    Processor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 256);
    p.prepareToPlay (48000.0, 256);
    std::mt19937 rng (1);
    std::normal_distribution<float> nd (0.0f, 0.1f);
    juce::AudioBuffer<float> in (2, 48000), buf;
    for (int c = 0; c < 2; ++c) for (int i = 0; i < in.getNumSamples(); ++i) in.setSample (c, i, nd (rng));
    buf.makeCopyOf (in);
    juce::MidiBuffer m;
    for (int pos = 0; pos < buf.getNumSamples(); pos += 256)
    {
        juce::AudioBuffer<float> blk (buf.getArrayOfWritePointers(), 2, pos, 256);
        p.processBlock (blk, m);
    }
    double maxDiff = 0;
    for (int c = 0; c < 2; ++c) for (int i = 0; i < in.getNumSamples(); ++i)
        maxDiff = std::max (maxDiff, (double) std::abs (buf.getSample (c, i) - in.getSample (c, i)));
    check (maxDiff == 0.0, "Null test, no bands: bit-exact (max diff " + juce::String (maxDiff) + ")");

    // flat bell (0 dB) must also be transparent within float precision
    setP (p, id::used (0), 1); setP (p, id::gain (0), 0.0f);
    buf.makeCopyOf (in);
    for (int pos = 0; pos < buf.getNumSamples(); pos += 256)
    {
        juce::AudioBuffer<float> blk (buf.getArrayOfWritePointers(), 2, pos, 256);
        p.processBlock (blk, m);
    }
    double e = 0, s = 0;
    for (int c = 0; c < 2; ++c) for (int i = 0; i < in.getNumSamples(); ++i)
    { const double d = buf.getSample (c, i) - in.getSample (c, i); e += d * d; s += (double) in.getSample (c, i) * in.getSample (c, i); }
    const double nullDb = 10.0 * std::log10 (std::max (e, 1e-300) / s);
    check (nullDb < -130.0, "Null test, bell 0 dB: residual " + juce::String (nullDb, 1) + " dB");
}

static void testAnalogMatch()
{
    struct Case { Shape s; double f, g, q, slope; };
    const Case cases[] = {
        { Shape::Bell, 1000, 6, 1, 12 }, { Shape::Bell, 100, -12, 4, 12 }, { Shape::Bell, 12000, 9, 0.7, 12 }, { Shape::Bell, 18000, 6, 1, 12 },
        { Shape::LowShelf, 30, 6, 1, 12 }, { Shape::LowShelf, 200, -9, 0.5, 12 }, { Shape::HighShelf, 8000, 6, 1, 12 }, { Shape::HighShelf, 16000, -6, 0.7, 12 },
        { Shape::LowCut, 40, 0, 1, 12 }, { Shape::LowCut, 80, 0, 1, 24 }, { Shape::LowCut, 120, 0, 1, 48 }, { Shape::LowCut, 60, 0, 2, 18 },
        { Shape::HighCut, 10000, 0, 1, 12 }, { Shape::HighCut, 16000, 0, 1, 24 }, { Shape::HighCut, 18000, 0, 1, 48 },
        { Shape::Notch, 1000, 0, 4, 12 }, { Shape::Notch, 500, 0, 2, 24 }, { Shape::BandPass, 1000, 0, 1, 12 }, { Shape::BandPass, 2000, 0, 2, 48 },
        { Shape::TiltShelf, 1000, 6, 1, 12 }, { Shape::FlatTilt, 1000, 6, 1, 12 }, { Shape::FlatTilt, 1000, -9, 1, 12 },
    };
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        double worst = 0; juce::String worstName;
        for (auto& c : cases)
        {
            BandSettings b; b.shape = c.s; b.freq = c.f; b.gainDb = c.g; b.q = c.q; b.slope = c.slope;
            const auto sec = designBand (b, fs);
            double err = 0;
            for (double f = 20; f < std::min (20000.0, fs * 0.35); f *= 1.01)
            {
                const double a = analogMagnitudeDb (b, f), d = sec.magnitudeDb (f, fs);
                if (a < -40.0) continue;            // ignore deep stop bands
                err = std::max (err, std::abs (a - d));
            }
            if (err > worst) { worst = err; worstName = shapeNames()[(int) c.s] + " " + juce::String (c.f) + " Hz"; }
            std::printf ("   fs %6.0f  %-10s f %7.0f g %5.1f q %4.2f sl %2.0f  max err %.4f dB\n", fs, shapeNames()[(int) c.s].toRawUTF8(), c.f, c.g, c.q, c.slope, err);
        }
        check (worst < 1.5, "Analog match (placeholder design, target is the Pro-Q model) @" + juce::String (fs) + ": worst " + juce::String (worst, 4) + " dB (" + worstName + ")");
    }
}

static void testStability()
{
    std::mt19937 rng (7);
    std::uniform_real_distribution<double> u (0, 1);
    int bad = 0;
    for (int i = 0; i < 20000; ++i)
    {
        BandSettings b;
        b.shape = (Shape) (int) (u (rng) * 10) ;
        b.freq = 10.0 * std::pow (3000.0, u (rng));
        b.gainDb = -30 + 60 * u (rng);
        b.q = 0.025 * std::pow (1600.0, u (rng));
        b.slope = 6 + 42 * u (rng);
        const double fs = (u (rng) < 0.5) ? 44100.0 : 96000.0;
        const auto sec = designBand (b, fs);
        for (int k = 0; k < sec.count; ++k)
        {
            const auto& s = sec.s[(size_t) k];
            const bool stable = std::abs (s.a2) < 1.0 && std::abs (s.a1) < 1.0 + s.a2;
            const bool finite = std::isfinite (s.b0) && std::isfinite (s.b1) && std::isfinite (s.b2);
            if (! stable || ! finite)
            {
                if (bad < 12) std::printf ("   unstable: %s f %.1f g %.1f q %.3f sl %.1f fs %.0f sec %d/%d a1 %.6f a2 %.6f\n",
                                           shapeNames()[(int) b.shape].toRawUTF8(), b.freq, b.gainDb, b.q, b.slope, fs, k, sec.count, s.a1, s.a2);
                ++bad;
            }
        }
    }
    check (bad == 0, "Stability fuzz (20000 random bands): " + juce::String (bad) + " unstable sections");
}

static void testCpu()
{
    Processor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 256);
    for (int b = 0; b < kNumBands; ++b)
    {
        setP (p, id::used (b), 1); setP (p, id::freq (b), 40.0f * std::pow (1.3f, (float) b)); setP (p, id::gain (b), (b % 2 ? 3.0f : -3.0f));
    }
    p.prepareToPlay (48000.0, 256);
    juce::AudioBuffer<float> buf (2, 256);
    juce::MidiBuffer m;
    std::mt19937 rng (3); std::normal_distribution<float> nd (0, 0.1f);
    for (int c = 0; c < 2; ++c) for (int i = 0; i < 256; ++i) buf.setSample (c, i, nd (rng));
    const int blocks = 48000 * 10 / 256;
    p.processBlock (buf, m);
    const auto t0 = juce::Time::getHighResolutionTicks();
    for (int i = 0; i < blocks; ++i) p.processBlock (buf, m);
    const double sec = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
    std::printf ("   CPU: 24 bells, stereo, 48 kHz, block 256: %.3f %% of one core (%.2f ns / sample / channel / band)\n",
                 100.0 * sec / 10.0, sec * 1e9 / (48000.0 * 10 * 2 * 24));
}

static void snapshot (const juce::String& path)
{
    Processor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 256);
    p.prepareToPlay (48000.0, 256);
    struct B { int b; Shape s; float f, g, q, sl; };
    const B bands[] = { { 0, Shape::LowCut, 35, 0, 1, 24 }, { 1, Shape::LowShelf, 110, 3.5f, 1, 12 }, { 2, Shape::Bell, 320, -4.0f, 2.5f, 12 },
                        { 3, Shape::Bell, 2400, 2.5f, 1.2f, 12 }, { 4, Shape::Notch, 5200, 0, 8, 12 }, { 5, Shape::HighShelf, 11000, 4.0f, 0.8f, 12 },
                        { 6, Shape::HighCut, 19000, 0, 1, 12 }, { 7, Shape::AllPass, 700, 0, 1, 12 } };
    for (auto& b : bands)
    {
        setP (p, id::used (b.b), 1); setP (p, id::shape (b.b), (float) (int) b.s); setP (p, id::freq (b.b), b.f);
        setP (p, id::gain (b.b), b.g); setP (p, id::q (b.b), b.q); setP (p, id::slope (b.b), b.sl);
    }
    setP (p, id::dynOn (3), 1); setP (p, id::dynRange (3), -5.0f); setP (p, id::dynThr (3), -50.0f);
    // feed pink-ish noise so the analyser has content
    juce::AudioBuffer<float> buf (2, 256); juce::MidiBuffer m;
    std::mt19937 rng (5); std::normal_distribution<float> nd (0, 0.05f);
    float b0 = 0, b1 = 0, b2 = 0;
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* editor = dynamic_cast<Editor*> (ed.get());
    editor->setSize (880, 640);
    for (int k = 0; k < 400; ++k)
    {
        for (int i = 0; i < 256; ++i)
        {
            const float w = nd (rng);
            b0 = 0.99765f * b0 + w * 0.0990460f; b1 = 0.96300f * b1 + w * 0.2965164f; b2 = 0.57000f * b2 + w * 1.0526913f;
            const float v = b0 + b1 + b2 + w * 0.1848f;
            buf.setSample (0, i, v); buf.setSample (1, i, v);
        }
        p.processBlock (buf, m);
        if (k % 6 == 5) editor->getGraph().tick();
    }
    editor->getGraph().setSelected (3);
    editor->getGraph().refreshCurves();
    auto img = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
    juce::File f (path);
    f.deleteFile();
    juce::FileOutputStream os (f);
    juce::PNGImageFormat().writeImageToStream (img, os);
    std::printf ("   snapshot written: %s\n", path.toRawUTF8());
}

namespace kq { extern bool designDebug; }
#ifndef SHAPES
#define SHAPES 0
#endif
static void scan()
{
  const double fs=48000;
  double worst=0; double wf=0,wg=0,wq=0,wx=0;
  for (double q : {0.3,0.5,0.707,1.0})
  for (double f=20; f<std::atof(getenv("FMAX")?getenv("FMAX"):"22000"); f*=1.02)
  for (int sh : {SHAPES}) {
    double prev[40]; bool have=false;
    for (double g=-30; g<=30; g+=0.25){ if (std::abs(g)<1.01) { have=false; continue; }
      BandSettings s; s.shape=(Shape)sh; s.freq=f; s.gainDb=g; s.q=q; s.slope=12;
      auto sec=designBand(s,fs);
      int i=0;
      for (double x=20;x<23000;x*=1.25,++i){ double m=sec.magnitudeDb(x,fs);
        if(have){ double d=std::abs(m-prev[i]); if(d>worst){worst=d;wf=f;wg=g;wq=q;wx=x;} }
        prev[i]=m; }
      have=true;
    }
  }
  printf("worst step %.3f dB per 0.25 dB gain step at f0=%.0f g=%.2f q=%.2f probe %.0f\n",worst,wf,wg,wq,wx);
  // freq sweep continuity
  worst=0;
  for (double q : {0.3,0.5,0.707,1.0}) for(int sh:{SHAPES}) for (double g:{-12.0,-6.0,6.0,12.0}){
    double prev[40]; bool have=false;
    for (double f=20; f<std::atof(getenv("FMAX")?getenv("FMAX"):"22000"); f*=1.005){
      BandSettings s; s.shape=(Shape)sh; s.freq=f; s.gainDb=g; s.q=q; s.slope=12;
      auto sec=designBand(s,fs); int i=0;
      for (double x=20;x<23000;x*=1.25,++i){ double m=sec.magnitudeDb(x,fs);
        if(have){ double d=std::abs(m-prev[i]); if(d>worst){worst=d;wf=f;wg=g;wq=q;wx=x;} } prev[i]=m; }
      have=true; }
  }
  printf("freq sweep worst step %.3f dB at f0=%.0f g=%.2f q=%.2f probe %.0f\n",worst,wf,wg,wq,wx);
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc > 1 && juce::String (argv[1]) == "scan") { scan(); return 0; }
    if (argc > 6 && juce::String (argv[1]) == "dbg")
    {
        designDebug = true;
        BandSettings b; b.shape = (Shape) juce::String (argv[2]).getIntValue(); b.freq = juce::String (argv[3]).getDoubleValue();
        b.gainDb = juce::String (argv[4]).getDoubleValue(); b.q = juce::String (argv[5]).getDoubleValue(); b.slope = juce::String (argv[6]).getDoubleValue();
        const double fs = argc > 7 ? juce::String (argv[7]).getDoubleValue() : 48000.0;
        auto sec = designBand (b, fs);
        for (double f : { 20.0, 100.0, 1000.0, 5000.0, 10000.0, 15000.0, 18000.0, 20000.0, 22000.0, fs * 0.499 })
            std::printf ("  f %8.1f  analog %8.3f  digital %8.3f\n", f, analogMagnitudeDb (b, f), sec.magnitudeDb (f, fs));
        return 0;
    }
    testNull();
    testAnalogMatch();
    testStability();
    testCpu();
    if (argc > 1) snapshot (argv[1]);
    std::printf ("\n%s (%d failures)\n", failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", failures);
    return failures == 0 ? 0 : 1;
}
