// MBAAWKA — true-peak limiter with look-ahead.
// The gain needed for every sample is computed from the true peak (4x interpolation refined to 8x),
// held over the look-ahead window, released musically, then smoothed by a moving average over the
// window: the gain is already down when the peak arrives, never too late, without clicks.
// Sliding minimum + box filter: the gain applied to a sample — and to its 12 neighbours on each
// side, which shape the waveform between the samples — is never higher than the gain that sample
// needs. That is what keeps the true peak (not only the samples) under the ceiling.
#pragma once
#include "Oversampling.h"
#include "Svf.h"
#include <array>
#include <vector>

namespace mbaawka::dsp {

enum LimiterCharacter { kLimTransparent = 0, kLimPunch, kLimLoud, kNumLimChars };

class TruePeakLimiter {
public:
    void prepare(double sampleRate, float maxLookMs = 5.0f) {
        sr = sampleRate;
        lmax = std::max(4, (int) std::lround(maxLookMs * 0.001 * sr));
        dly = kTpLatency + lmax - 1 + kGuard;
        const size_t ring = (size_t) (dly + 8);
        for (auto& d : audio) d.assign(ring, 0.0f);
        holdVal.assign((size_t) (lmax + 2 * kGuard + 2), 1.0f);
        holdIdx.assign((size_t) (lmax + 2 * kGuard + 2), 0);
        boxBuf.assign((size_t) lmax, 1.0);
        gainDelay.assign((size_t) lmax + 2, 1.0f);
        setCharacter(kLimTransparent, 0.0f);
        reset();
    }
    void reset() {
        for (auto& t : tp) t.reset();
        for (auto& h : hist3) h.fill(0.0f);
        for (auto& d : audio) std::fill(d.begin(), d.end(), 0.0f);
        apos = 0;
        qHead = qTail = 0; n = 0;
        std::fill(boxBuf.begin(), boxBuf.end(), 1.0);
        boxSum = (double) look; boxPos = 0;
        std::fill(gainDelay.begin(), gainDelay.end(), 1.0f); gdPos = 0;
        rel = 1.0f; sustain = 0.0f; gainNow = 1.0f;
    }
    int latency() const { return dly; }

    void setCeiling(float dbTP) { ceil = dbToGain(std::min(dbTP, 0.0f) - 0.05f); }   // 0.05 dB of safety
    // character: look-ahead and release behaviour. releaseMs <= 0: automatic (program dependent)
    void setCharacter(int ch, float releaseMs) {
        float lookMs = 5.0f, fast = 40.0f, slow = 400.0f;
        switch (ch) {
            case kLimPunch: lookMs = 1.5f; fast = 25.0f; slow = 220.0f; break;
            case kLimLoud:  lookMs = 0.8f; fast = 12.0f; slow = 120.0f; break;
            default: break;
        }
        if (releaseMs > 0.0f) { fast = slow = releaseMs; }
        relFast = onePole(fast, (float) sr);
        relSlow = onePole(slow, (float) sr);
        const int L = std::clamp((int) std::lround(lookMs * 0.001 * sr), 1, lmax);
        if (L != look) {
            look = L;
            // restart the moving average on the current value: no jump
            std::fill(boxBuf.begin(), boxBuf.end(), (double) rel);
            boxSum = (double) rel * look; boxPos = 0;
        }
        susAtt = onePole(300.0f, (float) sr);
        susRel = onePole(1500.0f, (float) sr);
    }

