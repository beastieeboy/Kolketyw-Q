#include "PluginProcessor.h"
#include "gui/PluginEditor.h"

namespace kq
{
namespace { constexpr int kChunk = 512; }

Processor::Processor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "KolektywQ", createLayout())
{
    for (int b = 0; b < kNumBands; ++b)
    {
        auto& p = bp[(size_t) b];
        p.used = apvts.getRawParameterValue (id::used (b));
        p.enabled = apvts.getRawParameterValue (id::enabled (b));
        p.freq = apvts.getRawParameterValue (id::freq (b));
        p.gain = apvts.getRawParameterValue (id::gain (b));
        p.q = apvts.getRawParameterValue (id::q (b));
        p.shape = apvts.getRawParameterValue (id::shape (b));
        p.slope = apvts.getRawParameterValue (id::slope (b));
        p.place = apvts.getRawParameterValue (id::placement (b));
        p.dyn = apvts.getRawParameterValue (id::dynOn (b));
        p.dthr = apvts.getRawParameterValue (id::dynThr (b));
        p.drange = apvts.getRawParameterValue (id::dynRange (b));
        p.datk = apvts.getRawParameterValue (id::dynAtk (b));
        p.drel = apvts.getRawParameterValue (id::dynRel (b));
    }
    outGainParam = apvts.getRawParameterValue (id::outGain);
    scaleParam = apvts.getRawParameterValue (id::gainScale);
    bypassParam = apvts.getRawParameterValue (id::bypass);
    panParam = apvts.getRawParameterValue (id::outPan);
    invParam = apvts.getRawParameterValue (id::phaseInv);
}

bool Processor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    return l.getMainInputChannelSet() == out;
}

void Processor::prepareToPlay (double sampleRate, int)
{
    fs = sampleRate;
    currentSampleRate.store (sampleRate);
    work.setSize (2, kChunk);
    scratch.assign ((size_t) kChunk, 0.0f);
    amt.assign ((size_t) kChunk, 0.0);
    for (auto& b : bands) { b.designed = false; b.wasActive = false; b.reset(); }
    lastOutGain = juce::Decibels::decibelsToGain ((double) outGainParam->load());
    setLatencySamples (0);
}

BandSettings Processor::readBand (int b) const
{
    const auto& p = bp[(size_t) b];
    BandSettings s;
    s.shape = (Shape) juce::jlimit (0, 9, (int) p.shape->load());
    s.freq = (double) p.freq->load();
    s.gainDb = (double) p.gain->load() * (double) scaleParam->load() / 100.0;
    s.q = (double) p.q->load();
    s.slope = (double) p.slope->load();
    if (! shapeHasGain (s.shape)) s.gainDb = 0.0;
    if (! shapeHasSlope (s.shape)) s.slope = 12.0;
    return s;
}

bool Processor::bandActive (int b) const
{
    const auto& p = bp[(size_t) b];
    return p.used->load() > 0.5f && p.enabled->load() > 0.5f;
}

bool Processor::bandDynamic (int b) const
{
    const auto& p = bp[(size_t) b];
    return p.dyn->load() > 0.5f && shapeHasDynamics ((Shape) juce::jlimit (0, 9, (int) p.shape->load()));
}

Placement Processor::bandPlacement (int b) const
{
    return (Placement) juce::jlimit (0, 4, (int) bp[(size_t) b].place->load());
}

void Processor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)  { process (buffer); }
void Processor::processBlock (juce::AudioBuffer<double>& buffer, juce::MidiBuffer&) { process (buffer); }

