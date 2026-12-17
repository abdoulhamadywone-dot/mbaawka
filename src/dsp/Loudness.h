// MBAAWKA — loudness meter, ITU-R BS.1770-4 / EBU R128 (Tech 3341 and 3342).
//   Momentary   400 ms window                      (M)
//   Short-term  3 s window                         (S)
//   Integrated  whole programme, gated at -70 LUFS absolute and -10 LU relative    (I)
//   Loudness range  short-term values, gated -70 / -20 LU, 10th to 95th percentile (LRA)
//   True peak   4x oversampled                     (dBTP)
// This is the number the streaming platforms use to turn a song up or down.
#pragma once
#include "Oversampling.h"
#include <array>
#include <cmath>
#include <vector>

namespace mbaawka::dsp {

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;
    inline double process(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() { z1 = z2 = 0; }
};

// K-weighting for any sample rate (the BS.1770 pre-filter and RLB high-pass, re-derived from
// their analogue prototypes; identical to the published 48 kHz coefficients).
inline void kWeighting(double sr, Biquad& shelf, Biquad& hp) {
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan(kPiD * f0 / sr);
        const double Vh = std::pow(10.0, G / 20.0), Vb = std::pow(Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelf.b1 = 2.0 * (K * K - Vh) / a0;
        shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0;
        shelf.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan(kPiD * f0 / sr);
        const double a0 = 1.0 + K / Q + K * K;
        hp.b0 = 1.0; hp.b1 = -2.0; hp.b2 = 1.0;
        hp.a1 = 2.0 * (K * K - 1.0) / a0;
        hp.a2 = (1.0 - K / Q + K * K) / a0;
    }
}

inline double energyToLufs(double e) { return e > 1e-20 ? -0.691 + 10.0 * std::log10(e) : -200.0; }
inline double lufsToEnergy(double l) { return std::pow(10.0, (l + 0.691) / 10.0); }

class LoudnessMeter {
public:
    static constexpr double kFloor = -70.0;
    static constexpr int kBins = 4000;              // histogram: -70 .. +10 LUFS in 0.02 LU steps
    static constexpr double kBinLo = -70.0, kBinStep = 0.02;

    void prepare(double sampleRate) {
        sr = sampleRate;
        blockLen = std::max(1, (int) std::lround(sr * 0.1));
        for (int c = 0; c < 2; ++c) { kWeighting(sr, shelf[c], hp[c]); tp[c].prepare(sr); }
        reset();
    }
    void reset() {
        for (int c = 0; c < 2; ++c) { shelf[c].reset(); hp[c].reset(); tp[c].reset(); }
        acc = 0; accN = 0;
        sub.fill(0.0); subCount = 0; subPos = 0;
        resetIntegrated();
        momentary = shortTerm = -200.0;
        tpBlock = 0;
    }
    // integrated, LRA and maximum true peak start again (the button "Remise à zéro")
    void resetIntegrated() {
        histI.assign(kBins, 0); histIE.assign(kBins, 0.0);
        histS.assign(kBins, 0); histSE.assign(kBins, 0.0);
        nI = 0; nS = 0;
        tpMax = 0;
        integrated = -200.0; lra = 0;
        stepsSinceS = 0;
        dirty = true;
    }

    // one stereo sample (r may equal l for mono: then give mono = true so the mono channel counts once)
    inline void push(float l, float r, bool mono = false) {
        const double kl = hp[0].process(shelf[0].process((double) l));
        double e = kl * kl;
        if (! mono) { const double kr = hp[1].process(shelf[1].process((double) r)); e += kr * kr; }
        acc += e;
        const float p = std::max(tp[0].push(l), mono ? 0.0f : tp[1].push(r));
        if (p > tpBlock) tpBlock = p;
        if (++accN >= blockLen) closeBlock();
    }

