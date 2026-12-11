#pragma once
#include <array>
#include <complex>
#include "../Params.h"

namespace kq
{
// Digital biquad, a0 normalised to 1: y = b0 x + b1 x1 + b2 x2 - a1 y1 - a2 y2
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    bool operator== (const Biquad& o) const { return b0 == o.b0 && b1 == o.b1 && b2 == o.b2 && a1 == o.a1 && a2 == o.a2; }
    bool operator!= (const Biquad& o) const { return ! (*this == o); }
    std::complex<double> response (double w) const;   // w = 2*pi*f/fs
};

constexpr int kMaxSections = 8;

struct SectionList
{
    std::array<Biquad, kMaxSections> s {};
    int count = 0;
    void push (const Biquad& b) { if (count < kMaxSections) s[(size_t) count++] = b; }
    double magnitudeDb (double freqHz, double fs) const;
    bool operator== (const SectionList& o) const
    {
        if (count != o.count) return false;
        for (int i = 0; i < count; ++i) if (s[(size_t) i] != o.s[(size_t) i]) return false;
        return true;
    }
};

struct BandSettings
{
    Shape shape = Shape::Bell;
    double freq = 1000.0, gainDb = 0.0, q = 1.0, slope = 12.0;
    bool operator== (const BandSettings& o) const
    {
        return shape == o.shape && freq == o.freq && gainDb == o.gainDb && q == o.q && slope == o.slope;
    }
};

// Analog second-order section (n2 s^2 + n1 s + n0) / (d2 s^2 + d1 s + d0), s normalised to 2*pi*fc.
struct AnalogSection
{
    double n0 = 1, n1 = 0, n2 = 0, d0 = 1, d1 = 0, d2 = 0, fc = 1000.0;
    double magSq (double freqHz) const;
    bool firstOrder() const { return n2 == 0.0 && d2 == 0.0; }
};

/** Designs the zero-latency digital filter for one band.
    Every analog section is matched to its analog prototype in magnitude at DC, Nyquist
    and interior points, which avoids the cramping of the bilinear transform. */
SectionList designBand (const BandSettings& b, double fs);

/** Analog reference response in dB (used by tests). */
double analogMagnitudeDb (const BandSettings& b, double freqHz);

Biquad matchBiquad (const AnalogSection& a, double fs, const std::array<double, 3>& interiorHz);
Biquad matchFirstOrder (const AnalogSection& a, double fs, double interiorHz);
} // namespace kq
