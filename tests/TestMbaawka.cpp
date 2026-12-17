// MBAAWKA — DSP tests: loudness against the EBU conformance signals, true peak, limiter ceiling,
// transparency, EQ accuracy, mid/side, bass mono, dynamics, comparison at equal loudness, clicks, CPU.
#include "dsp/MasterEngine.h"
#include "assistant/MasterDoctor.h"
#include <chrono>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace mbaawka;
using namespace mbaawka::dsp;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "[ OK ]" : "[FAIL]", what.c_str());
    if (! ok) ++failures;
}
static std::string f2(double v) { char b[64]; std::snprintf(b, sizeof b, "%.2f", v); return b; }

// ---------------------------------------------------------------- signals
struct Stereo { std::vector<float> l, r; size_t size() const { return l.size(); } };

static void appendSine(Stereo& s, double sr, double f, double dbfs, double seconds, double phase = 0.0) {
    const double a = std::pow(10.0, dbfs / 20.0);
    const size_t n = (size_t) std::llround(seconds * sr), base = s.l.size();
    s.l.resize(base + n); s.r.resize(base + n);
    for (size_t i = 0; i < n; ++i) {
        const float v = (float) (a * std::sin(2.0 * kPiD * f * (double) (base + i) / sr + phase));
        s.l[base + i] = v; s.r[base + i] = v;
    }
}

// a "song": kick, bass, chords, hats, a voice-like tone, with a quiet verse and a loud chorus
static Stereo makeSong(double sr, double seconds, double gainDb, unsigned seed = 7, bool fullBandHats = false) {
    std::mt19937 rng(seed);
    std::normal_distribution<float> nd(0.0f, 1.0f);
    const size_t n = (size_t) (seconds * sr);
    Stereo s; s.l.assign(n, 0.0f); s.r.assign(n, 0.0f);
    const double bpm = 100.0, beat = 60.0 / bpm;
    float hpz = 0, b1 = 0, b2 = 0, b3 = 0;
    // hats and cymbals: noise between 6 and 16 kHz, like real ones (or, for the torture test, up to 24 kHz)
    const auto hatHp = makeSvf(SvfKind::HighPass, 6000.0, 0.7071, 0, sr), hatLp = makeSvf(SvfKind::LowPass, 16000.0, 0.7071, 0, sr);
    SvfState hs1, hs2;
    for (size_t i = 0; i < n; ++i) {
        const double t = (double) i / sr;
        const double inBeat = std::fmod(t, beat);
        const double section = std::fmod(t, 16.0) < 8.0 ? 0.55 : 1.0;      // verse / chorus
        // kick: pitched sine sweep with decay
        const double kick = 0.9 * std::exp(-inBeat * 18.0) * std::sin(2 * kPiD * (50.0 + 90.0 * std::exp(-inBeat * 30.0)) * inBeat);
        // bass
        const double bassF = (std::fmod(t, beat * 4) < beat * 2) ? 55.0 : 73.4;
        const double bass = 0.35 * std::sin(2 * kPiD * bassF * t) + 0.08 * std::sin(2 * kPiD * bassF * 2 * t);
        // chords (stereo)
        const double ch = 0.10 * (std::sin(2 * kPiD * 220.0 * t) + std::sin(2 * kPiD * 277.2 * t) + std::sin(2 * kPiD * 329.6 * t));
        const double chR = 0.10 * (std::sin(2 * kPiD * 220.5 * t + 0.4) + std::sin(2 * kPiD * 277.0 * t + 1.1) + std::sin(2 * kPiD * 330.1 * t + 0.2));
        // hats: high-passed noise bursts on 8ths
        const double eighth = std::fmod(t, beat * 0.5);
        const float wn = nd(rng);
        hpz = 0.6f * hpz + 0.4f * wn;
        const float hatNoise = fullBandHats ? (wn - hpz) : 2.5f * hs2.process(hs1.process(wn, hatHp), hatLp);
        const double hat = 0.12 * std::exp(-eighth * 60.0) * hatNoise;
        // voice-like tone with vibrato and harmonics
        const double vf = 330.0 * (1.0 + 0.01 * std::sin(2 * kPiD * 5.5 * t));
        const double voice = section * 0.12 * (std::sin(2 * kPiD * vf * t) + 0.5 * std::sin(4 * kPiD * vf * t) + 0.3 * std::sin(6 * kPiD * vf * t));
        // a bit of pink-ish noise for "air"
        b1 = 0.99f * b1 + 0.01f * nd(rng); b2 = 0.9f * b2 + 0.1f * nd(rng); b3 = 0.5f * b3 + 0.5f * nd(rng);
        const double air = 0.01 * (b2 + b3);
        const double mono = section * (kick + bass) + voice + hat + air;
        s.l[i] = (float) (mono + section * ch);
        s.r[i] = (float) (mono + section * chR);
    }
    const float g = (float) std::pow(10.0, gainDb / 20.0);
    for (size_t i = 0; i < n; ++i) { s.l[i] *= g; s.r[i] *= g; }
    return s;
}