template <typename T>
void Processor::process (juce::AudioBuffer<T>& buffer)
{
    juce::ScopedNoDenormals noDenormals;
    const int numCh = juce::jmin (2, buffer.getNumChannels());
    const int total = buffer.getNumSamples();
    if (numCh == 0 || total == 0) return;

    // analyser: pre
    for (int pos = 0; pos < total; pos += kChunk)
    {
        const int n = juce::jmin (kChunk, total - pos);
        for (int i = 0; i < n; ++i)
        {
            double v = 0; for (int c = 0; c < numCh; ++c) v += (double) buffer.getSample (c, pos + i);
            scratch[(size_t) i] = (float) (v / numCh);
        }
        preFifo.push (scratch.data(), n);
    }

    const bool bypassed = bypassParam->load() > 0.5f;
    bool anyActive = false;
    for (int b = 0; b < kNumBands && ! bypassed; ++b)
    {
        auto& st = bands[(size_t) b];
        const bool active = bandActive (b);
        if (active)
        {
            const BandSettings s = readBand (b);
            if (! st.designed || ! (s == st.settings))
            {
                st.settings = s;
                st.target = designBand (s, fs);
                st.designed = true;
            }
            bool dyn = bandDynamic (b);
            if (dyn)
            {
                const auto& p = bp[(size_t) b];
                BandSettings ds = s;
                ds.gainDb = juce::jlimit (-60.0, 60.0, s.gainDb + (double) p.drange->load() * (double) scaleParam->load() / 100.0);
                if (! st.dynamic || ! (ds == st.dynSettings))
                {
                    st.dynSettings = ds;
                    st.dynTarget = designBand (ds, fs);
                    // detector: constant-peak band pass around the band frequency (bilinear, pre-warped)
                    const double w = 2.0 * juce::MathConstants<double>::pi * juce::jlimit (10.0, fs * 0.45, s.freq) / fs;
                    const double alpha = std::sin (w) / (2.0 * juce::jlimit (0.3, 8.0, s.q));
                    const double a0 = 1.0 + alpha;
                    st.det = { alpha / a0, 0.0, -alpha / a0, -2.0 * std::cos (w) / a0, (1.0 - alpha) / a0 };
                }
                st.thrDb = p.dthr->load();
                st.rangeDb = ds.gainDb - s.gainDb;
                st.atkC = 1.0 - std::exp (-1.0 / (juce::jmax (0.05, (double) p.datk->load()) * 0.001 * fs));
                st.relC = 1.0 - std::exp (-1.0 / (juce::jmax (0.5, (double) p.drel->load()) * 0.001 * fs));
                if (st.dynTarget.count != st.target.count) dyn = false;
            }
            if (dyn != st.dynamic) { st.dynamic = dyn; st.env = 0; if (! dyn) dynAmount[(size_t) b].store (0.0f); }
            const Placement pl = bandPlacement (b);
            if (! st.wasActive || st.target.count != st.cur.count || pl != st.place)
            {
                st.cur = st.target;     // fresh start: no interpolation
                st.reset();
                st.place = pl;
            }
            anyActive = true;
        }
        st.wasActive = active;
        if (! active) dynAmount[(size_t) b].store (0.0f);
    }

    const double targetGain = juce::Decibels::decibelsToGain ((double) outGainParam->load());
    const bool gainChange = targetGain != lastOutGain;

    const int solo = soloBand.load();
    const bool soloOn = ! bypassed && solo >= 0 && solo < kNumBands && bandActive (solo);
    const double pan = numCh > 1 ? (double) panParam->load() / 100.0 : 0.0;
    const bool inv = invParam->load() > 0.5f;
    if (bypassed || (! anyActive && ! gainChange && targetGain == 1.0 && ! soloOn && pan == 0.0 && ! inv))
    {
        if (bypassed) for (auto& b : bands) b.wasActive = false;
    }
    else
    {
        for (int pos = 0; pos < total; pos += kChunk)
        {
            const int n = juce::jmin (kChunk, total - pos);
            for (int c = 0; c < numCh; ++c)
            {
                auto* src = buffer.getReadPointer (c, pos);
                auto* dst = work.getWritePointer (c);
                for (int i = 0; i < n; ++i) dst[i] = (double) src[i];
            }
            processChunk (numCh, n);
            if (soloOn)
            {
                // audition: band pass around the soloed band (0 dB at its frequency)
                if (solo != lastSolo) { std::memset (soloZ, 0, sizeof (soloZ)); lastSolo = solo; }
                const auto s = readBand (solo);
                const double w = 2.0 * juce::MathConstants<double>::pi * juce::jlimit (10.0, fs * 0.45, s.freq) / fs;
                const double alpha = std::sin (w) / (2.0 * juce::jlimit (0.3, 20.0, s.q));
                const double a0 = 1.0 + alpha, b0 = alpha / a0, b2 = -alpha / a0, a1 = -2.0 * std::cos (w) / a0, a2 = (1.0 - alpha) / a0;
                for (int c = 0; c < numCh; ++c)
                {
                    auto* d = work.getWritePointer (c);
                    double z1 = soloZ[c][0], z2 = soloZ[c][1];
                    for (int i = 0; i < n; ++i)
                    {
                        const double in = d[i], y = b0 * in + z1;
                        z1 = -a1 * y + z2; z2 = b2 * in - a2 * y; d[i] = y;
                    }
                    soloZ[c][0] = z1; soloZ[c][1] = z2;
                }
            }
            else lastSolo = -1;
            if (pan != 0.0 || inv)
            {
                // balance pan (0 dB at centre) and polarity
                const double s = inv ? -1.0 : 1.0;
                const double gl = s * (pan > 0 ? 1.0 - pan : 1.0), gr = s * (pan < 0 ? 1.0 + pan : 1.0);
                auto* l = work.getWritePointer (0);
                for (int i = 0; i < n; ++i) l[i] *= gl;
                if (numCh > 1) { auto* r = work.getWritePointer (1); for (int i = 0; i < n; ++i) r[i] *= gr; }
            }

            // output gain, ramped across the chunk when it changes
            const double g0 = lastOutGain, g1 = targetGain;
            for (int c = 0; c < numCh; ++c)
            {
                auto* d = work.getWritePointer (c);
                auto* out = buffer.getWritePointer (c, pos);
                if (g0 == g1)
                {
                    if (g1 == 1.0) for (int i = 0; i < n; ++i) out[i] = (T) d[i];
                    else           for (int i = 0; i < n; ++i) out[i] = (T) (d[i] * g1);
                }
                else
                    for (int i = 0; i < n; ++i) out[i] = (T) (d[i] * (g0 + (g1 - g0) * (i + 1) / n));
            }
            lastOutGain = targetGain;
        }
    }

    // meters
    for (int c = 0; c < numCh; ++c)
    {
        const float m = (float) buffer.getMagnitude (c, 0, total);
        float prev = peak[(size_t) c].load();
        while (m > prev && ! peak[(size_t) c].compare_exchange_weak (prev, m)) {}
    }

    // analyser: post
    for (int pos = 0; pos < total; pos += kChunk)
    {
        const int n = juce::jmin (kChunk, total - pos);
        for (int i = 0; i < n; ++i)
        {
            double v = 0; for (int c = 0; c < numCh; ++c) v += (double) buffer.getSample (c, pos + i);
            scratch[(size_t) i] = (float) (v / numCh);
        }
        postFifo.push (scratch.data(), n);
    }
}

