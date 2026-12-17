#include "MasterEngine.h"
#include <complex>

namespace mbaawka::dsp {

namespace {
inline float ramp1(float x, float t, float k) {
    const float d = t - x;
    return std::fabs(d) < 1.0e-6f ? t : x + d * k;
}
constexpr float kBandQShelfLow = 0.7071f, kBandQShelfHigh = 0.6f;
} // namespace

void MasterEngine::prepare(double sampleRate, int) {
    sr = sampleRate;
    subA = 1.0f - std::exp(-(float) kSub / (0.03f * (float) sr));
    bands[0].kind = SvfKind::LowShelf;  bands[0].q = bands[0].tq = kBandQShelfLow;
    bands[1].kind = SvfKind::Bell;
    bands[2].kind = SvfKind::Bell;
    bands[3].kind = SvfKind::HighShelf; bands[3].q = bands[3].tq = kBandQShelfHigh;
    glue.prepare(sr);
    lowCtl.prepare(sr, false);
    highCtl.prepare(sr, true);
    colour.prepare((float) sr);
    clipper.prepare();
    limiter.prepare(sr, 5.0f);
    outStageLatency = SoftClipper4x::latency() + limiter.latency();
    latencySamples = outStageLatency;
    for (int c = 0; c < 2; ++c) {
        clipDry[c].assign((size_t) SoftClipper4x::latency() + 8, 0.0f);
        deltaDly[c].assign((size_t) outStageLatency + 8, 0.0f);
        inDly[c].assign((size_t) latencySamples + 8, 0.0f);
    }
    inMeter.prepare(sr);
    outMeter.prepare(sr);
    reset();
}

void MasterEngine::reset() {
    for (auto& b : bands) { b.sM.reset(); b.sS.reset(); }
    for (auto& s : tiltM) s.reset();
    for (auto& s : tiltS) s.reset();
    for (auto& s : subM) s.reset();
    for (auto& s : subS) s.reset();
    for (auto& s : monoS) s.reset();
    glue.reset(); lowCtl.reset(); highCtl.reset(); colour.reset();
    clipper.reset(); limiter.reset();
    for (int c = 0; c < 2; ++c) {
        std::fill(clipDry[c].begin(), clipDry[c].end(), 0.0f);
        std::fill(deltaDly[c].begin(), deltaDly[c].end(), 0.0f);
        std::fill(inDly[c].begin(), inDly[c].end(), 0.0f);
    }
    clipDryPos = deltaPos = inPos = 0;
    inMeter.reset(); outMeter.reset();
    lastOutBlocks = 0; matchDb = 0;
    cLR = cLL = cRR = eM = eS = 0; cN = 0;
    clipPkIn = clipPkOut = limGrMax = 0;
    subCounter = 0;
    history.clear();
    lastLimChar = -1; lastLimRel = -1; lastCeiling = 99;
    snapAll();
    snapPending = true;     // the first block after a reset starts on its own settings, without gliding
}

void MasterEngine::snapAll() {
    for (auto& b : bands) {
        b.f = b.tf; b.gM = b.tgM; b.gS = b.tgS; b.q = b.tq;
        b.cM = makeSvf(b.kind, b.f, b.q, b.gM, sr); b.cS = makeSvf(b.kind, b.f, b.q, b.gS, sr);
        b.activeM = b.gM != 0; b.activeS = b.gS != 0;
    }
    tiltNow = tiltTarget; designTilt(tiltNow); tiltActive = tiltNow != 0;
    subF = subFT; designSub(subF); subWet = subWetT; eqWet = eqWetT;
    monoF = monoFT; designMonoBass(monoF); monoWet = monoWetT; width = widthT;
    drive = driveT; inGain = inGainT; clipThr = clipThrT; clipWet = clipWetT;
    clipper.setThreshold(clipThr);
    lw = { lwTarget[0], lwTarget[1], lwTarget[2] };
    monoW = monoWTarget;
    glue.snap(); colour.reset();
}

void MasterEngine::designTilt(float tiltDb) {
    // a straight slope over the whole spectrum: first-order shelves two octaves apart (40 Hz .. 10 kHz)
    const float perOct = tiltDb / 10.0f;
    for (int i = 0; i < 5; ++i)
        tiltC[(size_t) i] = makeSvf(SvfKind::OnePoleHighShelf, 40.0 * std::pow(4.0, i), 0.71, 2.0f * perOct, sr);
    std::complex<double> h(1.0, 0.0);
    for (const auto& c : tiltC) h *= svfResponse(c, 1000.0, sr);
    const float norm = (float) (1.0 / std::max(std::abs(h), 1e-6));
    tiltC[0].lpGain *= norm; tiltC[0].hpGain *= norm;
}

void MasterEngine::designSub(float f) {
    // 24 dB/octave Butterworth
    subC[0] = makeSvf(SvfKind::HighPass, f, 0.5411961, 0, sr);
    subC[1] = makeSvf(SvfKind::HighPass, f, 1.3065630, 0, sr);
}

void MasterEngine::designMonoBass(float f) {
    // Linkwitz-Riley 24 dB/octave on the side: below f the image becomes mono
    monoC[0] = makeSvf(SvfKind::HighPass, f, 0.7071068, 0, sr);
    monoC[1] = monoC[0];
}

void MasterEngine::updateTargets(const EngineParams& p) {
    inGainT = dbToGain(p.inputDb);
    eqWetT = p.eqOn ? 1.0f : 0.0f;
    subWetT = (p.eqOn && p.subOn) ? 1.0f : 0.0f;
    subFT = std::clamp(p.subFreq, 10.0f, 200.0f);
    const float gains[4] = { p.lowGain, p.lmGain, p.hmGain, p.airGain };
    const float freqs[4] = { p.lowFreq, p.lmFreq, p.hmFreq, p.airFreq };
    const float qs[4] = { kBandQShelfLow, p.lmQ, p.hmQ, kBandQShelfHigh };
    const int places[4] = { p.lowPlace, p.lmPlace, p.hmPlace, p.airPlace };
    for (int i = 0; i < 4; ++i) {
        auto& b = bands[(size_t) i];
        b.tf = std::clamp(freqs[i], 20.0f, (float) (0.45 * sr));
        b.tq = std::clamp(qs[i], 0.2f, 6.0f);
        b.tgM = places[i] != kPlaceSide ? gains[i] : 0.0f;
        b.tgS = places[i] != kPlaceMid ? gains[i] : 0.0f;
    }
    tiltTarget = std::clamp(p.tilt, -12.0f, 12.0f);
    const bool dyn = p.dynOn;
    glue.set(p.glueThr, p.glueRatio, p.glueAttack, p.glueRelease, p.glueMakeup, p.glueMix, p.glueSc, dyn && p.glueOn);
    lowCtl.set(dyn && p.lowCtlOn, std::clamp(p.lowCtlFreq, 40.0f, 400.0f), p.lowCtlThr);
    highCtl.set(dyn && p.highCtlOn, std::clamp(p.highCtlFreq, 1500.0f, (float) std::min(16000.0, 0.4 * sr)), p.highCtlThr);
    widthT = p.stereoOn ? std::clamp(p.width, 0.0f, 2.0f) : 1.0f;
    monoWetT = (p.stereoOn && p.monoBassOn) ? 1.0f : 0.0f;
    monoFT = std::clamp(p.monoBassFreq, 30.0f, 400.0f);
    colour.character = std::clamp(p.colourChar, 0, (int) kNumColourChars - 1);
    colour.amount = p.colourOn ? std::clamp(p.colour, 0.0f, 1.0f) * 0.6f : 0.0f;
    driveT = dbToGain(p.driveDb);
    clipWetT = (p.clipOn && p.clip > 0.001f) ? 1.0f : 0.0f;
    clipThrT = dbToGain(std::min(p.ceilingDb, 0.0f) + (1.0f - std::clamp(p.clip, 0.0f, 1.0f)) * 6.0f);
    if (p.limChar != lastLimChar || p.limRelease != lastLimRel) {
        lastLimChar = p.limChar; lastLimRel = p.limRelease;
        limiter.setCharacter(p.limChar, p.limRelease);
    }
    if (p.ceilingDb != lastCeiling) { lastCeiling = p.ceilingDb; limiter.setCeiling(p.ceilingDb); }
    for (int k = 0; k < kNumListen; ++k) lwTarget[(size_t) k] = p.listen == k ? 1.0f : 0.0f;
    monoWTarget = p.mono ? 1.0f : 0.0f;
}

void MasterEngine::smoothStep() {
    auto approach = [&](float& v, float t, bool logDomain) {
        if (v == t) return false;
        if (logDomain) {
            const float lv = std::log(v), lt = std::log(t);
            const float nl = lv + (lt - lv) * subA;
            v = std::fabs(nl - lt) < 1.0e-4f ? t : std::exp(nl);
        } else {
            const float nv = v + (t - v) * subA;
            v = std::fabs(nv - t) < 1.0e-3f ? t : nv;
        }
        return true;
    };
    for (auto& b : bands) {
        bool ch = approach(b.f, b.tf, true);
        ch |= approach(b.q, b.tq, true);
        const bool chM = approach(b.gM, b.tgM, false), chS = approach(b.gS, b.tgS, false);
        if (ch || chM) b.cM = makeSvf(b.kind, b.f, b.q, b.gM, sr);
        if (ch || chS) b.cS = makeSvf(b.kind, b.f, b.q, b.gS, sr);
        const bool aM = b.gM != 0.0f || b.tgM != 0.0f, aS = b.gS != 0.0f || b.tgS != 0.0f;
        if (aM && ! b.activeM) b.sM.reset();
        if (aS && ! b.activeS) b.sS.reset();
        b.activeM = aM; b.activeS = aS;
    }
    if (approach(tiltNow, tiltTarget, false)) designTilt(tiltNow);
    const bool ta = tiltNow != 0.0f || tiltTarget != 0.0f;
    if (ta && ! tiltActive) { for (auto& s : tiltM) s.reset(); for (auto& s : tiltS) s.reset(); }
    tiltActive = ta;
    if (approach(subF, subFT, true)) designSub(subF);
    if (approach(monoF, monoFT, true)) designMonoBass(monoF);
    if (approach(clipThr, clipThrT, true)) clipper.setThreshold(clipThr);
}

void MasterEngine::publishMeters() {
    tele.outM.store((float) outMeter.momentaryLufs());
    tele.outS.store((float) outMeter.shortTermLufs());
    tele.outI.store((float) outMeter.integratedLufs());
    tele.outLra.store((float) outMeter.loudnessRange());
    tele.outTp.store(outMeter.truePeakMax());
    tele.outTpRecent.store(std::max(tele.outTpRecent.load(std::memory_order_relaxed), outMeter.takeBlockTruePeak()));
    tele.inM.store((float) inMeter.momentaryLufs());
    tele.inS.store((float) inMeter.shortTermLufs());
    tele.inI.store((float) inMeter.integratedLufs());
    tele.inTp.store(inMeter.truePeakMax());
    tele.outSeconds.store((float) outMeter.seconds());
    if (cN > 0) {
        const double d = std::sqrt(cLL * cRR);
        tele.corr.store(d > 1e-12 ? (float) (cLR / d) : 1.0f);
        tele.widthDb.store(eM > 1e-12 ? (float) (10.0 * std::log10(eS / eM + 1e-9)) : -60.0f);
    }
    cLR = cLL = cRR = eM = eS = 0; cN = 0;
    tele.clipDb.store(clipPkOut > 1e-6f && clipPkIn > clipPkOut ? 20.0f * std::log10(clipPkIn / clipPkOut) : 0.0f);
    clipPkIn = clipPkOut = 0;
    tele.limGr.store(limGrMax);
    limGrMax = 0;
    // the input played at the loudness of the master ("Comparer")
    const double os = outMeter.shortTermLufs(), is = inMeter.shortTermLufs();
    if (os > -60.0 && is > -60.0) {
        const float t = std::clamp((float) (os - is), -30.0f, 30.0f);
        matchDb += (t - matchDb) * 0.15f;
    }
    tele.matchDb.store(matchDb);
    history.push((float) outMeter.momentaryLufs(), (float) outMeter.shortTermLufs(), (float) inMeter.shortTermLufs());
}

void MasterEngine::process(float* l, float* r, int n, const EngineParams& p) {
    if (meterResetPending.exchange(false)) {
        inMeter.resetIntegrated(); outMeter.resetIntegrated();
        tele.outTpRecent.store(0);
        history.clear();
    }
    updateTargets(p);
    const float* lwT = lwTarget.data();
    const float monoWT = monoWTarget;
    if (snapPending) { snapPending = false; snapAll(); }
    const bool monoIn = (r == nullptr || r == l);
    const float k1 = 1.0f - std::exp(-1.0f / (0.015f * (float) sr));
    const float lsb = p.dither == kDither16 ? 1.0f / 32768.0f : p.dither == kDither24 ? 1.0f / 8388608.0f : 0.0f;
    const int inSz = (int) inDly[0].size(), dSz = (int) deltaDly[0].size(), cSz = (int) clipDry[0].size();
    const int clipLat = SoftClipper4x::latency();
    float glueMax = 0;
    float matchLin = dbToGain(matchDb);

    for (int i = 0; i < n; ++i) {
        if (subCounter == 0) smoothStep();
        if (++subCounter >= kSub) subCounter = 0;
        const float xl = l[i], xr = monoIn ? xl : r[i];
        inMeter.push(xl, xr, monoIn);
        inDly[0][(size_t) inPos] = xl; inDly[1][(size_t) inPos] = xr;
        const int ip = (inPos - latencySamples + inSz) % inSz;
        const float cl = inDly[0][(size_t) ip], cr = inDly[1][(size_t) ip];
        inPos = (inPos + 1) % inSz;

        inGain = ramp1(inGain, inGainT, k1);
        float m = 0.5f * (xl + xr) * inGain, s = 0.5f * (xl - xr) * inGain;

        // ---- CORRECTION (mid / side)
        eqWet = ramp1(eqWet, eqWetT, k1);
        subWet = ramp1(subWet, subWetT, k1);
        if (eqWet > 0.0f) {
            const float dm = m, ds = s;
            if (subWet > 0.0f) {
                const float hm = subM[1].process(subM[0].process(m, subC[0]), subC[1]);
                const float hs = subS[1].process(subS[0].process(s, subC[0]), subC[1]);
                m += subWet * (hm - m); s += subWet * (hs - s);
            }
            for (auto& b : bands) {
                if (b.activeM) m = b.sM.process(m, b.cM);
                if (b.activeS) s = b.sS.process(s, b.cS);
            }
            if (tiltActive)
                for (int t = 0; t < 5; ++t) { m = tiltM[(size_t) t].process(m, tiltC[(size_t) t]); s = tiltS[(size_t) t].process(s, tiltC[(size_t) t]); }
            if (eqWet < 1.0f) { m = dm + eqWet * (m - dm); s = ds + eqWet * (s - ds); }
        }

        // ---- DYNAMIQUE
        lowCtl.process(m, s);
        highCtl.process(m, s);
        glue.process(m, s);
        glueMax = std::max(glueMax, glue.gainReductionDb());

        // ---- STÉRÉO
        monoWet = ramp1(monoWet, monoWetT, k1);
        width = ramp1(width, widthT, k1);
        if (monoWet > 0.0f) {
            const float hs = monoS[1].process(monoS[0].process(s, monoC[0]), monoC[1]);
            s += monoWet * (hs - s);
        }
        s *= width;
        float L = m + s, R = m - s;

        // ---- CHALEUR
        colour.process(L, R);

        // ---- PUISSANCE
        drive = ramp1(drive, driveT, k1);
        L *= drive; R *= drive;
        deltaDly[0][(size_t) deltaPos] = L; deltaDly[1][(size_t) deltaPos] = R;
        const int dp = (deltaPos - outStageLatency + dSz) % dSz;
        const float dl = deltaDly[0][(size_t) dp], dr = deltaDly[1][(size_t) dp];
        deltaPos = (deltaPos + 1) % dSz;

        // ---- CLIPPER 4x (always running: switching it is seamless)
        clipPkIn = std::max(clipPkIn, std::max(std::fabs(L), std::fabs(R)));
        float qL = L, qR = R;
        clipper.process(qL, qR);
        clipDry[0][(size_t) clipDryPos] = L; clipDry[1][(size_t) clipDryPos] = R;
        const int cp = (clipDryPos - clipLat + cSz) % cSz;
        const float yl = clipDry[0][(size_t) cp], yr = clipDry[1][(size_t) cp];
        clipDryPos = (clipDryPos + 1) % cSz;
        clipWet = ramp1(clipWet, clipWetT, k1);
        L = yl + clipWet * (qL - yl);
        R = yr + clipWet * (qR - yr);
        clipPkOut = std::max(clipPkOut, std::max(std::fabs(L), std::fabs(R)));

        // ---- LIMITER (true peak)
        limiter.process(L, R);
        limGrMax = std::max(limGrMax, -20.0f * std::log10(std::max(limiter.currentGain(), 1.0e-6f)));
        outMeter.push(L, R, monoIn);
        cLR += (double) L * R; cLL += (double) L * L; cRR += (double) R * R;
        { const float mm = 0.5f * (L + R), ss = 0.5f * (L - R); eM += (double) mm * mm; eS += (double) ss * ss; }
        ++cN;

        // ---- DITHER (TPDF)
        float oL = L, oR = R;
        if (lsb > 0.0f) {
            auto uni = [this] { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (float) (rng >> 8) * (1.0f / 16777216.0f); };
            oL += (uni() - uni()) * lsb;
            oR += (uni() - uni()) * lsb;
        }

        // ---- ÉCOUTE
        for (int k = 0; k < kNumListen; ++k) lw[(size_t) k] = ramp1(lw[(size_t) k], lwT[k], k1);
        if (lw[0] < 1.0f) {
            matchLin = ramp1(matchLin, dbToGain(matchDb), k1 * 0.2f);
            const float aL = oL, aR = oR;
            oL = lw[0] * aL + lw[1] * cl * matchLin + lw[2] * (dl - L);
            oR = lw[0] * aR + lw[1] * cr * matchLin + lw[2] * (dr - R);
        }
        monoW = ramp1(monoW, monoWT, k1);
        if (monoW > 0.0f) {
            const float mo = 0.5f * (oL + oR);
            oL += monoW * (mo - oL); oR += monoW * (mo - oR);
        }
        l[i] = monoIn ? 0.5f * (oL + oR) : oL;
        if (! monoIn) r[i] = oR;

        if (outMeter.blocksDone() != lastOutBlocks) { lastOutBlocks = outMeter.blocksDone(); publishMeters(); }
    }
    // the editor takes these with exchange(0): keep the largest value until it reads them
    if (glueMax > tele.glueGr.load(std::memory_order_relaxed)) tele.glueGr.store(glueMax);
    tele.lowGr.store(lowCtl.gainReductionDb());
    tele.highGr.store(highCtl.gainReductionDb());
}

double MasterEngine::eqResponseDb(const EngineParams& p, double f, double rate, bool side) {
    if (! p.eqOn) return 0.0;
    std::complex<double> h(1.0, 0.0);
    if (p.subOn) {
        h *= svfResponse(makeSvf(SvfKind::HighPass, p.subFreq, 0.5411961, 0, rate), f, rate);
        h *= svfResponse(makeSvf(SvfKind::HighPass, p.subFreq, 1.3065630, 0, rate), f, rate);
    }
    const SvfKind kinds[4] = { SvfKind::LowShelf, SvfKind::Bell, SvfKind::Bell, SvfKind::HighShelf };
    const float gains[4] = { p.lowGain, p.lmGain, p.hmGain, p.airGain };
    const float freqs[4] = { p.lowFreq, p.lmFreq, p.hmFreq, p.airFreq };
    const float qs[4] = { kBandQShelfLow, p.lmQ, p.hmQ, kBandQShelfHigh };
    const int places[4] = { p.lowPlace, p.lmPlace, p.hmPlace, p.airPlace };
    for (int i = 0; i < 4; ++i) {
        const bool applies = side ? places[i] != kPlaceMid : places[i] != kPlaceSide;
        if (! applies || gains[i] == 0.0f) continue;
        h *= svfResponse(makeSvf(kinds[i], freqs[i], qs[i], gains[i], rate), f, rate);
    }
    if (p.tilt != 0.0f) {
        const float perOct = p.tilt / 10.0f;
        std::array<SvfCoeffs, 5> c;
        for (int i = 0; i < 5; ++i) c[(size_t) i] = makeSvf(SvfKind::OnePoleHighShelf, 40.0 * std::pow(4.0, i), 0.71, 2.0f * perOct, rate);
        std::complex<double> t(1.0, 0.0), ref(1.0, 0.0);
        for (const auto& cc : c) { t *= svfResponse(cc, f, rate); ref *= svfResponse(cc, 1000.0, rate); }
        h *= t / std::max(std::abs(ref), 1e-9);
    }
    return 20.0 * std::log10(std::max(std::abs(h), 1e-9));
}

} // namespace mbaawka::dsp
