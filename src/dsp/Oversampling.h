// MBAAWKA — 4x polyphase interpolation and decimation (linear phase, Kaiser-windowed sinc).
// Used three ways: to find the true peak between the samples (ITU-R BS.1770-4 annex 2 asks for at
// least 4x at 48 kHz), to run the clipper at 4x so its harmonics do not fold back, and to bring the
// clipped signal back down. Every filter is centred on a whole sample, so latencies are whole
// numbers of samples and the clean path can be delayed to match exactly.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace mbaawka::dsp {

constexpr double kPiD = 3.14159265358979323846;

inline double besselI0(double x) {
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 60; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; if (term < 1e-14 * sum) break; }
    return sum;
}

// Low-pass at the 4x rate, cut at `cut` x the base Nyquist, centred on tap `centre`.
inline std::vector<double> designLowpass4x(int taps, int centre, int halfWidth, double cut, double beta) {
    std::vector<double> h((size_t) taps, 0.0);
    const double fc = cut / 8.0;   // cycles per 4x-rate sample (base Nyquist = 1/8)
    for (int k = 0; k < taps; ++k) {
        const double t = k - centre;
        if (std::abs(t) > halfWidth) continue;
        const double s = std::abs(t) < 1e-12 ? 2.0 * fc : std::sin(2.0 * kPiD * fc * t) / (kPiD * t);
        const double r = t / (double) halfWidth;
        const double w = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / besselI0(beta);
        h[(size_t) k] = s * w;
    }
    return h;
}

// Upsampler: for every input sample, 4 output values. out[p] is the signal at time n - L + p/4
// with L = latency(). With cut = 1 (half band) phase 0 is exactly the input sample.
template <int TapsPerPhase>
struct Interp4x {
    static constexpr int T = TapsPerPhase;
    std::array<std::array<float, (size_t) T>, 4> ph {};
    std::array<float, (size_t) (2 * T)> hist {};
    int pos = 0;

    explicit Interp4x(double cut = 1.0, double beta = 8.0) {
        const auto h = designLowpass4x(4 * T, 2 * T, 2 * T, cut, beta);
        for (int p = 0; p < 4; ++p) {
            double sum = 0;
            for (int k = 0; k < T; ++k) sum += h[(size_t) (4 * k + p)];
            for (int k = 0; k < T; ++k) ph[(size_t) p][(size_t) k] = (float) (h[(size_t) (4 * k + p)] / sum);
        }
    }
    static constexpr int latency() { return T / 2; }
    void reset() { hist.fill(0.0f); pos = 0; }
    inline void push(float x, float out[4]) {
        hist[(size_t) pos] = x;
        hist[(size_t) (pos + T)] = x;
        pos = (pos + 1) % T;
        const float* hp = &hist[(size_t) pos];       // hp[T-1] = newest
        for (int p = 0; p < 4; ++p) {
            const auto& c = ph[(size_t) p];
            float acc = 0;
            for (int k = 0; k < T; ++k) acc += c[(size_t) k] * hp[T - 1 - k];
            out[p] = acc;
        }
    }
};

// Downsampler: push the 4 values of one base sample, get one base sample back, delayed by
// latency() base samples relative to the first of the 4 values pushed.
template <int Taps>   // Taps = 8 j + 1
struct Decim4x {
    static_assert((Taps - 1) % 8 == 0, "Taps must be 8j+1");
    static constexpr int H = (Taps - 1) / 2;   // half width, a multiple of 4
    static constexpr int kRing = 512;
    static_assert(Taps + 8 < kRing, "ring too small");
    std::array<float, (size_t) Taps> h {};
    std::array<float, (size_t) kRing> ring {};
    int w = 0;
    explicit Decim4x(double cut = 0.96, double beta = 9.0) {
        const auto d = designLowpass4x(Taps, H, H, cut, beta);
        double sum = 0;
        for (double v : d) sum += v;
        for (int k = 0; k < Taps; ++k) h[(size_t) k] = (float) (d[(size_t) k] / sum);
    }
    static constexpr int latency() { return H / 4; }
    void reset() { ring.fill(0.0f); w = 0; }
    inline float push4(const float in[4]) {
        for (int p = 0; p < 4; ++p) { ring[(size_t) (w & (kRing - 1))] = in[p]; ++w; }
        const int centre = (w - 4) - H;                 // the first value of the block H samples ago
        float acc = 0;
        for (int k = 0; k < Taps; ++k) acc += h[(size_t) k] * ring[(size_t) ((centre - H + k) & (kRing - 1))];
        return acc;
    }
};

// True-peak estimate of one channel: the largest of the sample and the values between it and the
// next one (4x at 44.1/48 kHz, 2x at 88.2/96 kHz, the samples themselves from 176.4 kHz up).
struct TruePeakDetector {
    Interp4x<24> ip { 1.0, 7.0 };
    int factor = 4;
    void prepare(double sr) { factor = sr < 80000.0 ? 4 : sr < 160000.0 ? 2 : 1; reset(); }
    void reset() { ip.reset(); }
    static constexpr int latency() { return Interp4x<24>::latency(); }
    // the true peak of the interval that starts latency() samples ago
    inline float push(float x) {
        float o[4];
        ip.push(x, o);
        float m = std::fabs(o[0]);
        if (factor == 4) m = std::max(std::max(m, std::fabs(o[1])), std::max(std::fabs(o[2]), std::fabs(o[3])));
        else if (factor == 2) m = std::max(m, std::fabs(o[2]));
        return m;
    }
};

} // namespace mbaawka::dsp
