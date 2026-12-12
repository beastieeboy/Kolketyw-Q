#include "Design.h"
#include <cmath>
#include <algorithm>

#include <cstdio>
namespace kq
{
bool designDebug = false;
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kSqrt2 = 1.41421356237309504880;

// Fixed-capacity vector: no heap allocation, safe on the audio thread.
template <typename T, size_t N = 16>
struct SmallVec
{
    std::array<T, N> d {};
    size_t n = 0;
    void push_back (const T& v) { if (n < N) d[n++] = v; }
    size_t size() const { return n; }
    bool empty() const { return n == 0; }
    void clear() { n = 0; }
    T& back() { return d[n - 1]; }
    T& operator[] (size_t i) { return d[i]; }
    const T& operator[] (size_t i) const { return d[i]; }
    T* begin() { return d.data(); }
    T* end() { return d.data() + n; }
    const T* begin() const { return d.data(); }
    const T* end() const { return d.data() + n; }
};

inline double dbToAmp (double db) { return std::pow (10.0, db / 20.0); }

// Solve n x n linear system in place (Gaussian elimination, partial pivoting).
template <int N>
bool solve (double (&m)[N][N + 1], double (&x)[N])
{
    for (int c = 0; c < N; ++c)
    {
        int piv = c;
        for (int r = c + 1; r < N; ++r)
            if (std::abs (m[r][c]) > std::abs (m[piv][c])) piv = r;
        if (std::abs (m[piv][c]) < 1e-300) return false;
        if (piv != c) for (int k = 0; k <= N; ++k) std::swap (m[c][k], m[piv][k]);
        for (int r = 0; r < N; ++r)
        {
            if (r == c) continue;
            const double f = m[r][c] / m[c][c];
            if (f == 0.0) continue;
            for (int k = c; k <= N; ++k) m[r][k] -= f * m[c][k];
        }
    }
    for (int i = 0; i < N; ++i) x[i] = m[i][N] / m[i][i];
    return true;
}

// Bilinear transform with pre-warp at fc (fallback when magnitude matching is not realisable).
Biquad bilinear (const AnalogSection& a, double fs)
{
    const double w = 2.0 * kPi * std::min (a.fc, fs * 0.49) / fs;
    const double k = 1.0 / std::tan (w * 0.5);
    const double k2 = k * k;
    if (a.firstOrder())
    {
        const double B0 = a.n1 * k + a.n0, B1 = a.n0 - a.n1 * k;
        const double A0 = a.d1 * k + a.d0, A1 = a.d0 - a.d1 * k;
        return { B0 / A0, B1 / A0, 0.0, A1 / A0, 0.0 };
    }
    const double B0 = a.n2 * k2 + a.n1 * k + a.n0, B1 = 2.0 * (a.n0 - a.n2 * k2), B2 = a.n2 * k2 - a.n1 * k + a.n0;
    const double A0 = a.d2 * k2 + a.d1 * k + a.d0, A1 = 2.0 * (a.d0 - a.d2 * k2), A2 = a.d2 * k2 - a.d1 * k + a.d0;
    return { B0 / A0, B1 / A0, B2 / A0, A1 / A0, A2 / A0 };
}

// From |P(e^jw)|^2 = P0*phi0 + P1*phi1 + P2*phi2 (phi0=cos^2(w/2), phi1=sin^2(w/2), phi2=4 phi0 phi1)
// recover the minimum-phase quadratic p0 + p1 z^-1 + p2 z^-2.
bool factorQuadratic (double P0, double P1, double P2, double& p0, double& p1, double& p2, bool relaxed = false)
{
    // relaxed: project an infeasible solution onto the nearest feasible one (keeps the result continuous)
    if (P0 < 0.0) { if (P0 > -1e-14 || relaxed) P0 = 0.0; else return false; }
    if (P1 < 0.0) { if (P1 > -1e-14 || relaxed) P1 = 0.0; else return false; }
    const double s0 = std::sqrt (P0), s1 = std::sqrt (P1);
    const double W = 0.5 * (s0 + s1);
    double disc = W * W + P2;
    if (disc < 0.0) { if (relaxed) disc = 0.0; else return false; }
    p0 = 0.5 * (W + std::sqrt (disc));
    p2 = W - p0;
    p1 = 0.5 * (s0 - s1);
    return p0 > 0.0;
}

inline void phis (double f, double fs, double& f0, double& f1, double& f2)
{
    const double w = 2.0 * kPi * f / fs;
    const double s = std::sin (0.5 * w), c = std::cos (0.5 * w);
    f1 = s * s; f0 = c * c; f2 = 4.0 * f0 * f1;
}

struct Plan
{
    SmallVec<AnalogSection> sections;
    SmallVec<std::array<double, 3>> points;   // interior match points per section (2nd order)
    double gain = 1.0;                           // overall linear gain
};

std::array<double, 3> pointsBelow (double f0, double w)
{
    w = std::clamp (w, 0.1, 0.8);
    return { f0 * (1.0 - w), f0 * (1.0 - 0.05 * w), f0 };
}
std::array<double, 3> pointsAround (double f0)
{
    return { f0 * 0.5, f0, f0 * 1.5 };
}

// Butterworth pole Q values for order n (pairs), plus whether a real pole exists.
void butterworthQs (int n, SmallVec<double>& qs, bool& hasReal)
{
    qs.clear();
    for (int k = 1; k <= n / 2; ++k)
        qs.push_back (1.0 / (2.0 * std::sin ((2.0 * k - 1.0) * kPi / (2.0 * n))));
    hasReal = (n % 2) != 0;
}

void addCut (Plan& p, const BandSettings& b, bool lowCut)
{
    const double order = std::clamp (b.slope, 6.0, 48.0) / 6.0;
    int n = (int) std::floor (order + 1e-9);
    const double frac = order - n;
    SmallVec<double> qs; bool hasReal = false;
    butterworthQs (n, qs, hasReal);
    if (! qs.empty())
        qs.back() *= b.q;           // user Q scales the most resonant section (Q = 1 -> Butterworth)

    for (double qk : qs)
    {
        AnalogSection a; a.fc = b.freq;
        a.d2 = 1; a.d1 = 1.0 / qk; a.d0 = 1;
        if (lowCut) { a.n2 = 1; a.n1 = 0; a.n0 = 0; }
        else        { a.n2 = 0; a.n1 = 0; a.n0 = 1; }
        p.sections.push_back (a);
        p.points.push_back (lowCut ? std::array<double, 3> { b.freq * 0.2, b.freq * 0.5, b.freq }
                                   : std::array<double, 3> { b.freq * 0.5, b.freq, b.freq * 1.5 });
    }
    if (hasReal)
    {
        AnalogSection a; a.fc = b.freq; a.d1 = 1; a.d0 = 1;
        if (lowCut) { a.n1 = 1; a.n0 = 0; } else { a.n1 = 0; a.n0 = 1; }
        p.sections.push_back (a);
        p.points.push_back ({ b.freq, b.freq, b.freq });
    }
    if (frac > 1e-6)
    {
        // Fractional order: first-order section whose zero slides from fc (flat) to DC (full order).
        const double wz = (1.0 - frac) * (1.0 - frac);
        AnalogSection a; a.fc = b.freq; a.d1 = 1; a.d0 = 1;
        if (lowCut) { a.n1 = 1; a.n0 = wz; } else { a.n1 = wz; a.n0 = 1; }
        p.sections.push_back (a);
        p.points.push_back ({ b.freq, b.freq, b.freq });
    }
}

// Butterworth LP prototype poles of order m (left half plane).
SmallVec<std::complex<double>> lpPoles (int m)
{
    SmallVec<std::complex<double>> v;
    for (int k = 1; k <= m; ++k)
        v.push_back (std::polar (1.0, kPi * (2.0 * k + m - 1.0) / (2.0 * m)));
    return v;
}

void addNotchOrBandPass (Plan& p, const BandSettings& b, bool notch)
{
    const int m = std::clamp ((int) std::lround (b.slope / 12.0), 1, 4);
    const double B = kSqrt2 / std::max (b.q, 1e-3);      // bandwidth: Qe = Q / sqrt2
    // denominators s^2 + c1 s + c0 (s normalised to f0)
    SmallVec<std::pair<double, double>> dens;
    for (auto pl : lpPoles (m))
    {
        if (pl.imag() < -1e-12) continue;                 // conjugate handled with its partner
        if (std::abs (pl.imag()) <= 1e-12)
        {
            dens.push_back ({ B, 1.0 });                  // real LP pole -1 -> s^2 + B s + 1
            continue;
        }
        // notch: p s^2 - B s + p = 0 ; band pass: s^2 - p B s + 1 = 0
        const std::complex<double> A = notch ? pl : std::complex<double> (1.0);
        const std::complex<double> Bc = notch ? std::complex<double> (-B) : -pl * B;
        const std::complex<double> C = notch ? pl : std::complex<double> (1.0);
        const auto d = std::sqrt (Bc * Bc - 4.0 * A * C);
        for (auto s : { (-Bc + d) / (2.0 * A), (-Bc - d) / (2.0 * A) })
            dens.push_back ({ -2.0 * s.real(), std::norm (s) });
    }

    double peak = 1.0;
    for (auto [c1, c0] : dens)
    {
        const double wp = std::sqrt (c0);
        AnalogSection a; a.fc = b.freq * wp;
        a.d2 = 1; a.d1 = c1 / wp; a.d0 = 1;
        if (notch) { a.n2 = wp * wp; a.n1 = 0; a.n0 = 1; }   // zeros at f0, unity at DC
        else       { a.n2 = 0; a.n1 = 1; a.n0 = 0; }
        p.sections.push_back (a);
        p.points.push_back (pointsAround (a.fc));
        peak *= std::sqrt (a.magSq (b.freq));
    }
    if (! notch) p.gain = 1.0 / peak;                       // band pass: exactly 0 dB at f0
}

AnalogSection shelf (double fc, double gainDb, double qe, bool low)
{
    const double A = std::pow (10.0, gainDb / 40.0), sA = std::sqrt (A);
    AnalogSection a; a.fc = fc;
    if (low) { a.n2 = A;   a.n1 = A * sA / qe; a.n0 = A * A; a.d2 = A; a.d1 = sA / qe; a.d0 = 1; }
    else     { a.n2 = A * A; a.n1 = A * sA / qe; a.n0 = A; a.d2 = 1; a.d1 = sA / qe; a.d0 = A; }
    return a;
}

double shelfQe (double q)
{
    const double raw = std::log (q / 0.025) / std::log (1600.0);
    return std::pow (2.0, -3.0 + 5.0 * raw);
}

Plan makePlan (const BandSettings& b)
{
    Plan p;
    const double f0 = b.freq;
    switch (b.shape)
    {
        case Shape::Bell:
        {
            const double A = std::pow (10.0, b.gainDb / 40.0), qe = b.q / kSqrt2;
            AnalogSection a; a.fc = f0;
            a.n2 = 1; a.n1 = A / qe; a.n0 = 1; a.d2 = 1; a.d1 = 1.0 / (A * qe); a.d0 = 1;
            p.sections.push_back (a);
            p.points.push_back (pointsBelow (f0, 1.0 / b.q));
            break;
        }
        case Shape::LowShelf:
        case Shape::HighShelf:
        {
            const double qe = shelfQe (b.q);
            p.sections.push_back (shelf (f0, b.gainDb, qe, b.shape == Shape::LowShelf));
            p.points.push_back ({ f0 * 0.4, f0 * 0.5, f0 * 0.625 });
            break;
        }
        case Shape::TiltShelf:
        {
            const double qe = shelfQe (b.q);
            p.sections.push_back (shelf (f0, -2.0 * b.gainDb, qe, true));
            p.points.push_back ({ f0 * 0.4, f0 * 0.5, f0 * 0.625 });
            p.gain = dbToAmp (b.gainDb);
            break;
        }
        case Shape::FlatTilt:
        {
            // six first-order shelving steps, 2.5 octaves apart; slope g/5 dB/oct, 0 dB at f0
            const double stepDb = b.gainDb / 5.0 * 2.5;
            const double r = dbToAmp (stepDb);
            const double centre = 632.45553;   // geometric centre of 20 Hz .. 20 kHz
            for (int k = 0; k < 6; ++k)
            {
                const double c = centre * std::pow (2.0, 2.5 * (k - 2.5));
                AnalogSection a; a.fc = c;
                // (s/wz + 1)/(s/wp + 1) with wz = c/sqrt r, wp = c*sqrt r  (s normalised to c)
                const double sr = std::sqrt (r);
                a.n1 = sr; a.n0 = 1; a.d1 = 1.0 / sr; a.d0 = 1;
                p.sections.push_back (a);
                p.points.push_back ({ c, c, c });
            }
            double mag = 1.0;
            for (auto& a : p.sections) mag *= std::sqrt (a.magSq (f0));
            p.gain = 1.0 / mag;
            break;
        }
        case Shape::LowCut:  addCut (p, b, true);  break;
        case Shape::HighCut: addCut (p, b, false); break;
        case Shape::Notch:    addNotchOrBandPass (p, b, true);  break;
        case Shape::BandPass: addNotchOrBandPass (p, b, false); break;
        case Shape::AllPass:  break;   // handled directly (bilinear, as measured)
    }
    return p;
}
} // namespace