    // in: one stereo sample. out: the stereo sample dly samples ago, limited.
    inline void process(float& l, float& r) {
        // 1. the gain this sample (TP latency ago) needs
        const float pk = std::max(peak8x(0, l), peak8x(1, r));
        const float req = pk > ceil ? ceil / pk : 1.0f;
        // 2. sliding minimum over the look-ahead window (monotonic queue)
        while (qTail != qHead && holdVal[(size_t) ((qTail - 1 + cap()) % cap())] >= req) qTail = (qTail - 1 + cap()) % cap();
        holdVal[(size_t) qTail] = req; holdIdx[(size_t) qTail] = n; qTail = (qTail + 1) % cap();
        while (holdIdx[(size_t) qHead] <= n - (look + 2 * kGuard)) qHead = (qHead + 1) % cap();
        const float h = holdVal[(size_t) qHead];
        ++n;
        // 3. release: instant down, back up at a speed that depends on how long we have been limiting
        if (h < rel) rel = h;
        else {
            const float c = relFast + (relSlow - relFast) * sustain;
            rel = h + (rel - h) * c;
        }
        const float grDb = -gainToDbFast(rel);
        sustain += (std::min(1.0f, grDb / 3.0f) - sustain) * (1.0f - (grDb / 3.0f > sustain ? susAtt : susRel));
        // 4. moving average over the window: the gain arrives smoothly and on time
        boxSum += (double) rel - boxBuf[(size_t) boxPos];
        boxBuf[(size_t) boxPos] = (double) rel;
        boxPos = (boxPos + 1) % look;
        float g = (float) (boxSum / look);
        if (g > 1.0f) g = 1.0f;
        // 5. a shorter window is delayed so the audio delay stays the same for every character
        gainDelay[(size_t) gdPos] = g;
        const int gd = lmax - look;
        const float gOut = gainDelay[(size_t) ((gdPos - gd + (int) gainDelay.size()) % (int) gainDelay.size())];
        gdPos = (gdPos + 1) % (int) gainDelay.size();
        // 6. delayed audio x gain; the sample peak can never pass the ceiling
        const int sz = (int) audio[0].size();
        audio[0][(size_t) apos] = l; audio[1][(size_t) apos] = r;
        const int rp = (apos - dly + sz) % sz;
        apos = (apos + 1) % sz;
        inL = audio[0][(size_t) rp]; inR = audio[1][(size_t) rp];
        l = std::clamp(inL * gOut, -ceil, ceil);
        r = std::clamp(inR * gOut, -ceil, ceil);
        gainNow = gOut;
        if (boxPosResync++ > 65536) { boxPosResync = 0; double s = 0; for (int i = 0; i < look; ++i) s += boxBuf[(size_t) i]; boxSum = s; }
    }
    float currentGain() const { return gainNow; }
    float delayedInL() const { return inL; }
    float delayedInR() const { return inR; }

private:
    static constexpr int kGuard = 12;   // neighbours on each side that must be as low as the peak
    static constexpr int kTpLatency = Interp4x<48>::latency();
    // 4x interpolation, plus the points half-way between (Catmull-Rom): an 8x estimate
    inline float peak8x(int c, float x) {
        float o[4];
        tp[c].push(x, o);
        auto& h = hist3[(size_t) c];
        const float v[7] = { h[0], h[1], h[2], o[0], o[1], o[2], o[3] };
        float m = std::max(std::max(std::fabs(o[0]), std::fabs(o[1])), std::max(std::fabs(o[2]), std::fabs(o[3])));
        for (int j = 1; j <= 4; ++j) {
            const float mid = (-v[j - 1] + 9.0f * v[j] + 9.0f * v[j + 1] - v[j + 2]) * (1.0f / 16.0f);
            m = std::max(m, std::fabs(mid));
        }
        h[0] = o[1]; h[1] = o[2]; h[2] = o[3];
        return m;
    }
    static inline float gainToDbFast(float g) { return 20.0f * std::log10(std::max(g, 1.0e-6f)); }
    int cap() const { return (int) holdVal.size(); }
    double sr = 48000.0;
    int lmax = 240, look = 240, dly = 0;
    Interp4x<48> tp[2] { Interp4x<48>(1.0, 8.0), Interp4x<48>(1.0, 8.0) };
    std::array<std::array<float, 3>, 2> hist3 {};
    std::vector<float> audio[2];
    int apos = 0;
    std::vector<float> holdVal; std::vector<long long> holdIdx;
    int qHead = 0, qTail = 0; long long n = 0;
    std::vector<double> boxBuf; double boxSum = 0; int boxPos = 0; int boxPosResync = 0;
    std::vector<float> gainDelay; int gdPos = 0;
    float ceil = 0.89f, rel = 1.0f, relFast = 0.99f, relSlow = 0.999f, sustain = 0, susAtt = 0.99f, susRel = 0.999f;
    float gainNow = 1.0f, inL = 0, inR = 0;
};

// Soft clipper at 4x: shaves the sharpest peaks before the limiter, with harmonics that stay in
// the audible band (the decimation filter removes what would fold back).
class SoftClipper4x {
public:
    void prepare() { reset(); }
    void reset() { for (int c = 0; c < 2; ++c) { up[c].reset(); down[c].reset(); } }
    static constexpr int latency() { return Interp4x<48>::latency() + Decim4x<193>::latency(); }
    void setThreshold(float linear) { t = std::max(linear, 1.0e-3f); tk = t * knee; span = t - tk; }
    inline void process(float& l, float& r) {
        float* ch[2] = { &l, &r };
        for (int c = 0; c < 2; ++c) {
            float o[4];
            up[c].push(*ch[c], o);
            for (int p = 0; p < 4; ++p) o[p] = shape(o[p]);
            *ch[c] = down[c].push4(o);
        }
    }
    inline float shape(float x) const {
        const float a = std::fabs(x);
        if (a <= tk) return x;
        const float y = t - span * std::exp(-(a - tk) / span);
        return x < 0 ? -y : y;
    }
private:
    Interp4x<48> up[2] { Interp4x<48>(0.96, 9.0), Interp4x<48>(0.96, 9.0) };
    Decim4x<193> down[2];
    float t = 1.0f, knee = 0.82f, tk = 0.82f, span = 0.18f;
};

} // namespace mbaawka::dsp
