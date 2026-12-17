// MBAAWKA — dynamics of the master.
//   Glue      bus compressor in the spirit of the classic console bus compressors: soft knee,
//             stereo linked, side-chain high-pass so the kick does not pump the whole mix,
//             automatic release with two time constants, parallel mix.
//   Graves    a low shelf that only cuts when the low end jumps out (kick + bass too loud at moments)
//   Aigus     a high shelf that only cuts when the top gets harsh (cymbals, "s", bright synths)
// Everything works on mid/side signals: the same gain on mid and side = the same gain on L and R.
#pragma once
#include "Svf.h"
#include <cmath>

namespace mbaawka::dsp {

constexpr float kGlueRatios[] = { 1.5f, 2.0f, 3.0f, 4.0f };
constexpr float kGlueAttacks[] = { 0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f };
constexpr float kGlueReleases[] = { 100.0f, 300.0f, 600.0f, 1200.0f, 0.0f };   // 0 = Auto
constexpr int kNumGlueRatios = 4, kNumGlueAttacks = 6, kNumGlueReleases = 5;
constexpr float kScFreqs[] = { 0.0f, 60.0f, 90.0f, 150.0f };                  // 0 = off
constexpr int kNumScFreqs = 4;

class GlueCompressor {
public:
    void prepare(double sampleRate) {
        sr = (float) sampleRate;
        scFreq = -1.0f;
        mixRamp.setLength((int) (0.03f * sr));
        reset();
    }
    void reset() {
        for (auto& s : sc) s.reset();
        grFast = grSlow = 0.0f; grNow = 0.0f;
        mixRamp.reset(mixTarget);
        makeupRamp.reset(makeupTarget);
    }
    void snap() { mixRamp.reset(mixTarget); makeupRamp.reset(makeupTarget); }
    void set(float thresholdDb, float ratio, float attackMs, float releaseMs, float makeupDb, float mix, float scHz, bool on) {
        thr = thresholdDb;
        slope = 1.0f - 1.0f / std::max(1.0f, ratio);
        att = onePole(std::max(0.05f, attackMs), sr);
        autoRel = releaseMs <= 0.0f;
        relF = onePole(autoRel ? 120.0f : releaseMs, sr);
        relS = onePole(autoRel ? 1500.0f : releaseMs, sr);
        attS = onePole(autoRel ? 400.0f : attackMs, sr);
        mixTarget = on ? std::clamp(mix, 0.0f, 1.0f) : 0.0f;
        mixRamp.setTarget(mixTarget);
        makeupTarget = on ? dbToGain(makeupDb) : 1.0f;
        makeupRamp.setLength((int) (0.03f * sr));
        makeupRamp.setTarget(makeupTarget);
        if (scHz != scFreq) {
            scFreq = scHz;
            scC = makeSvf(SvfKind::HighPass, std::max(20.0f, scHz), 0.7071, 0, sr);
        }
    }
    // m, s in place
    inline void process(float& m, float& s) {
        const float a = mixRamp.next();
        const float mk = makeupRamp.next();
        if (a <= 0.0f && ! mixRamp.moving() && mk == 1.0f) { grNow = 0.0f; idle = true; return; }
        if (idle) { for (auto& f : sc) f.reset(); idle = false; }
        float l = m + s, r = m - s;
        if (scFreq > 0.0f) { l = sc[0].process(l, scC); r = sc[1].process(r, scC); }
        const float pk = std::max(std::fabs(l), std::fabs(r));
        const float x = 20.0f * std::log10(pk + 1.0e-9f);
        // soft knee 6 dB
        const float over = x - thr;
        float target;
        if (over <= -3.0f) target = 0.0f;
        else if (over >= 3.0f) target = over * slope;
        else target = slope * (over + 3.0f) * (over + 3.0f) / 12.0f;
        // two time constants: fast follows the transients, slow holds the average (auto release)
        grFast = target > grFast ? target + (grFast - target) * att : target + (grFast - target) * relF;
        if (autoRel) grSlow = target > grSlow ? target + (grSlow - target) * attS : target + (grSlow - target) * relS;
        else grSlow = 0.0f;
        const float gr = std::max(grFast, grSlow * 0.85f);
        grNow = gr * a;
        const float g = (1.0f - a) + a * dbToGainFast(-gr);
        m *= g * mk; s *= g * mk;
    }
    float gainReductionDb() const { return grNow; }
private:
    static inline float dbToGainFast(float db) { return std::exp(db * 0.11512925465f); }
    struct Ramp {
        float current = 0, target = 0, step = 0; int left = 0, len = 1;
        void setLength(int nn) { len = std::max(1, nn); }
        void reset(float v) { current = target = v; left = 0; }
        void setTarget(float t) { if (std::fabs(t - target) < 1e-7f) return; target = t; left = len; step = (target - current) / (float) len; }
        inline float next() { if (left > 0) { current += step; if (--left == 0) current = target; } return current; }
        bool moving() const { return left > 0; }
    };
    float sr = 48000.0f, thr = -12.0f, slope = 0.5f, att = 0.9f, relF = 0.99f, relS = 0.999f, attS = 0.99f;
    float grFast = 0, grSlow = 0, grNow = 0, scFreq = -1.0f, mixTarget = 0, makeupTarget = 1;
    bool autoRel = true, idle = true;
    SvfCoeffs scC; SvfState sc[2];
    Ramp mixRamp, makeupRamp;
};

// A shelf whose cut follows the level of its own band (above a threshold, ratio 3:1, up to -6 dB).
class DynamicShelf {
public:
    void prepare(double sampleRate, bool highBand) {
        sr = (float) sampleRate;
        high = highBand;
        att = onePole(high ? 2.0f : 15.0f, sr);
        rel = onePole(high ? 70.0f : 160.0f, sr);
        rms = onePole(high ? 3.0f : 12.0f, sr);
        freq = -1.0f;
        reset();
    }
    void reset() { det.reset(); for (auto& f : flt) f.reset(); env = 0; gr = 0; lastGr = -1.0f; counter = 0; }
    void set(bool isOn, float f, float thresholdDb) {
        on = isOn; thr = thresholdDb;
        if (f != freq) {
            freq = f;
            detC = makeSvf(high ? SvfKind::HighPass : SvfKind::LowPass, f, 0.7071, 0, sr);
            lastGr = -1.0f;
        }
    }
    inline void process(float& m, float& s) {
        if (! on && gr < 0.001f) { gr = 0; return; }
        const float d = det.process(m, detC);
        env = d * d + (env - d * d) * rms;
        const float lv = 10.0f * std::log10(env + 1.0e-12f);
        const float target = on ? std::clamp((lv - thr) * (2.0f / 3.0f), 0.0f, 6.0f) : 0.0f;
        gr = target > gr ? target + (gr - target) * att : target + (gr - target) * rel;
        if (++counter >= 16) {
            counter = 0;
            if (std::fabs(gr - lastGr) > 0.02f) {
                lastGr = gr;
                c = makeSvf(high ? SvfKind::HighShelf : SvfKind::LowShelf, freq, 0.7071, -gr, sr);
            }
        }
        m = flt[0].process(m, c);
        s = flt[1].process(s, c);
    }
    float gainReductionDb() const { return gr; }
private:
    float sr = 48000.0f, freq = -1.0f, thr = -20.0f, att = 0.9f, rel = 0.99f, rms = 0.99f, env = 0, gr = 0, lastGr = -1.0f;
    int counter = 0; bool high = false, on = false;
    SvfCoeffs detC, c; SvfState det, flt[2];
};

} // namespace mbaawka::dsp