namespace
{
inline void runSections (double* x, int n, SectionList& cur, const SectionList& target, double (*z)[2], bool interp)
{
    for (int k = 0; k < cur.count; ++k)
    {
        Biquad& c = cur.s[(size_t) k];
        double z1 = z[k][0], z2 = z[k][1];
        if (! interp)
        {
            const double b0 = c.b0, b1 = c.b1, b2 = c.b2, a1 = c.a1, a2 = c.a2;
            for (int i = 0; i < n; ++i)
            {
                const double in = x[i];
                const double y = b0 * in + z1;
                z1 = b1 * in - a1 * y + z2;
                z2 = b2 * in - a2 * y;
                x[i] = y;
            }
        }
        else
        {
            const Biquad& t = target.s[(size_t) k];
            const double inv = 1.0 / n;
            const double db0 = (t.b0 - c.b0) * inv, db1 = (t.b1 - c.b1) * inv, db2 = (t.b2 - c.b2) * inv;
            const double da1 = (t.a1 - c.a1) * inv, da2 = (t.a2 - c.a2) * inv;
            double b0 = c.b0, b1 = c.b1, b2 = c.b2, a1 = c.a1, a2 = c.a2;
            for (int i = 0; i < n; ++i)
            {
                b0 += db0; b1 += db1; b2 += db2; a1 += da1; a2 += da2;
                const double in = x[i];
                const double y = b0 * in + z1;
                z1 = b1 * in - a1 * y + z2;
                z2 = b2 * in - a2 * y;
                x[i] = y;
            }
        }
        z[k][0] = z1; z[k][1] = z2;
    }
}
} // namespace