static double meterIntegrated(const Stereo& s, double sr, double* lra = nullptr, double* tp = nullptr) {
    LoudnessMeter m; m.prepare(sr);
    for (size_t i = 0; i < s.size(); ++i) m.push(s.l[i], s.r[i]);
    if (lra) *lra = m.loudnessRange();
    if (tp) *tp = 20.0 * std::log10(std::max(1e-9f, m.truePeakMax()));
    return m.integratedLufs();
}

// reference true peak: 16x sinc interpolation with a long kernel (independent of the plugin's filters)
static double referenceTruePeakDb(const std::vector<float>& x) {
    const int half = 64, over = 16;
    double best = 0;
    std::vector<double> win((size_t) (2 * half + 1));
    for (int k = -half; k <= half; ++k) {
        const double r = (double) k / (half + 1);
        win[(size_t) (k + half)] = 0.5 * (1.0 + std::cos(kPiD * r));
    }
    for (size_t i = (size_t) half; i + (size_t) half < x.size(); ++i) {
        best = std::max(best, (double) std::fabs(x[i]));
        // only look between samples that are already loud
        if (std::max(std::fabs(x[i]), std::fabs(x[i + 1])) < 0.5 * best) continue;
        for (int p = 1; p < over; ++p) {
            const double frac = (double) p / over;
            double acc = 0;
            for (int k = -half + 1; k <= half; ++k) {
                const double t = frac - k;
                const double sinc = std::sin(kPiD * t) / (kPiD * t);
                const double r = t / (half + 1);
                const double w = std::fabs(r) < 1 ? 0.5 * (1.0 + std::cos(kPiD * r)) : 0;
                acc += x[(size_t) ((long long) i + k)] * sinc * w;
            }
            best = std::max(best, std::fabs(acc));
        }
    }
    return 20.0 * std::log10(std::max(best, 1e-12));
}

static Stereo run(MasterEngine& e, const Stereo& in, const EngineParams& p, int block = 512) {
    Stereo out = in;
    for (size_t off = 0; off < in.size(); off += (size_t) block) {
        const int len = (int) std::min((size_t) block, in.size() - off);
        e.process(out.l.data() + off, out.r.data() + off, len, p);
    }
    return out;
}

static EngineParams neutral() {
    EngineParams p;
    p.subOn = false; p.dynOn = false; p.glueOn = false; p.monoBassOn = false; p.width = 1.0f;
    p.colourOn = false; p.driveDb = 0; p.clipOn = false; p.ceilingDb = 0.0f; p.tilt = 0;
    return p;
}

static double gainAt(const EngineParams& p, double f, double sr, bool sideSignal) {
    MasterEngine e; e.prepare(sr, 512);
    Stereo s; appendSine(s, sr, f, -20.0, 1.0);
    if (sideSignal) for (auto& v : s.r) v = -v;
    auto o = run(e, s, p);
    const size_t a = (size_t) (0.6 * sr), b = s.size();
    double ei = 0, eo = 0;
    for (size_t i = a; i < b; ++i) { ei += (double) s.l[i] * s.l[i]; eo += (double) o.l[i] * o.l[i]; }
    return 10.0 * std::log10(eo / ei);
}