std::complex<double> Biquad::response (double w) const
{
    const std::complex<double> z1 = std::polar (1.0, -w), z2 = z1 * z1;
    return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
}

double SectionList::magnitudeDb (double f, double fs) const
{
    const double w = 2.0 * kPi * f / fs;
    double m = 1.0;
    for (int i = 0; i < count; ++i) m *= std::abs (s[(size_t) i].response (w));
    return 20.0 * std::log10 (std::max (m, 1e-30));
}

double AnalogSection::magSq (double f) const
{
    const double W = f / fc, W2 = W * W;
    const double nr = n0 - n2 * W2, ni = n1 * W;
    const double dr = d0 - d2 * W2, di = d1 * W;
    return (nr * nr + ni * ni) / (dr * dr + di * di);
}

static bool matchBiquadPts (const AnalogSection& a, double fs, const std::array<double, 3>& interiorIn, Biquad& out, bool relaxed = false)
{
    const double nyq = 0.5 * fs;
    std::array<double, 3> pts = interiorIn;
    // keep interior points strictly inside (0, nyq) and distinct
    for (int i = 0; i < 3; ++i)
        pts[(size_t) i] = std::clamp (pts[(size_t) i], 1e-4 * fs, nyq * (0.90 + 0.03 * i));
    std::sort (pts.begin(), pts.end());
    for (int i = 1; i < 3; ++i)
        if (pts[(size_t) i] <= pts[(size_t) i - 1] * (1.0 + 1e-9))
            pts[(size_t) i] = std::min (pts[(size_t) i - 1] * 1.02, nyq * 0.995);

    // unknowns: B0 B1 B2 A1 A2  (A0 = 1)
    double m[5][6] {};
    const double Tdc = a.magSq (0.0), Tny = a.magSq (nyq);
    m[0][0] = 1;                       m[0][5] = Tdc;               // DC
    m[1][1] = 1; m[1][3] = -Tny;       m[1][5] = Tny;               // Nyquist
    for (int i = 0; i < 3; ++i)
    {
        double p0, p1, p2; phis (pts[(size_t) i], fs, p0, p1, p2);
        const double T = a.magSq (pts[(size_t) i]);
        auto& r = m[2 + i];
        r[0] = p0; r[1] = p1; r[2] = p2; r[3] = -T * p1; r[4] = -T * p2; r[5] = T * p0;
    }
    double x[5];
    if (! solve<5> (m, x)) { if (designDebug) std::printf ("  solve fail\n"); return false; }
    if (designDebug) std::printf ("  fc %.1f pts %.1f %.1f %.1f  B %.3g %.3g %.3g  A 1 %.3g %.3g\n", a.fc, pts[0], pts[1], pts[2], x[0], x[1], x[2], x[3], x[4]);
    double b0, b1, b2, a0, a1, a2;
    if (! factorQuadratic (x[0], x[1], x[2], b0, b1, b2, false)) { if (designDebug) std::printf ("  num factor fail\n"); return false; }
    if (! factorQuadratic (1.0, x[3], x[4], a0, a1, a2, relaxed)) { if (designDebug) std::printf ("  den factor fail\n"); return false; }
    // stability guard
    if (std::abs (a2 / a0) >= 1.0 || std::abs (a1 / a0) >= 1.0 + a2 / a0) return false;
    out = { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
    return true;
}


static double fitError (const AnalogSection& a, const Biquad& d, double fs)
{
    double err = 0;
    const double top = fs * 0.47;
    for (double f = std::max (10.0, a.fc / 64.0); f < top; f *= 1.12)
    {
        const double ad = 10.0 * std::log10 (std::max (a.magSq (f), 1e-30));
        const double dd = 20.0 * std::log10 (std::max (std::abs (d.response (2.0 * kPi * f / fs)), 1e-15));
        if (ad < -60.0) continue;
        err = std::max (err, std::abs (ad - dd));
    }
    return err;
}

Biquad matchBiquad (const AnalogSection& a, double fs, const std::array<double, 3>& pts)
{
    Biquad best = bilinear (a, fs), cand;
    double bestErr = fitError (a, best, fs);
    if (matchBiquadPts (a, fs, pts, cand))
    {
        const double e = fitError (a, cand, fs);
        if (e < 0.02 || e < bestErr) { best = cand; bestErr = e; }
        if (e < 0.02) return best;
    }
    const double nyq = 0.5 * fs;
    const std::array<double, 3> alts[] = {
        { pts[0] * 0.5, pts[1] * 0.5, pts[2] * 0.5 },
        { pts[0] * 0.25, pts[1] * 0.25, pts[2] * 0.25 },
        { nyq * 0.3, nyq * 0.5, nyq * 0.7 },
        { nyq * 0.15, nyq * 0.35, nyq * 0.6 },
        { a.fc * 0.25, a.fc, a.fc * 4.0 },
        { a.fc * 0.1, a.fc * 0.5, a.fc * 2.0 },
        { pts[0] * 2.0, pts[1] * 2.0, pts[2] * 2.0 },
    };
    for (auto& p : alts)
        if (matchBiquadPts (a, fs, p, cand))
        {
            const double e = fitError (a, cand, fs);
            if (e < bestErr) { best = cand; bestErr = e; }
        }
    return best;
}

/** Continuous variant for shelves: one fixed point rule, no switching between candidates
    (switching made the curve jump while dragging). Falls back only if the fit fails. */
static Biquad matchBiquadSmooth (const AnalogSection& a, double fs, const std::array<double, 3>& pts)
{
    Biquad cand;
    const double nyq = 0.5 * fs;
    // saturate the points smoothly below Nyquist so they never crowd together
    const double lim[3] = { nyq * 0.80, nyq * 0.90, nyq * 0.97 };
    std::array<double, 3> sp;
    for (int i = 0; i < 3; ++i) sp[(size_t) i] = pts[(size_t) i] / (1.0 + pts[(size_t) i] / lim[i]);
    if (matchBiquadPts (a, fs, sp, cand, true)) return cand;
    return matchBiquad (a, fs, pts);
}

/** Matched peaking EQ (M. Vicanek, "Matched Second Order Digital Filters", 2016): poles by impulse
    invariance, numerator matched at DC, at f0 and in curvature at f0. Closed form, continuous everywhere,
    used for bells high in the spectrum where the 5-point fit becomes ill-conditioned. */
static Biquad vicanekBell (double f0, double gainDb, double qe, double fs)
{
    const double w0 = 2.0 * kPi * std::min (f0, fs * 0.4999) / fs;
    const double A = std::pow (10.0, gainDb / 40.0), G = A * A;
    const double zeta = 1.0 / (2.0 * A * qe);
    double a1;
    if (zeta <= 1.0) a1 = -2.0 * std::exp (-zeta * w0) * std::cos (std::sqrt (1.0 - zeta * zeta) * w0);
    else             a1 = -2.0 * std::exp (-zeta * w0) * std::cosh (std::sqrt (zeta * zeta - 1.0) * w0);
    const double a2 = std::exp (-2.0 * zeta * w0);
    const double A0 = (1.0 + a1 + a2) * (1.0 + a1 + a2), A1 = (1.0 - a1 + a2) * (1.0 - a1 + a2), A2 = -4.0 * a2;
    const double s2 = std::sin (0.5 * w0); const double p1 = s2 * s2, p0 = 1.0 - p1, p2 = 4.0 * p0 * p1;
    const double R1 = (A0 * p0 + A1 * p1 + A2 * p2) * G * G;
    const double R2 = (-A0 + A1 + 4.0 * (p0 - p1) * A2) * G * G;
    const double B0 = A0;
    const double B2 = (R1 - R2 * p1 - B0) / (4.0 * p1 * p1);
    const double B1 = std::max (0.0, R2 + B0 + 4.0 * (p1 - p0) * B2);
    const double sB0 = std::sqrt (B0), sB1 = std::sqrt (B1);
    const double W = 0.5 * (sB0 + sB1);
    const double b0 = 0.5 * (W + std::sqrt (std::max (0.0, W * W + B2)));
    const double b1 = 0.5 * (sB0 - sB1);
    const double b2 = -B2 / (4.0 * b0);
    return { b0, b1, b2, a1, a2 };
}

static Biquad matchFirstOrderAt (const AnalogSection& a, double fs, double fi)
{
    const double nyq = 0.5 * fs;
    fi = std::clamp (fi, 1e-4 * fs, nyq * 0.9);
    const double Tdc = a.magSq (0.0), Tny = a.magSq (nyq), T = a.magSq (fi);
    double p0, p1, p2; phis (fi, fs, p0, p1, p2);
    // B0 = Tdc ; B1 - Tny A1 = Tny ; B0 p0 + B1 p1 - T p1 A1 = T p0
    const double B0 = Tdc;
    // from eq2: B1 = Tny (1 + A1)
    // eq3: B0 p0 + Tny p1 + Tny p1 A1 - T p1 A1 = T p0  ->  A1 (Tny - T) p1 = T p0 - B0 p0 - Tny p1
    const double den = (Tny - T) * p1;
    if (std::abs (den) < 1e-300) return bilinear (a, fs);
    const double A1 = (T * p0 - B0 * p0 - Tny * p1) / den;
    const double B1 = Tny * (1.0 + A1);
    if (B0 < 0 || B1 < 0 || A1 < 1e-10) return bilinear (a, fs);
    const double sb0 = std::sqrt (B0), sb1 = std::sqrt (B1), sa1 = std::sqrt (A1);
    const double b0 = 0.5 * (sb0 + sb1), b1 = 0.5 * (sb0 - sb1);
    const double a0 = 0.5 * (1.0 + sa1), a1 = 0.5 * (1.0 - sa1);
    return { b0 / a0, b1 / a0, 0.0, a1 / a0, 0.0 };
}

Biquad matchFirstOrder (const AnalogSection& a, double fs, double fi)
{
    Biquad best = matchFirstOrderAt (a, fs, fi);
    double bestErr = fitError (a, best, fs);
    const double nyq = 0.5 * fs;
    for (double f : { fi * 0.5, fi * 0.25, fi * 2.0, nyq * 0.25, nyq * 0.5, nyq * 0.7 })
    {
        if (bestErr < 0.005) break;
        const Biquad c = matchFirstOrderAt (a, fs, f);
        const double e = fitError (a, c, fs);
        if (e < bestErr) { best = c; bestErr = e; }
    }
    return best;
}

SectionList designBand (const BandSettings& b, double fs)
{
    SectionList out;
    if (b.shape == Shape::AllPass)
    {
        const double w = 2.0 * kPi * std::min (b.freq, fs * 0.499) / fs;
        const double alpha = std::sin (w) / (2.0 * std::max (b.q, 1e-3));
        const double c = std::cos (w), a0 = 1.0 + alpha;
        out.push ({ (1.0 - alpha) / a0, -2.0 * c / a0, (1.0 + alpha) / a0, -2.0 * c / a0, (1.0 - alpha) / a0 });
        return out;
    }
    Plan p = makePlan (b);
    SmallVec<Biquad> digital;
    const bool smoothShelf = b.shape == Shape::LowShelf || b.shape == Shape::HighShelf || b.shape == Shape::TiltShelf || b.shape == Shape::Bell;
    for (size_t i = 0; i < p.sections.size(); ++i)
        digital.push_back (p.sections[i].firstOrder() ? matchFirstOrder (p.sections[i], fs, p.points[i][0])
                                                      : smoothShelf ? matchBiquadSmooth (p.sections[i], fs, p.points[i])
                                                                    : matchBiquad (p.sections[i], fs, p.points[i]));
    if (b.shape == Shape::Bell && digital.size() == 1 && b.freq > 2000.0)
    {
        // high bells: closed-form matched design, blended in between 2 and 4 kHz so nothing jumps
        const Biquad v = vicanekBell (b.freq, b.gainDb, b.q / kSqrt2, fs);
        const double t = std::clamp (std::log2 (b.freq / 2000.0), 0.0, 1.0);
        Biquad& d = digital[0];
        d.b0 += t * (v.b0 - d.b0); d.b1 += t * (v.b1 - d.b1); d.b2 += t * (v.b2 - d.b2);
        d.a1 += t * (v.a1 - d.a1); d.a2 += t * (v.a2 - d.a2);
    }
    // combine pairs of first-order sections into one biquad to save CPU
    SmallVec<Biquad> merged;
    const Biquad* pendingFirst = nullptr;
    for (auto& d : digital)
    {
        if (d.b2 == 0.0 && d.a2 == 0.0)
        {
            if (pendingFirst == nullptr) { pendingFirst = &d; continue; }
            const Biquad& f = *pendingFirst;
            merged.push_back ({ f.b0 * d.b0, f.b0 * d.b1 + f.b1 * d.b0, f.b1 * d.b1,
                                f.a1 + d.a1, f.a1 * d.a1 });
            pendingFirst = nullptr;
        }
        else merged.push_back (d);
    }
    if (pendingFirst != nullptr) merged.push_back (*pendingFirst);
    for (auto& d : merged) out.push (d);
    if (out.count > 0 && p.gain != 1.0)
    {
        auto& f = out.s[0];
        f.b0 *= p.gain; f.b1 *= p.gain; f.b2 *= p.gain;
    }
    if (out.count == 0) out.push ({});
    return out;
}

double analogMagnitudeDb (const BandSettings& b, double f)
{
    if (b.shape == Shape::AllPass) return 0.0;
    Plan p = makePlan (b);
    double m = p.gain * p.gain;
    for (auto& a : p.sections) m *= a.magSq (f);
    return 10.0 * std::log10 (std::max (m, 1e-60));
}
} // namespace kq