namespace
{
inline void runSectionsDyn (double* x, int n, const SectionList& lo, const SectionList& hi, double (*z)[2], const double* a)
{
    for (int k = 0; k < lo.count; ++k)
    {
        const Biquad& c = lo.s[(size_t) k];
        const Biquad& t = hi.s[(size_t) k];
        const double db0 = t.b0 - c.b0, db1 = t.b1 - c.b1, db2 = t.b2 - c.b2, da1 = t.a1 - c.a1, da2 = t.a2 - c.a2;
        double z1 = z[k][0], z2 = z[k][1];
        for (int i = 0; i < n; ++i)
        {
            const double m = a[i];
            const double b0 = c.b0 + m * db0, b1 = c.b1 + m * db1, b2 = c.b2 + m * db2, a1 = c.a1 + m * da1, a2 = c.a2 + m * da2;
            const double in = x[i];
            const double y = b0 * in + z1;
            z1 = b1 * in - a1 * y + z2;
            z2 = b2 * in - a2 * y;
            x[i] = y;
        }
        z[k][0] = z1; z[k][1] = z2;
    }
}
} // namespace

void Processor::processChunk (int numCh, int n)
{
    double* L = work.getWritePointer (0);
    double* R = numCh > 1 ? work.getWritePointer (1) : nullptr;

    for (auto& st : bands)
    {
        if (! st.wasActive) continue;
        const bool interp = ! (st.cur == st.target);
        SectionList& cur = st.cur;

        if (st.dynamic)
        {
            // detector on the band's input (channels the band works on), envelope in dB, amount 0..1
            const double* d0 = L; const double* d1 = R;
            const bool ms = st.place == Placement::Mid || st.place == Placement::Side;

            for (int i = 0; i < n; ++i)
            {
                double v;
                if (R == nullptr) v = L[i];
                else if (st.place == Placement::Left) v = d0[i];
                else if (st.place == Placement::Right) v = d1[i];
                else if (ms) v = st.place == Placement::Mid ? 0.5 * (L[i] + R[i]) : 0.5 * (L[i] - R[i]);
                else v = 0.5 * (L[i] + R[i]);
                const double y = st.det.b0 * v + st.detZ[0];
                st.detZ[0] = st.det.b1 * v - st.det.a1 * y + st.detZ[1];
                st.detZ[1] = st.det.b2 * v - st.det.a2 * y;
                const double r = std::abs (y);
                st.env += (r > st.env ? st.atkC : st.relC) * (r - st.env);
                const double over = 20.0 * std::log10 (st.env + 1e-12) - st.thrDb;
                const double a = juce::jlimit (0.0, 1.0, over / juce::jmax (1.0, 2.0 * std::abs (st.rangeDb)));
                amt[(size_t) i] = a;

            }
            dynAmount[(size_t) (&st - bands.data())].store ((float) amt[(size_t) n - 1]);
            if (interp) cur = st.target;
        }

        auto runCh = [&] (double* x, int ch, bool last)
        {
            if (st.dynamic) { runSectionsDyn (x, n, cur, st.dynTarget, st.z[ch], amt.data()); return; }
            SectionList tmp = cur;              // each channel interpolates from the same start
            runSections (x, n, last ? cur : tmp, st.target, st.z[ch], interp);
        };

        switch (st.place)
        {
            case Placement::Stereo:
                if (R != nullptr) { runCh (L, 0, false); runCh (R, 1, true); }
                else runCh (L, 0, true);
                break;
            case Placement::Left:
                runCh (L, 0, true);
                break;
            case Placement::Right:
                if (R != nullptr) runCh (R, 1, true); else runCh (L, 0, true);
                break;
            case Placement::Mid:
            case Placement::Side:
                if (R == nullptr) { if (st.place == Placement::Mid) runCh (L, 0, true); break; }
                for (int i = 0; i < n; ++i) { const double m = 0.5 * (L[i] + R[i]), s = 0.5 * (L[i] - R[i]); L[i] = m; R[i] = s; }
                runCh (st.place == Placement::Mid ? L : R, 0, true);
                for (int i = 0; i < n; ++i) { const double m = L[i], s = R[i]; L[i] = m + s; R[i] = m - s; }
                break;
        }
        if (interp) cur = st.target;
    }
}

void Processor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, destData);
}

void Processor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
} // namespace kq

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new kq::Processor(); }