int main() {
    const double sr = 48000.0;

    // ================================================================ loudness (EBU Tech 3341 / 3342)
    {
        Stereo s; appendSine(s, sr, 1000.0, -23.0, 20.0);
        LoudnessMeter m; m.prepare(sr);
        for (size_t i = 0; i < s.size(); ++i) m.push(s.l[i], s.r[i]);
        check(std::fabs(m.integratedLufs() + 23.0) < 0.1 && std::fabs(m.momentaryLufs() + 23.0) < 0.1 && std::fabs(m.shortTermLufs() + 23.0) < 0.1,
              "EBU 3341 #1: sine 1 kHz -23 dBFS = -23 LUFS (I " + f2(m.integratedLufs()) + ", M " + f2(m.momentaryLufs()) + ", S " + f2(m.shortTermLufs()) + ")");
    }
    {
        Stereo s; appendSine(s, sr, 1000.0, -33.0, 20.0);
        const double i = meterIntegrated(s, sr);
        check(std::fabs(i + 33.0) < 0.1, "EBU 3341 #2: -33 dBFS = -33 LUFS (" + f2(i) + ")");
    }
    {
        Stereo s; appendSine(s, sr, 1000.0, -36.0, 10.0); appendSine(s, sr, 1000.0, -23.0, 60.0); appendSine(s, sr, 1000.0, -36.0, 10.0);
        const double i = meterIntegrated(s, sr);
        check(std::fabs(i + 23.0) < 0.1, "EBU 3341 #3: relative gate (-36/-23/-36) = -23 LUFS (" + f2(i) + ")");
    }
    {
        Stereo s; appendSine(s, sr, 1000.0, -72.0, 10.0); appendSine(s, sr, 1000.0, -36.0, 10.0); appendSine(s, sr, 1000.0, -23.0, 60.0);
        appendSine(s, sr, 1000.0, -36.0, 10.0); appendSine(s, sr, 1000.0, -72.0, 10.0);
        const double i = meterIntegrated(s, sr);
        check(std::fabs(i + 23.0) < 0.1, "EBU 3341 #4: absolute + relative gate = -23 LUFS (" + f2(i) + ")");
    }
    {
        Stereo s; appendSine(s, sr, 1000.0, -26.0, 20.0); appendSine(s, sr, 1000.0, -20.0, 20.1); appendSine(s, sr, 1000.0, -26.0, 20.0);
        const double i = meterIntegrated(s, sr);
        check(std::fabs(i + 23.0) < 0.1, "EBU 3341 #5: -26/-20/-26 = -23 LUFS (" + f2(i) + ")");
    }
    {
        struct Case { std::vector<std::pair<double, double>> seg; double lra; };
        const Case cases[] = { { { { -20, 20 }, { -30, 20 } }, 10 }, { { { -20, 20 }, { -15, 20 } }, 5 },
                               { { { -40, 20 }, { -20, 20 } }, 20 }, { { { -50, 20 }, { -35, 20 }, { -20, 20 }, { -35, 20 }, { -50, 20 } }, 15 } };
        int k = 1;
        for (const auto& c : cases) {
            Stereo s;
            for (const auto& sg : c.seg) appendSine(s, sr, 1000.0, sg.first, sg.second);
            double lra = 0; meterIntegrated(s, sr, &lra);
            check(std::fabs(lra - c.lra) < 1.0, "EBU 3342 #" + std::to_string(k++) + ": LRA " + f2(c.lra) + " LU (" + f2(lra) + ")");
        }
    }
    {
        // 48 kHz: a sine at fs/4 sampled at 45 degrees: samples at -6 dBFS, true peak -3.01 dBTP
        Stereo s; appendSine(s, sr, sr / 4.0, -3.0103, 5.0, kPiD / 4.0);
        double tp = 0; meterIntegrated(s, sr, nullptr, &tp);
        check(std::fabs(tp + 3.01) < 0.3, "true peak between the samples: -3.01 dBTP measured where the samples say -6 (" + f2(tp) + ")");
        double worst = 0;
        for (double f : { 997.0, 4999.0, 9973.0, 15013.0, 19001.0 }) {
            for (double ph : { 0.0, 0.7, 1.9 }) {
                Stereo q; appendSine(q, sr, f, -6.0, 0.5, ph);
                double t = 0; meterIntegrated(q, sr, nullptr, &t);
                worst = std::max(worst, std::fabs(t + 6.0));
            }
        }
        check(worst < 0.5, "true peak of sines 1 to 19 kHz within 0.5 dB (worst " + f2(worst) + " dB)");
    }

    // ================================================================ transparency
    {
        MasterEngine e; e.prepare(sr, 512);
        auto song = makeSong(sr, 6.0, -12.0);
        auto p = neutral();
        auto o = run(e, song, p);
        const int L = e.latency();
        double err = 0;
        for (size_t i = (size_t) L; i < song.size(); ++i)
            err = std::max(err, (double) std::max(std::fabs(o.l[i] - song.l[i - (size_t) L]), std::fabs(o.r[i] - song.r[i - (size_t) L])));
        check(err < 2e-6, "everything neutral: the output is the input, delayed by " + std::to_string(L) + " samples (max error " + std::to_string(err) + ")");
        check(L > 0 && L < (int) (0.01 * sr), "latency reported and short: " + f2(1000.0 * L / sr) + " ms");
    }

    // ================================================================ limiter
    {
        for (int ch : { (int) kLimTransparent, (int) kLimPunch, (int) kLimLoud }) {
            MasterEngine e; e.prepare(sr, 512);
            auto song = makeSong(sr, 12.0, -6.0, 3 + (unsigned) ch);
            auto p = neutral();
            p.driveDb = 12.0f; p.ceilingDb = -1.0f; p.limChar = ch; p.clipOn = (ch == kLimLoud); p.clip = 0.6f;
            auto o = run(e, song, p);
            const double tpl = referenceTruePeakDb(o.l), tpr = referenceTruePeakDb(o.r);
            double sp = 0; bool finite = true;
            for (size_t i = 0; i < o.size(); ++i) { sp = std::max(sp, (double) std::max(std::fabs(o.l[i]), std::fabs(o.r[i]))); finite &= std::isfinite(o.l[i]) && std::isfinite(o.r[i]); }
            const double tp = std::max(tpl, tpr);
            const char* nm[] = { "Transparent", "Punch", "Fort" };
            check(finite && tp <= -1.0 + 0.1, std::string("limiter ") + nm[ch] + ": +12 dB into a -1 dBTP ceiling, true peak out " + f2(tp) + " dBTP (sample peak " + f2(20 * std::log10(sp)) + ")");
        }
        // torture test: loud white-noise hats reaching 24 kHz
        MasterEngine e; e.prepare(sr, 512);
        auto song = makeSong(sr, 12.0, -6.0, 3, true);
        auto p = neutral(); p.driveDb = 12.0f; p.ceilingDb = -1.0f;
        auto o = run(e, song, p);
        const double tp = std::max(referenceTruePeakDb(o.l), referenceTruePeakDb(o.r));
        double mtp = 0; meterIntegrated(o, sr, nullptr, &mtp);
        check(tp <= -1.0 + 0.25 && mtp <= -1.0 + 0.02, "limiter, torture test (noise up to 24 kHz): ideal true peak " + f2(tp) + " dBTP, BS.1770 meter " + f2(mtp) + " dBTP");
    }
    {
        // the limiter does nothing below the ceiling
        MasterEngine e; e.prepare(sr, 512);
        auto song = makeSong(sr, 4.0, -20.0);
        auto p = neutral(); p.ceilingDb = -1.0f;
        auto o = run(e, song, p);
        const int L = e.latency();
        double err = 0;
        for (size_t i = (size_t) L; i < song.size(); ++i) err = std::max(err, (double) std::fabs(o.l[i] - song.l[i - (size_t) L]));
        check(err < 2e-6, "limiter untouched below the ceiling (error " + std::to_string(err) + ")");
    }

    // ================================================================ EQ accuracy and mid/side
    {
        auto p = neutral();
        p.lowGain = 3.0f; p.lowFreq = 100.0f;
        p.hmGain = -2.5f; p.hmFreq = 3000.0f; p.hmQ = 1.2f;
        p.airGain = 2.0f; p.airFreq = 12000.0f;
        p.tilt = -2.0f;
        double worst = 0;
        for (double f : { 60.0, 150.0, 700.0, 3000.0, 6000.0, 14000.0 }) {
            const double meas = gainAt(p, f, sr, false), exp = MasterEngine::eqResponseDb(p, f, sr, false);
            worst = std::max(worst, std::fabs(meas - exp));
        }
        check(worst < 0.1, "correction EQ: measured gain = drawn curve (worst " + f2(worst) + " dB)");
        auto q = neutral(); q.lmGain = 4.0f; q.lmFreq = 400.0f; q.lmPlace = kPlaceMid;
        const double mid = gainAt(q, 400.0, sr, false), side = gainAt(q, 400.0, sr, true);
        check(std::fabs(mid - 4.0) < 0.15 && std::fabs(side) < 0.05, "a band on Mid touches the centre only (mid " + f2(mid) + " dB, side " + f2(side) + " dB)");
        q.lmPlace = kPlaceSide;
        const double mid2 = gainAt(q, 400.0, sr, false), side2 = gainAt(q, 400.0, sr, true);
        check(std::fabs(mid2) < 0.05 && std::fabs(side2 - 4.0) < 0.15, "a band on Side touches the sides only (mid " + f2(mid2) + " dB, side " + f2(side2) + " dB)");
        auto t = neutral(); t.tilt = 6.0f;
        const double lo = gainAt(t, 100.0, sr, false), hi = gainAt(t, 10000.0, sr, false);
        check(std::fabs((hi - lo) - 6.0 * (2.0 / 3.0)) < 0.5, "tilt +6 dB over 10 octaves: +" + f2(hi - lo) + " dB between 100 Hz and 10 kHz (expected 4)");
        auto u = neutral(); u.subOn = true; u.subFreq = 30.0f;
        const double g15 = gainAt(u, 15.0, sr, false), g80 = gainAt(u, 80.0, sr, false);
        check(g15 < -20.0 && std::fabs(g80) < 0.3, "sub cut 30 Hz: 15 Hz " + f2(g15) + " dB, 80 Hz " + f2(g80) + " dB");
    }

    // ================================================================ stereo
    {
        auto p = neutral(); p.monoBassOn = true; p.monoBassFreq = 120.0f;
        const double s50 = gainAt(p, 50.0, sr, true), s1k = gainAt(p, 1000.0, sr, true), m50 = gainAt(p, 50.0, sr, false);
        check(s50 < -15.0 && std::fabs(s1k) < 0.2 && std::fabs(m50) < 0.05,
              "basses mono 120 Hz: side at 50 Hz " + f2(s50) + " dB, side at 1 kHz " + f2(s1k) + " dB, centre untouched");
        auto w = neutral(); w.width = 1.5f;
        const double ws = gainAt(w, 1000.0, sr, true), wm = gainAt(w, 1000.0, sr, false);
        check(std::fabs(ws - 20.0 * std::log10(1.5)) < 0.05 && std::fabs(wm) < 0.05, "largeur 150 %: sides +" + f2(ws) + " dB, centre " + f2(wm) + " dB");
    }

    // ================================================================ dynamics
    {
        MasterEngine e; e.prepare(sr, 512);
        auto song = makeSong(sr, 8.0, -6.0);
        auto p = neutral(); p.dynOn = true; p.glueOn = true; p.glueThr = -20.0f; p.glueRatio = 4.0f; p.glueAttack = 10; p.glueRelease = 0;
        float maxGr = 0;
        Stereo o = song;
        for (size_t off = 0; off < song.size(); off += 512) {
            const int len = (int) std::min((size_t) 512, song.size() - off);
            e.process(o.l.data() + off, o.r.data() + off, len, p);
            maxGr = std::max(maxGr, e.tele.glueGr.exchange(0.0f));
        }
        const double li = meterIntegrated(song, sr), lo = meterIntegrated(o, sr);
        check(maxGr > 3.0f && lo < li - 1.0, "glue compresses a loud mix (up to " + f2(maxGr) + " dB, " + f2(li) + " -> " + f2(lo) + " LUFS)");
        MasterEngine e2; e2.prepare(sr, 512);
        auto q = p; q.glueMix = 0.0f;
        auto o2 = run(e2, song, q);
        double err = 0;
        const int L = e2.latency();
        for (size_t i = (size_t) L; i < song.size(); ++i) err = std::max(err, (double) std::fabs(o2.l[i] - song.l[i - (size_t) L]));
        check(err < 2e-6, "glue at 0 % mix leaves the sound untouched");
    }
    {
        // graves: a mix whose low end jumps out gets its low shelf pulled down only then
        MasterEngine e; e.prepare(sr, 512);
        Stereo s; appendSine(s, sr, 60.0, -30.0, 2.0); appendSine(s, sr, 60.0, -8.0, 2.0);
        auto p = neutral(); p.dynOn = true; p.lowCtlOn = true; p.lowCtlFreq = 120.0f; p.lowCtlThr = -20.0f;
        auto o = run(e, s, p);
        auto rmsDb = [&](const std::vector<float>& x, double a, double b) {
            double en = 0; const size_t i0 = (size_t) (a * sr), i1 = (size_t) (b * sr);
            for (size_t i = i0; i < i1; ++i) en += (double) x[i] * x[i];
            return 10.0 * std::log10(en / (double) (i1 - i0));
        };
        const double quiet = rmsDb(o.l, 1.0, 1.9) - rmsDb(s.l, 1.0, 1.9), loud = rmsDb(o.l, 3.0, 3.9) - rmsDb(s.l, 3.0, 3.9);
        check(std::fabs(quiet) < 0.3 && loud < -2.0, "graves dynamiques: quiet bass untouched (" + f2(quiet) + " dB), loud bass held (" + f2(loud) + " dB)");
    }

    // ================================================================ comparison at equal loudness, delta
    {
        MasterEngine e; e.prepare(sr, 512);
        auto song = makeSong(sr, 20.0, -14.0);
        auto p = neutral(); p.driveDb = 9.0f; p.ceilingDb = -1.0f; p.clipOn = true; p.clip = 0.5f;
        auto master = run(e, song, p);
        MasterEngine e2; e2.prepare(sr, 512);
        auto q = p; q.listen = kListenCompare;
        auto cmp = run(e2, song, q);
        Stereo a, b;
        const size_t from = (size_t) (8.0 * sr);
        a.l.assign(master.l.begin() + (long) from, master.l.end()); a.r.assign(master.r.begin() + (long) from, master.r.end());
        b.l.assign(cmp.l.begin() + (long) from, cmp.l.end()); b.r.assign(cmp.r.begin() + (long) from, cmp.r.end());
        const double lm = meterIntegrated(a, sr), lc = meterIntegrated(b, sr), li = meterIntegrated(song, sr);
        check(std::fabs(lm - lc) < 1.0 && lm > li + 5.0, "Comparer: the original plays as loud as the master (" + f2(lc) + " vs " + f2(lm) + " LUFS, original " + f2(li) + ")");
        MasterEngine e3; e3.prepare(sr, 512);
        auto d = neutral(); d.listen = kListenDelta; d.ceilingDb = 0.0f;
        auto quiet = makeSong(sr, 4.0, -20.0);
        auto dl = run(e3, quiet, d);
        double mx = 0; for (size_t i = 4800; i < dl.size(); ++i) mx = std::max(mx, (double) std::fabs(dl.l[i]));
        check(mx < 1e-5, "Delta is silent when nothing is limited (" + std::to_string(mx) + ")");
    }

    // ================================================================ clicks when settings move
    {
        auto song = makeSong(sr, 6.0, -14.0);
        auto steps = [&](std::function<void(EngineParams&, int)> change) {
            MasterEngine e; e.prepare(sr, 512);
            Stereo o = song;
            auto p = neutral(); p.ceilingDb = -1.0f;
            int blk = 0;
            for (size_t off = 0; off < song.size(); off += 256, ++blk) {
                const int len = (int) std::min((size_t) 256, song.size() - off);
                change(p, blk);
                e.process(o.l.data() + off, o.r.data() + off, len, p);
            }
            double worst = 0;
            for (size_t i = 1; i < o.size(); ++i) worst = std::max(worst, (double) std::fabs(o.l[i] - o.l[i - 1]));
            return worst;
        };
        const double base = steps([](EngineParams&, int) {});
        const double baseLoud = steps([](EngineParams& p, int) { p.driveDb = 10.0f; });
        const double eq = steps([](EngineParams& p, int b) { p.lmGain = (b / 40) % 2 ? 6.0f : -6.0f; p.lmFreq = (b / 60) % 2 ? 200.0f : 800.0f; p.lowPlace = (b / 50) % 3; p.lowGain = 4.0f; });
        const double sw = steps([](EngineParams& p, int b) { p.monoBassOn = (b / 30) % 2; p.clipOn = (b / 45) % 2; p.clip = 0.8f; p.subOn = (b / 35) % 2; p.subFreq = 40; p.eqOn = (b / 55) % 2; p.width = (b / 25) % 2 ? 1.6f : 0.6f; });
        const double lis = steps([](EngineParams& p, int b) { p.driveDb = 6.0f; p.listen = (b / 50) % 3; p.mono = (b / 65) % 2; });
        const double lim = steps([](EngineParams& p, int b) { p.driveDb = (b / 40) % 2 ? 10.0f : 0.0f; p.limChar = (b / 70) % 3; });
        check(eq < base * 1.6 && sw < base * 1.6 && lis < baseLoud * 1.6 && lim < baseLoud * 1.6,
              "no clicks when settings jump (largest step: neutral " + f2(base) + ", EQ " + f2(eq) + ", switches " + f2(sw) +
              ", listening modes " + f2(lis) + ", drive/limiter " + f2(lim) + " vs loud " + f2(baseLoud) + ")");
    }


    // ================================================================ Assistant Perfect
    {
        using namespace mbaawka::assist;
        auto shape = [&](Stereo s, std::vector<std::pair<SvfKind, std::array<double, 3>>> filters) {
            for (auto& f : filters) {
                const auto c = makeSvf(f.first, f.second[0], f.second[1], f.second[2], sr);
                SvfState a, b;
                for (size_t i = 0; i < s.size(); ++i) { s.l[i] = a.process(s.l[i], c); s.r[i] = b.process(s.r[i], c); }
            }
            return s;
        };
        auto has = [](const Diagnosis& d, Kind k) { for (const auto& f : d.findings) if (f.kind == k) return true; return false; };
        auto names = [](const Diagnosis& d) { std::string s; for (const auto& f : d.findings) s += std::to_string((int) f.kind) + " "; return s; };
        EngineParams cur;

        // 1. a dull, boomy, quiet mix for Spotify
        auto dull = shape(makeSong(sr, 40.0, -16.0, 11), { { SvfKind::LowPass, { 5000.0, 0.7071, 0.0 } }, { SvfKind::LowShelf, { 120.0, 0.7071, 6.0 } } });
        const auto t0 = std::chrono::steady_clock::now();
        auto d1 = analyse(dull.l.data(), dull.r.data(), (int) dull.size(), sr, Genre::Pop, Target::Spotify, nullptr, cur);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        check(d1.valid, "assistant: diagnosis of 40 s of mix in " + f2(secs) + " s (findings: " + names(d1) + ")");
        check(d1.proposal.airGain > 0.5f || d1.proposal.tilt > 0.5f, "dull mix: more air / brighter balance (air " + f2(d1.proposal.airGain) + " dB, tilt " + f2(d1.proposal.tilt) + ")");
        check(d1.proposal.lowGain < -0.5f || d1.proposal.tilt > 0.5f, "boomy mix: less bass (basses " + f2(d1.proposal.lowGain) + " dB, tilt " + f2(d1.proposal.tilt) + ")");
        const float check1 = simulateLoudness(dull.l.data(), dull.r.data(), (int) dull.size(), sr, d1.proposal);
        check(std::fabs(check1 + 14.0f) < 0.3f && d1.resultTp <= -0.9f,
              "Spotify: the proposed master measures " + f2(check1) + " LUFS (target -14), true peak " + f2(d1.resultTp) + " dBTP, drive +" + f2(d1.proposal.driveDb) + " dB");

        // 2. a harsh, thin mix for Apple Music
        auto harsh = shape(makeSong(sr, 30.0, -12.0, 12), { { SvfKind::Bell, { 3200.0, 1.0, 7.0 } }, { SvfKind::HighPass, { 160.0, 0.7071, 0.0 } } });
        auto d2 = analyse(harsh.l.data(), harsh.r.data(), (int) harsh.size(), sr, Genre::Pop, Target::AppleMusic, nullptr, cur);
        check(d2.valid && (d2.proposal.hmGain < -0.5f || d2.proposal.tilt < -0.5f) && (has(d2, Kind::Harsh) || has(d2, Kind::Bright)),
              "harsh mix: presence pulled down (" + f2(d2.proposal.hmGain) + " dB at " + f2(d2.proposal.hmFreq) + " Hz, tilt " + f2(d2.proposal.tilt) + ") findings " + names(d2));
        check(has(d2, Kind::BassLight) || d2.proposal.lowGain > 0.5f || d2.proposal.tilt < -0.5f, "thin mix: low end helped (basses " + f2(d2.proposal.lowGain) + " dB)");
        check(std::fabs(d2.resultLufs + 16.0f) < 0.3f, "Apple Music: master at " + f2(d2.resultLufs) + " LUFS (target -16)");

        // 3. wide bass and phase
        auto wide = makeSong(sr, 20.0, -14.0, 13);
        for (size_t i = 0; i < wide.size(); ++i) { const float b = 0.25f * (float) std::sin(2 * kPiD * 55.0 * (double) i / sr); wide.l[i] += b; wide.r[i] -= b; }
        auto d3 = analyse(wide.l.data(), wide.r.data(), (int) wide.size(), sr, Genre::Afro, Target::YouTube, nullptr, cur);
        check(has(d3, Kind::BassWide) && d3.proposal.monoBassOn, "bass in the sides is detected and made mono (side/mid below 100 Hz " + f2(d3.mix.lowSideDb) + " dB)");
        auto phase = makeSong(sr, 20.0, -14.0, 14);
        for (size_t i = 0; i < phase.size(); ++i) phase.r[i] = -0.9f * phase.l[i] + 0.1f * phase.r[i];
        auto d4 = analyse(phase.l.data(), phase.r.data(), (int) phase.size(), sr, Genre::Pop, Target::Spotify, nullptr, cur);
        check(has(d4, Kind::PhaseIssue) && d4.proposal.width < 1.0f, "phase problem detected (correlation " + f2(d4.mix.corr) + ")");

        // 4. silence, too short
        std::vector<float> z((size_t) (20 * sr), 0.0f);
        auto d5 = analyse(z.data(), z.data(), (int) z.size(), sr, Genre::Pop, Target::Spotify, nullptr, cur);
        auto d6 = analyse(dull.l.data(), dull.r.data(), (int) (2 * sr), sr, Genre::Pop, Target::Spotify, nullptr, cur);
        check(d5.notEnough && d6.notEnough, "silence or too little audio: the assistant asks for more");

        // 5. aim at a reference song (brighter and louder)
        auto ref = shape(makeSong(sr, 30.0, -4.0, 15), { { SvfKind::HighShelf, { 6000.0, 0.7071, 4.0 } } });
        MasterEngine re; re.prepare(sr, 512);
        auto rp = neutral(); rp.driveDb = 6.0f; rp.ceilingDb = -1.0f; rp.clipOn = true; rp.clip = 0.5f;
        ref = run(re, ref, rp);
        const auto refProfile = measure(ref.l.data(), ref.r.data(), (int) ref.size(), sr);
        auto d7 = analyse(dull.l.data(), dull.r.data(), (int) dull.size(), sr, Genre::Pop, Target::Reference, &refProfile, cur);
        check(refProfile.valid && d7.valid && (d7.proposal.airGain > 0.5f || d7.proposal.tilt > 0.5f) && std::fabs(d7.resultLufs - std::clamp(refProfile.lufs, -20.0f, -7.0f)) < 0.4f,
              "reference song (" + f2(refProfile.lufs) + " LUFS): brighter balance and the same loudness (" + f2(d7.resultLufs) + " LUFS)");
    }

    // ================================================================ CPU
    {
        MasterEngine e; e.prepare(sr, 512);
        auto song = makeSong(sr, 10.0, -10.0);
        EngineParams p; p.dynOn = true; p.glueOn = true; p.lowCtlOn = true; p.highCtlOn = true; p.colourOn = true; p.clipOn = true;
        p.driveDb = 6; p.lowGain = 1; p.lmGain = -1; p.hmGain = 1; p.airGain = 1; p.tilt = 0.5f;
        // best of two runs (the test machine may be busy with something else); 32-bit builds are slower
        double secs = 1.0e9;
        for (int k = 0; k < 2; ++k) {
            const auto t0 = std::chrono::steady_clock::now();
            run(e, song, p);
            secs = std::min(secs, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        }
        const double limit = sizeof(void*) == 4 ? 0.30 : 0.20;
        check(secs < 10.0 * limit, "CPU: everything on, 10 s of stereo in " + f2(secs * 1000.0) + " ms (" + f2(100.0 * secs / 10.0) + " % of one core)");
    }

    std::printf("\n%s (%d failure%s)\n", failures == 0 ? "ALL DSP TESTS PASSED" : "SOME TESTS FAILED", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