    double momentaryLufs() const { return momentary; }
    double shortTermLufs() const { return shortTerm; }
    double integratedLufs() { if (dirty) recompute(); return integrated; }
    double loudnessRange() { if (dirty) recompute(); return lra; }
    float truePeakMax() const { return tpMax; }
    float takeBlockTruePeak() { const float v = tpRecent; tpRecent = 0; return v; }
    double seconds() const { return (double) nBlocksTotal * 0.1; }
    bool hasIntegrated() const { return nI > 0; }
    // called every 100 ms with fresh M and S (for the history graph)
    int blocksDone() const { return nBlocksTotal; }

private:
    void closeBlock() {
        const double mean = acc / (double) accN;
        acc = 0; accN = 0;
        sub[(size_t) subPos] = mean;
        subPos = (subPos + 1) % 30;
        subCount = std::min(subCount + 1, 30);
        ++nBlocksTotal;
        tpMax = std::max(tpMax, tpBlock);
        tpRecent = std::max(tpRecent, tpBlock);
        tpBlock = 0;
        // momentary: last 4 blocks (400 ms, 75 % overlap) — also the gating blocks of the integrated
        if (subCount >= 4) {
            double e = 0;
            for (int i = 1; i <= 4; ++i) e += sub[(size_t) ((subPos - i + 30) % 30)];
            e *= 0.25;
            momentary = energyToLufs(e);
            addTo(histI, histIE, nI, momentary, e);
        } else {
            momentary = -200.0;
        }
        if (subCount >= 30) {
            double e = 0;
            for (double v : sub) e += v;
            e /= 30.0;
            shortTerm = energyToLufs(e);
            addTo(histS, histSE, nS, shortTerm, e);
        } else if (subCount > 0) {
            double e = 0;
            for (int i = 1; i <= subCount; ++i) e += sub[(size_t) ((subPos - i + 30) % 30)];
            shortTerm = energyToLufs(e / (double) subCount);
        }
        dirty = true;
    }
    static void addTo(std::vector<int>& h, std::vector<double>& he, int& n, double lufs, double e) {
        if (lufs < kFloor) return;
        const int b = std::clamp((int) ((lufs - kBinLo) / kBinStep), 0, kBins - 1);
        ++h[(size_t) b]; he[(size_t) b] += e; ++n;
    }
    void recompute() {
        dirty = false;
        // integrated: absolute gate, then relative gate 10 LU under the mean of what passed
        if (nI > 0) {
            double eAll = 0; int cAll = 0;
            for (int b = 0; b < kBins; ++b) { eAll += histIE[(size_t) b]; cAll += histI[(size_t) b]; }
            const double rel = energyToLufs(eAll / cAll) - 10.0;
            const int b0 = std::clamp((int) std::ceil((rel - kBinLo) / kBinStep), 0, kBins);
            double e = 0; int c = 0;
            for (int b = b0; b < kBins; ++b) { e += histIE[(size_t) b]; c += histI[(size_t) b]; }
            integrated = c > 0 ? energyToLufs(e / c) : -200.0;
        } else integrated = -200.0;
        // loudness range: short-term values, relative gate 20 LU, 10th..95th percentile
        if (nS > 0) {
            double eAll = 0; int cAll = 0;
            for (int b = 0; b < kBins; ++b) { eAll += histSE[(size_t) b]; cAll += histS[(size_t) b]; }
            const double rel = energyToLufs(eAll / cAll) - 20.0;
            const int b0 = std::clamp((int) std::ceil((rel - kBinLo) / kBinStep), 0, kBins);
            int c = 0;
            for (int b = b0; b < kBins; ++b) c += histS[(size_t) b];
            if (c >= 2) {
                auto percentile = [&](double q) {
                    const double target = q * (c - 1);
                    int run = 0;
                    for (int b = b0; b < kBins; ++b) {
                        run += histS[(size_t) b];
                        if (run > target) return kBinLo + (b + 0.5) * kBinStep;
                    }
                    return kBinLo + (kBins - 0.5) * kBinStep;
                };
                lra = std::max(0.0, percentile(0.95) - percentile(0.10));
            } else lra = 0;
        } else lra = 0;
    }

    double sr = 48000.0;
    int blockLen = 4800;
    Biquad shelf[2], hp[2];
    TruePeakDetector tp[2];
    double acc = 0; int accN = 0;
    std::array<double, 30> sub {};
    int subCount = 0, subPos = 0;
    std::vector<int> histI, histS;
    std::vector<double> histIE, histSE;
    int nI = 0, nS = 0;
    int nBlocksTotal = 0;
    int stepsSinceS = 0;
    double momentary = -200.0, shortTerm = -200.0, integrated = -200.0, lra = 0;
    float tpBlock = 0, tpMax = 0, tpRecent = 0;
    bool dirty = true;
};

} // namespace mbaawka::dsp
