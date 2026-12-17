#include "MasterDoctor.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <numeric>

namespace mbaawka::assist {

using namespace mbaawka::dsp;

// ---------------------------------------------------------------- platforms
TargetSpec targetSpec(Target t, float referenceLufs) {
    switch (t) {
        case Target::Spotify:    return { -14.0f, -1.0f };
        case Target::YouTube:    return { -14.0f, -1.0f };
        case Target::AppleMusic: return { -16.0f, -1.0f };
        case Target::Tidal:      return { -14.0f, -1.0f };
        case Target::Amazon:     return { -14.0f, -1.0f };
        case Target::Deezer:     return { -15.0f, -1.0f };
        case Target::SoundCloud: return { -14.0f, -1.0f };
        case Target::Social:     return { -14.0f, -1.0f };
        case Target::Broadcast:  return { -23.0f, -1.0f };   // EBU R128 radio / TV
        case Target::Club:       return { -9.0f, -1.0f };
        case Target::Reference:  return { std::clamp(referenceLufs, -20.0f, -7.0f), -1.0f };
        default:                 return { -14.0f, -1.0f };
    }
}

const std::array<float, kBands>& bandCentres() {
    static const std::array<float, kBands> c = { 20, 25, 31.5f, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000,
                                                 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000 };
    return c;
}

namespace {

constexpr int kZoneFirst[kZones] = { 0, 4, 9, 14, 20, 25, 28 };
constexpr int kZoneLast[kZones]  = { 3, 8, 13, 19, 24, 27, 29 };   // 20 kHz is left out: many files stop before

// ---------------------------------------------------------------- FFT (radix 2)
void fft(std::vector<std::complex<float>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kPiD / (double) len;
        const std::complex<float> wl((float) std::cos(ang), (float) std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

// target curves: a modern master, shaped by genre (third octaves, dB, normalised later)
std::array<float, kBands> targetCurve(Genre g) {
    std::array<float, kBands> t = { -6, -2, 2, 5, 7, 8, 8, 7, 6, 5, 4, 3.5f, 3, 2.5f, 2, 1.5f, 0.7f, 0, -0.7f, -1.4f, -2, -2.6f, -3.2f,
                                    -4, -5, -6, -7.5f, -9, -10.5f, -13, -20 };
    auto add = [&](int a, int b, float v) { for (int i = a; i <= b; ++i) t[(size_t) i] += v; };
    switch (g) {
        case Genre::Afro:     add(2, 3, 1.0f); add(4, 7, 1.0f); add(20, 24, 0.5f); add(25, 27, 0.5f); break;
        case Genre::Mbalax:   add(9, 13, 0.5f); add(20, 24, 1.5f); add(25, 27, 1.0f); break;
        case Genre::Rap:      t[1] += 4; t[2] += 5; t[3] += 5; t[4] += 4; add(5, 7, 2.0f); add(9, 13, -0.5f); add(28, 29, 0.5f); break;
        case Genre::Acoustic: add(0, 3, -4.0f); add(4, 7, -2.0f); add(9, 13, 1.0f); add(20, 24, 0.5f); add(28, 29, -1.0f); break;
        case Genre::Electro:  add(0, 3, 2.0f); add(4, 7, 2.0f); add(25, 27, 1.0f); add(28, 29, 1.0f); break;
        default: break;
    }
    return t;
}

void normalise(std::array<float, kBands>& c) {
    float m = 0;
    for (int i = kZoneFirst[ZMid]; i <= kZoneLast[ZMid]; ++i) m += c[(size_t) i];
    m /= (float) (kZoneLast[ZMid] - kZoneFirst[ZMid] + 1);
    for (auto& v : c) v -= m;
}

std::array<float, kZones> zonesOf(const std::array<float, kBands>& c) {
    std::array<float, kZones> z {};
    for (int k = 0; k < kZones; ++k) {
        float s = 0;
        for (int i = kZoneFirst[k]; i <= kZoneLast[k]; ++i) s += c[(size_t) i];
        z[(size_t) k] = s / (float) (kZoneLast[k] - kZoneFirst[k] + 1);
    }
    return z;
}

float percentile(std::vector<float> v, float q) {
    if (v.empty()) return -200.0f;
    const size_t k = (size_t) std::clamp((double) q * (double) (v.size() - 1), 0.0, (double) (v.size() - 1));
    std::nth_element(v.begin(), v.begin() + (long) k, v.end());
    return v[k];
}

// the loudest `seconds` of the song (by 1 s mid RMS)
std::pair<int, int> loudestSection(const float* l, const float* r, int n, double sr, double seconds) {
    const int win = std::max(1, (int) sr), want = (int) (seconds * sr);
    if (n <= want) return { 0, n };
    std::vector<double> e((size_t) (n / win + 1), 0.0);
    for (int i = 0; i < n; ++i) { const double m = 0.5 * ((double) l[i] + r[i]); e[(size_t) (i / win)] += m * m; }
    const int span = std::max(1, want / win);
    double best = -1, run = 0; int bestStart = 0;
    for (int i = 0; i < (int) e.size(); ++i) {
        run += e[(size_t) i];
        if (i >= span) run -= e[(size_t) (i - span)];
        if (i >= span - 1 && run > best) { best = run; bestStart = (i - span + 1) * win; }
    }
    bestStart = std::clamp(bestStart, 0, n - want);
    return { bestStart, bestStart + want };
}

// level of one detector over time, exactly as the dynamic shelves see it (dB, every 10 ms)
std::vector<float> detectorLevels(const float* l, const float* r, int n, double sr, bool high, float freq) {
    const auto c = makeSvf(high ? SvfKind::HighPass : SvfKind::LowPass, freq, 0.7071, 0, sr);
    const float rms = onePole(high ? 3.0f : 12.0f, (float) sr);
    SvfState st;
    float env = 0;
    std::vector<float> out;
    const int step = std::max(1, (int) (0.01 * sr));
    out.reserve((size_t) (n / step + 1));
    float mx = 0;
    for (int i = 0; i < n; ++i) {
        const float d = st.process(0.5f * (l[i] + r[i]), c);
        env = d * d + (env - d * d) * rms;
        mx = std::max(mx, env);
        if ((i + 1) % step == 0) { out.push_back(10.0f * std::log10(mx + 1e-12f)); mx = 0; }
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------- measure a song
Profile measure(const float* l, const float* r, int n, double sr) {
    Profile p;
    if (n < (int) (2.0 * sr)) return p;
    p.seconds = (float) (n / sr);
    LoudnessMeter lm;
    lm.prepare(sr);
    double lr = 0, ll = 0, rr = 0, em = 0, es = 0;
    for (int i = 0; i < n; ++i) {
        lm.push(l[i], r[i]);
        lr += (double) l[i] * r[i]; ll += (double) l[i] * l[i]; rr += (double) r[i] * r[i];
        const double m = 0.5 * ((double) l[i] + r[i]), s = 0.5 * ((double) l[i] - r[i]);
        em += m * m; es += s * s;
    }
    p.lufs = (float) lm.integratedLufs();
    p.lra = (float) lm.loudnessRange();
    p.tp = 20.0f * std::log10(std::max(lm.truePeakMax(), 1e-9f));
    p.plr = p.tp - p.lufs;
    p.corr = (ll > 1e-12 && rr > 1e-12) ? (float) (lr / std::sqrt(ll * rr)) : 1.0f;
    p.widthDb = em > 1e-12 ? (float) (10.0 * std::log10(es / em + 1e-9)) : -60.0f;
    if (p.lufs < -70.0f) return p;

    // long-term spectrum of the loud frames (mid and side)
    const int N = sr > 60000.0 ? 16384 : 8192, hop = N / 2;
    std::vector<float> win((size_t) N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * (float) std::cos(2.0 * kPiD * i / (N - 1));
    std::vector<float> frameDb;
    for (int s = 0; s + N <= n; s += hop) {
        double e = 0;
        for (int i = 0; i < N; i += 4) { const double m = 0.5 * ((double) l[s + i] + r[s + i]); e += m * m; }
        frameDb.push_back((float) (10.0 * std::log10(e / (N / 4) + 1e-12)));
    }
    if (frameDb.empty()) return p;
    const float gate = std::max(*std::max_element(frameDb.begin(), frameDb.end()) - 20.0f, -70.0f);
    std::vector<double> pm((size_t) (N / 2 + 1), 0.0), ps((size_t) (N / 2 + 1), 0.0);
    std::vector<std::complex<float>> buf((size_t) N);
    int used = 0;
    for (int f = 0, s = 0; s + N <= n; s += hop, ++f) {
        if (frameDb[(size_t) f] < gate) continue;
        for (int i = 0; i < N; ++i) {
            const float m = 0.5f * (l[s + i] + r[s + i]), sd = 0.5f * (l[s + i] - r[s + i]);
            buf[(size_t) i] = { m * win[(size_t) i], sd * win[(size_t) i] };
        }
        fft(buf);
        for (int k = 0; k <= N / 2; ++k) {
            const auto a = buf[(size_t) k], b = std::conj(buf[(size_t) ((N - k) % N)]);
            const auto xm = 0.5f * (a + b), xs = std::complex<float>(0, -0.5f) * (a - b);
            pm[(size_t) k] += std::norm(xm); ps[(size_t) k] += std::norm(xs);
        }
        ++used;
    }
    if (used == 0) return p;
    const double df = sr / N;
    std::array<double, kBands> bm {}, bs {};
    for (int b = 0; b < kBands; ++b) {
        const double fc = bandCentres()[(size_t) b], lo = fc * std::pow(2.0, -1.0 / 6.0), hi = fc * std::pow(2.0, 1.0 / 6.0);
        double sm = 0, ss = 0; int cnt = 0;
        for (int k = std::max(1, (int) std::ceil(lo / df)); k <= N / 2 && k * df < hi; ++k) { sm += pm[(size_t) k]; ss += ps[(size_t) k]; ++cnt; }
        if (cnt == 0) {   // band narrower than one bin: density of the nearest bin x band width
            const int k = std::clamp((int) std::lround(fc / df), 1, N / 2);
            sm = pm[(size_t) k] * (hi - lo) / df; ss = ps[(size_t) k] * (hi - lo) / df;
        }
        bm[(size_t) b] = sm; bs[(size_t) b] = ss;
    }
    for (int b = 0; b < kBands; ++b) p.curve[(size_t) b] = (float) (10.0 * std::log10(bm[(size_t) b] + 1e-20));
    normalise(p.curve);
    p.zones = zonesOf(p.curve);
    double lowM = 0, lowS = 0;
    for (int b = 0; b <= 7; ++b) { lowM += bm[(size_t) b]; lowS += bs[(size_t) b]; }
    p.lowSideDb = lowM > 1e-20 ? (float) (10.0 * std::log10(lowS / lowM + 1e-12)) : -60.0f;
    p.valid = true;
    return p;
}

// ---------------------------------------------------------------- chain simulation
float simulateLoudness(const float* l, const float* r, int n, double sr, const EngineParams& p, float* grAvg, float* grMax, float* tp) {
    MasterEngine e;
    const int block = std::max(64, (int) std::lround(0.1 * sr));
    e.prepare(sr, block);
    std::vector<float> bl((size_t) block), br((size_t) block);
    double grSum = 0; int grN = 0; float gm = 0;
    auto q = p;
    q.listen = kListenMaster; q.mono = false; q.dither = kDitherOff;
    for (int off = 0; off < n; off += block) {
        const int len = std::min(block, n - off);
        std::copy(l + off, l + off + len, bl.begin());
        std::copy(r + off, r + off + len, br.begin());
        e.process(bl.data(), br.data(), len, q);
        const float g = e.tele.limGr.load();
        if (e.tele.outM.load() > -40.0f) { grSum += g; ++grN; }
        gm = std::max(gm, g);
    }
    // the latency tail
    std::fill(bl.begin(), bl.end(), 0.0f); std::fill(br.begin(), br.end(), 0.0f);
    e.process(bl.data(), br.data(), std::min(block, e.latency() + 16), q);
    if (grAvg) *grAvg = grN > 0 ? (float) (grSum / grN) : 0.0f;
    if (grMax) *grMax = gm;
    if (tp) *tp = 20.0f * std::log10(std::max(e.outputMeter().truePeakMax(), 1e-9f));
    return (float) e.outputMeter().integratedLufs();
}

// ---------------------------------------------------------------- diagnosis
Diagnosis analyse(const float* l, const float* r, int n, double sr, Genre genre, Target target,
                  const Profile* reference, const EngineParams& current, const Progress& progress) {
    Diagnosis d;
    auto prog = [&](float v) { if (progress) progress(v); };
    if (n < (int) (5.0 * sr)) { d.notEnough = true; return d; }
    d.mix = measure(l, r, n, sr);
    prog(0.12f);
    if (! d.mix.valid || d.mix.lufs < -60.0f) { d.notEnough = true; return d; }
    const bool useRef = target == Target::Reference && reference != nullptr && reference->valid;
    if (target == Target::Reference && ! useRef) target = Target::Spotify;
    const auto spec = targetSpec(target, useRef ? reference->lufs : -14.0f);
    d.targetLufs = spec.lufs; d.targetTp = spec.tp;

    auto& P = d.proposal;
    P = current;
    P.inputDb = 0.0f;
    P.listen = kListenMaster; P.mono = false;
    auto& F = d.findings;
    F.push_back({ Kind::Loudness, d.mix.lufs, spec.lufs, 0 });
    if (useRef) F.push_back({ Kind::ReferenceLoudness, reference->lufs, reference->plr, 0 });
    if (d.mix.tp > -0.1f) F.push_back({ Kind::AlreadyClipping, d.mix.tp, 0, 0 });

    // ---------------- tonal balance against the target
    auto tgt = useRef ? reference->curve : targetCurve(genre);
    normalise(tgt);
    d.target = tgt;
    std::array<float, kBands> dev {};
    for (int b = 0; b < kBands; ++b) dev[(size_t) b] = d.mix.curve[(size_t) b] - tgt[(size_t) b];
    // overall slope 100 Hz .. 10 kHz (dB per octave)
    double sx = 0, sy = 0, sxx = 0, sxy = 0; int cnt = 0;
    for (int b = 7; b <= 27; ++b) {
        const double x = std::log2(bandCentres()[(size_t) b] / 1000.0), y = dev[(size_t) b];
        sx += x; sy += y; sxx += x * x; sxy += x * y; ++cnt;
    }
    const double slope = (cnt * sxy - sx * sy) / std::max(1e-9, cnt * sxx - sx * sx);
    float tilt = 0;
    if (std::fabs(slope) * 10.0 > 1.5) {
        tilt = (float) std::clamp(-0.6 * slope * 10.0, -4.0, 4.0);
        F.push_back({ slope > 0 ? Kind::Bright : Kind::Dark, (float) std::fabs(slope * 10.0), tilt, 0 });
    }
    std::array<float, kBands> res = dev;
    for (int b = 0; b < kBands; ++b) res[(size_t) b] += tilt * (float) std::log2(bandCentres()[(size_t) b] / 1000.0) / 10.0f;
    const auto z = zonesOf(res);
    const auto zr = zonesOf(dev);          // before the tilt: a finding is only told when the mix really has it
    auto real = [&](int zone, bool positive) { return positive ? zr[(size_t) zone] > 0.8f : zr[(size_t) zone] < -0.8f; };
    auto tell = [&](Finding f, int zone, bool positive) { if (real(zone, positive)) F.push_back(f); };
    auto worstBand = [&](int a, int bEnd, bool highest) {
        int best = a;
        for (int b = a; b <= bEnd; ++b)
            if (highest ? res[(size_t) b] > res[(size_t) best] : res[(size_t) b] < res[(size_t) best]) best = b;
        return bandCentres()[(size_t) best];
    };
    P.eqOn = true;
    P.tilt = tilt;
    // sub: always clean what nobody hears; cut higher when there is too much
    P.subOn = true;
    P.subFreq = (genre == Genre::Rap || genre == Genre::Electro) ? 18.0f : 24.0f;
    if (z[ZSub] > 3.0f) { P.subFreq = 30.0f; F.push_back({ Kind::SubExcess, z[ZSub], 0, 30.0f }); }
    // basses
    P.lowFreq = genre == Genre::Rap ? 70.0f : genre == Genre::Acoustic ? 110.0f : 90.0f;
    P.lowGain = 0; P.lowPlace = kPlaceStereo;
    if (std::fabs(z[ZBass]) > 1.2f) {
        P.lowGain = std::clamp(-0.6f * z[ZBass], -3.0f, 3.0f);
        tell({ z[ZBass] > 0 ? Kind::BassHeavy : Kind::BassLight, std::fabs(z[ZBass]), P.lowGain, P.lowFreq }, ZBass, z[ZBass] > 0);
    }
    // bas-médium (boue)
    P.lmGain = 0; P.lmFreq = 300.0f; P.lmQ = 1.0f; P.lmPlace = kPlaceStereo;
    if (z[ZLowMid] > 1.2f) {
        P.lmFreq = worstBand(9, 13, true);
        P.lmGain = std::clamp(-0.6f * z[ZLowMid], -3.0f, 0.0f);
        tell({ Kind::Mud, z[ZLowMid], P.lmGain, P.lmFreq }, ZLowMid, true);
    } else if (z[ZLowMid] < -2.0f) {
        P.lmFreq = 250.0f; P.lmQ = 0.7f;
        P.lmGain = std::min(1.5f, -0.4f * z[ZLowMid]);
        tell({ Kind::Thin, -z[ZLowMid], P.lmGain, P.lmFreq }, ZLowMid, false);
    }
    // haut-médium (dureté / présence)
    P.hmGain = 0; P.hmFreq = 3000.0f; P.hmQ = 1.0f; P.hmPlace = kPlaceStereo;
    if (z[ZPresence] > 1.2f) {
        P.hmFreq = worstBand(20, 24, true); P.hmQ = 1.2f;
        P.hmGain = std::clamp(-0.6f * z[ZPresence], -3.0f, 0.0f);
        tell({ Kind::Harsh, z[ZPresence], P.hmGain, P.hmFreq }, ZPresence, true);
    } else if (z[ZPresence] < -1.5f) {
        P.hmFreq = 3000.0f; P.hmQ = 0.7f;
        P.hmGain = std::min(2.0f, -0.5f * z[ZPresence]);
        tell({ Kind::Dull, -z[ZPresence], P.hmGain, P.hmFreq }, ZPresence, false);
    }
    // air
    P.airGain = 0; P.airFreq = 12000.0f; P.airPlace = kPlaceStereo;
    const float air = 0.5f * (z[ZBrilliance] + z[ZAir]);
    if (std::fabs(air) > 1.2f) {
        P.airGain = std::clamp(-0.6f * air, -3.0f, 3.0f);
        if ((air < 0 && zr[ZBrilliance] + zr[ZAir] < -1.6f) || (air > 0 && zr[ZBrilliance] + zr[ZAir] > 1.6f))
            F.push_back({ air < 0 ? Kind::AirLow : Kind::AirHigh, std::fabs(air), P.airGain, P.airFreq });
    }
    prog(0.2f);

    // ---------------- dynamics
    P.dynOn = true;
    const float plr = d.mix.plr;
    float grWanted = plr > 15.0f ? 2.0f : plr > 11.0f ? 1.5f : plr > 8.0f ? 1.0f : 0.5f;
    if (useRef) grWanted = std::clamp(grWanted + 0.15f * (plr - reference->plr), 0.5f, 3.0f);
    if (plr > 16.0f) F.push_back({ Kind::VeryDynamic, plr, 0, 0 });
    if (plr < 8.0f) F.push_back({ Kind::OverCompressed, plr, 0, 0 });
    const bool punchy = genre == Genre::Afro || genre == Genre::Rap || genre == Genre::Electro || genre == Genre::Mbalax;
    P.glueOn = true;
    P.glueRatio = genre == Genre::Acoustic ? 1.5f : 2.0f;
    P.glueAttack = punchy ? 30.0f : 10.0f;
    P.glueRelease = 0.0f;
    P.glueSc = (genre == Genre::Rap || genre == Genre::Electro) ? 150.0f : 90.0f;
    P.glueMix = plr < 8.0f ? 0.5f : 1.0f;
    P.glueMakeup = 0.0f;
    {
        const auto sec = loudestSection(l, r, n, sr, 30.0);
        auto avgGr = [&](float thr) {
            GlueCompressor g;
            g.prepare(sr);
            g.set(thr, P.glueRatio, P.glueAttack, P.glueRelease, 0.0f, 1.0f, P.glueSc, true);
            g.snap();
            double s = 0; int c = 0;
            for (int i = sec.first; i < sec.second; i += 1) {
                float m = 0.5f * (l[i] + r[i]), sd = 0.5f * (l[i] - r[i]);
                g.process(m, sd);
                if ((i & 7) == 0) { s += g.gainReductionDb(); ++c; }
            }
            return c > 0 ? (float) (s / c) : 0.0f;
        };
        float lo = -50.0f, hi = 0.0f;
        for (int it = 0; it < 9; ++it) {
            const float mid = 0.5f * (lo + hi);
            if (avgGr(mid) > grWanted) lo = mid; else hi = mid;
        }
        P.glueThr = std::round(0.5f * (lo + hi) * 2.0f) * 0.5f;
    }
    prog(0.32f);
    // graves: kick + bass that jump out
    {
        const auto lv = detectorLevels(l, r, n, sr, false, 120.0f);
        std::vector<float> act;
        const float top = lv.empty() ? -200.0f : *std::max_element(lv.begin(), lv.end());
        for (float v : lv) if (v > top - 40.0f) act.push_back(v);
        const float p50 = percentile(act, 0.5f), p95 = percentile(act, 0.95f);
        P.lowCtlOn = false; P.lowCtlFreq = 120.0f; P.lowCtlThr = std::round(p95 - 2.5f);
        if (p95 - p50 > 9.0f && z[ZBass] > -1.5f) {
            P.lowCtlOn = true;
            F.push_back({ Kind::LowBoomy, p95 - p50, 0, 120.0f });
        }
    }
    // aigus: cymbals, "s" and bright synths that spike
    {
        const auto lv = detectorLevels(l, r, n, sr, true, 4500.0f);
        std::vector<float> act;
        const float top = lv.empty() ? -200.0f : *std::max_element(lv.begin(), lv.end());
        for (float v : lv) if (v > top - 45.0f) act.push_back(v);
        const float p50 = percentile(act, 0.5f), p98 = percentile(act, 0.98f), p99 = percentile(act, 0.99f);
        P.highCtlOn = false; P.highCtlFreq = 4500.0f; P.highCtlThr = std::round(p98 - 2.0f);
        if (p99 - p50 > 14.0f) {
            P.highCtlOn = true;
            F.push_back({ Kind::HighSpiky, p99 - p50, 0, 4500.0f });
        }
    }
    prog(0.4f);

    // ---------------- stereo
    P.stereoOn = true;
    P.monoBassOn = true;
    P.monoBassFreq = 100.0f;
    if (d.mix.lowSideDb > -18.0f) { P.monoBassFreq = 120.0f; F.push_back({ Kind::BassWide, d.mix.lowSideDb, 0, 120.0f }); }
    P.width = 1.0f;
    if (d.mix.corr < 0.25f) {
        P.width = 0.85f;
        F.push_back({ Kind::PhaseIssue, d.mix.corr, 0, 0 });
    } else if (useRef && std::fabs(reference->widthDb - d.mix.widthDb) > 3.0f && reference->widthDb > -40.0f) {
        P.width = std::clamp(std::pow(10.0f, (reference->widthDb - d.mix.widthDb) / 40.0f), 0.8f, 1.3f);
        F.push_back({ P.width > 1 ? Kind::TooNarrow : Kind::TooWide, d.mix.widthDb, P.width, 0 });
    } else if (d.mix.widthDb < -22.0f && d.mix.corr > 0.92f && genre != Genre::Acoustic && d.mix.widthDb > -45.0f) {
        P.width = 1.15f;
        F.push_back({ Kind::TooNarrow, d.mix.widthDb, P.width, 0 });
    } else if (d.mix.widthDb > -5.0f) {
        P.width = 0.9f;
        F.push_back({ Kind::TooWide, d.mix.widthDb, P.width, 0 });
    }

    // ---------------- warmth
    P.colourOn = true;
    switch (genre) {
        case Genre::Acoustic: P.colourChar = kTube; P.colour = 0.25f; break;
        case Genre::Electro:
        case Genre::Rap:      P.colourChar = kConsole; P.colour = 0.2f; break;
        default:              P.colourChar = kTape; P.colour = 0.25f; break;
    }

    // ---------------- output: the power that reaches the target
    P.ceilingDb = spec.tp;
    P.limChar = genre == Genre::Acoustic || genre == Genre::Pop ? kLimTransparent : kLimPunch;
    if (target == Target::Club) P.limChar = kLimLoud;
    P.limRelease = 0.0f;
    P.clipOn = true;
    P.clip = genre == Genre::Acoustic ? 0.2f : punchy ? 0.45f : 0.35f;
    if (target == Target::Broadcast) { P.clip = 0.15f; P.limChar = kLimTransparent; }

    float drive = 0.0f, ga = 0, gmx = 0, tpo = 0;
    P.driveDb = 0.0f;
    float L0 = simulateLoudness(l, r, n, sr, P, &ga, &gmx, &tpo);
    prog(0.52f);
    float dPrev = 0.0f, Lprev = L0;
    drive = std::clamp(spec.lufs - L0, -12.0f, 24.0f);
    float Lcur = L0;
    for (int it = 0; it < 5; ++it) {
        P.driveDb = drive;
        Lcur = simulateLoudness(l, r, n, sr, P, &ga, &gmx, &tpo);
        prog(0.52f + 0.09f * (float) (it + 1));
        const float err = spec.lufs - Lcur;
        if (std::fabs(err) < 0.15f) break;
        const float dL = Lcur - Lprev, dD = drive - dPrev;
        float next = (std::fabs(dL) > 0.05f && std::fabs(dD) > 0.01f) ? drive + err * dD / dL : drive + err;
        next = std::clamp(next, -12.0f, 24.0f);
        dPrev = drive; Lprev = Lcur; drive = next;
    }
    P.driveDb = std::round(drive * 10.0f) / 10.0f;
    d.resultLufs = Lcur; d.resultTp = tpo; d.resultGrAvg = ga; d.resultGrMax = gmx;
    d.resultPlr = tpo - Lcur;
    if (ga > 3.0f) F.push_back({ Kind::HardLimiting, ga, gmx, 0 });

    bool anyTone = false;
    for (const auto& f : F)
        if (f.kind != Kind::Loudness && f.kind != Kind::ReferenceLoudness && f.kind != Kind::HardLimiting) anyTone = true;
    if (! anyTone) F.push_back({ Kind::Healthy, 0, 0, 0 });
    prog(1.0f);
    d.valid = true;
    return d;
}

} // namespace mbaawka::assist
