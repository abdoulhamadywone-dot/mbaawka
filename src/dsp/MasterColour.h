// MBAAWKA — "Chaleur": the harmonic signature of tape, tube or console, the same amount whatever the
// level of the mix. Harmonics are made from the body of the sound only and filtered again
// afterwards, so nothing folds back (no aliasing). Shared with CELLAL.
#pragma once
#include "Svf.h"
#include <array>

namespace mbaawka::dsp {

enum ColourChar { kTape = 0, kTube, kConsole, kNumColourChars };

// linear ramp towards a target, per sample
struct Ramp {
    float current = 0, target = 0, step = 0; int left = 0, len = 1;
    void setLength(int n) { len = std::max(1, n); }
    void reset(float v) { current = target = v; left = 0; }
    void setTarget(float t) {
        if (std::fabs(t - target) < 1e-7f) return;
        target = t; left = len; step = (target - current) / (float) len;
    }
    inline float next() {
        if (left > 0) { current += step; if (--left == 0) current = target; }
        return current;
    }
    bool moving() const { return left > 0; }
};

struct ColourStage {
    float amount = 0.0f;   // 0..1
    int character = kTape;

    void prepare(float sampleRate) {
        sr = sampleRate;
        aEnvRel = onePole(250.0f, sr);
        dcA = std::exp(-2.0f * (float) kPi * 15.0f / sr);
        mix.setLength((int) (0.03f * sr));
        mix.reset(0.0f);
        lastChar = -1;
        reset();
    }
    void reset() {
        env = 0;
        for (int c = 0; c < 2; ++c) { body[c].reset(); post[c].reset(); soft[c].reset(); dcX[c] = dcY[c] = 0; }
        mix.reset(std::clamp(amount, 0.0f, 1.0f));
        idle = true;
    }

    inline void process(float& l, float& r) {
        mix.setTarget(std::clamp(amount, 0.0f, 1.0f));
        const float a = mix.next();
        if (a <= 0.0005f && ! mix.moving()) { idle = true; return; }
        if (idle || character != lastChar) configure(idle);
        idle = false;
        const float xl[2] = { body[0].process(l, bodyC), body[1].process(r, bodyC) };
        const float pk = std::max(std::max(std::fabs(l), std::fabs(r)), std::max(std::fabs(xl[0]), std::fabs(xl[1])));
        env = pk > env ? pk : aEnvRel * env + (1 - aEnvRel) * pk;
        const float e = std::max(env, 1.0e-6f);
        // glide the harmonic recipe when the character changes
        h2 += 0.002f * (h2t - h2); h3 += 0.002f * (h3t - h3);
        const float k2 = h2 * a, k3 = h3 * a;
        float* ch[2] = { &l, &r };
        for (int c = 0; c < 2; ++c) {
            const float v = xl[c] / e;
            const float added = post[c].process(e * (k2 * v * v - k3 * v * v * v), postC);
            const float d = added - dcX[c] + dcA * dcY[c];
            dcX[c] = added; dcY[c] = d;
            float y = *ch[c] + d;
            if (softTop) y = soft[c].process(y, softC[(size_t) std::clamp((int) (a * 8.0f), 0, 8)]);
            *ch[c] = y;
        }
    }

private:
    void configure(bool snap) {
        lastChar = character;
        float bodyHz = 5000.0f;
        switch (character) {
            case kTape:      h2t = 0.13f; h3t = 0.06f; bodyHz = 3000.0f; break;   // tape / transformer: thick lows and mids, soft top
            case kConsole: h2t = 0.03f; h3t = 0.07f; bodyHz = 6500.0f; break;   // clean console, slight bite
            case kTube:      h2t = 0.17f; h3t = 0.04f; bodyHz = 4000.0f; break;   // tube: sweet 2nd harmonic
            default:         h2t = 0.02f; h3t = 0.08f; bodyHz = 6000.0f; break;   // modern: discreet console
        }
        if (snap) { h2 = h2t; h3 = h3t; }
        bodyC = makeSvf(SvfKind::LowPass, std::min(bodyHz, 0.4f * sr), 0.7071, 0, sr);
        postC = makeSvf(SvfKind::LowPass, std::min(9000.0f, 0.42f * sr), 0.7071, 0, sr);
        softTop = character == kTube || character == kTape;
        const float softMax = character == kTube ? -2.0f : -1.0f;
        for (int i = 0; i <= 8; ++i)
            softC[(size_t) i] = makeSvf(SvfKind::HighShelf, std::min(9500.0f, 0.42f * sr), 0.6, softMax * (float) i / 8.0f, sr);
    }

    float sr = 48000.0f, aEnvRel = 0, env = 0, dcA = 0.999f, h2 = 0, h3 = 0, h2t = 0, h3t = 0;
    float dcX[2] {}, dcY[2] {};
    SvfState body[2], post[2], soft[2];
    SvfCoeffs bodyC, postC;
    std::array<SvfCoeffs, 9> softC {};
    Ramp mix;
    int lastChar = -1;
    bool idle = true, softTop = false;
};

} // namespace mbaawka::dsp
