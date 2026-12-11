#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include "Params.h"
#include "dsp/Design.h"

namespace kq
{
/** Single-producer / single-consumer ring of mono samples for the spectrum analyser. */
class AnalyserFifo
{
public:
    static constexpr int kSize = 1 << 15;
    void push (const float* data, int n) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        if (n1 > 0) std::copy (data, data + n1, buf.begin() + s1);
        if (n2 > 0) std::copy (data + n1, data + n1 + n2, buf.begin() + s2);
        fifo.finishedWrite (n1 + n2);
    }
    int pull (float* dest, int maxN) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToRead (std::min (maxN, fifo.getNumReady()), s1, n1, s2, n2);
        if (n1 > 0) std::copy (buf.begin() + s1, buf.begin() + s1 + n1, dest);
        if (n2 > 0) std::copy (buf.begin() + s2, buf.begin() + s2 + n2, dest + n1);
        fifo.finishedRead (n1 + n2);
        return n1 + n2;
    }
private:
    juce::AbstractFifo fifo { kSize };
    std::array<float, kSize> buf {};
};

struct BandParams
{
    std::atomic<float>* used = nullptr; std::atomic<float>* enabled = nullptr;
    std::atomic<float>* freq = nullptr; std::atomic<float>* gain = nullptr; std::atomic<float>* q = nullptr;
    std::atomic<float>* shape = nullptr; std::atomic<float>* slope = nullptr; std::atomic<float>* place = nullptr;
    std::atomic<float>* dyn = nullptr; std::atomic<float>* dthr = nullptr; std::atomic<float>* drange = nullptr;
    std::atomic<float>* datk = nullptr; std::atomic<float>* drel = nullptr;
};

class Processor : public juce::AudioProcessor
{
public:
    Processor();
    ~Processor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    bool supportsDoublePrecisionProcessing() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Kolektyw Q"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    /** Band settings as currently set by the parameters (gain scale applied). */
    BandSettings readBand (int b) const;
    bool bandActive (int b) const;
    Placement bandPlacement (int b) const;

    bool bandDynamic (int b) const;
    /** Current dynamic amount 0..1 per band (for the editor). */
    std::array<std::atomic<float>, kNumBands> dynAmount {};

    juce::AudioProcessorValueTreeState apvts;
    AnalyserFifo preFifo, postFifo;
    std::atomic<double> currentSampleRate { 48000.0 };
    /** Output peak per channel since the editor last read it (linear). */
    std::array<std::atomic<float>, 2> peak {};
    /** Band being auditioned (solo), -1 = none. Not a parameter, like in Pro-Q. */
    std::atomic<int> soloBand { -1 };

private:
    template <typename T> void process (juce::AudioBuffer<T>& buffer);
    void processChunk (int numCh, int n);

    struct BandState
    {
        BandSettings settings;
        SectionList cur, target;
        bool wasActive = false, designed = false;
        Placement place = Placement::Stereo;
        double z[2][kMaxSections][2] {};
        // dynamics
        bool dynamic = false;
        BandSettings dynSettings;
        SectionList dynTarget;               // design at gain + range
        Biquad det;                          // detector band pass
        double detZ[2] {}, env = 0, atkC = 0, relC = 0, thrDb = -24, rangeDb = -6;
        void reset() { std::memset (z, 0, sizeof (z)); detZ[0] = detZ[1] = 0; env = 0; }
    };

    std::array<BandParams, kNumBands> bp;
    std::atomic<float>* panParam = nullptr; std::atomic<float>* invParam = nullptr;
    double soloZ[2][2] {}; int lastSolo = -1;
    std::atomic<float>* outGainParam = nullptr; std::atomic<float>* scaleParam = nullptr; std::atomic<float>* bypassParam = nullptr;
    std::array<BandState, kNumBands> bands;
    juce::AudioBuffer<double> work;
    std::vector<float> scratch;
    std::vector<double> amt;
    double fs = 48000.0;
    double lastOutGain = 1.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Processor)
};
} // namespace kq
