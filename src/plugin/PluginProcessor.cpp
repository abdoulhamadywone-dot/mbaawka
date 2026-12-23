#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "../core/Presets.h"
#include "../core/Journal.h"
#include "../core/HostSafe.h"

using namespace mbaawka;

namespace {
int nearestIndex(const float* table, int n, float v) {
    int best = 0;
    for (int i = 1; i < n; ++i) if (std::abs(table[i] - v) < std::abs(table[best] - v)) best = i;
    return best;
}
} // namespace

MbaawkaProcessor::MbaawkaProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "MBAAWKA", params::createLayout()) {
    journal::start();
    journal::note("plugin created");
    apvts.addParameterListener(params::kIntensity, this);
}

MbaawkaProcessor::~MbaawkaProcessor() {
    journal::note("plugin removed");
    apvts.removeParameterListener(params::kIntensity, this);
    cancelPendingUpdate();
    pool.removeAllJobs(true, 8000);
}

bool MbaawkaProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    if (out != mono && out != stereo) return false;
    if (in != mono && in != stereo) return false;
    return in.size() <= out.size();
}

void MbaawkaProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    prepared.store(false);
    if (! (sampleRate >= 8000.0 && sampleRate <= 768000.0)) sampleRate = 44100.0;   // a host may announce 0 before the real rate
    samplesPerBlock = juce::jlimit(1, 65536, samplesPerBlock);
    sampleRateNow = sampleRate;
    eng.prepare(sampleRate, samplesPerBlock);
    setLatencySamples(eng.latency());
    const size_t chunk = (size_t) juce::jmax(512, samplesPerBlock);
    scratchPre.assign(chunk, 0.0f);
    scratchPost.assign(chunk, 0.0f);
    scratchScope.assign(chunk * 2, 0.0f);
    refL.assign(chunk, 0.0f);
    refR.assign(chunk, 0.0f);
    refInL.assign(chunk * 9 + 64, 0.0f);
    refInR.assign(chunk * 9 + 64, 0.0f);
    for (auto& i : refInterp) i.reset();
    lastHostTime = -1.0;
    prepared.store(true);
    journal::note("prepared: %.0f Hz, %d samples, latency %d, in %d ch, out %d ch", sampleRate, samplesPerBlock, eng.latency(),
                  getTotalNumInputChannels(), getTotalNumOutputChannels());
}

dsp::EngineParams MbaawkaProcessor::currentParams() const {
    auto r = [this](const juce::String& id) { return apvts.getRawParameterValue(id)->load(); };
    auto on = [&](const juce::String& id) { return r(id) > 0.5f; };
    auto ix = [&](const juce::String& id) { return (int) std::lround(r(id)); };
    dsp::EngineParams p;
    p.inputDb = r(params::kInput);
    p.eqOn = on(params::kEqOn);
    p.subOn = on(params::kSubOn); p.subFreq = r(params::kSubFreq);
    p.lowGain = r(params::kLowGain); p.lowFreq = r(params::kLowFreq); p.lowPlace = ix(params::kLowPlace);
    p.lmGain = r(params::kLmGain); p.lmFreq = r(params::kLmFreq); p.lmQ = r(params::kLmQ); p.lmPlace = ix(params::kLmPlace);
    p.hmGain = r(params::kHmGain); p.hmFreq = r(params::kHmFreq); p.hmQ = r(params::kHmQ); p.hmPlace = ix(params::kHmPlace);
    p.airGain = r(params::kAirGain); p.airFreq = r(params::kAirFreq); p.airPlace = ix(params::kAirPlace);
    p.tilt = r(params::kTilt);
    p.dynOn = on(params::kDynOn);
    p.glueOn = on(params::kGlueOn);
    p.glueThr = r(params::kGlueThr);
    p.glueRatio = dsp::kGlueRatios[juce::jlimit(0, dsp::kNumGlueRatios - 1, ix(params::kGlueRatio))];
    p.glueAttack = dsp::kGlueAttacks[juce::jlimit(0, dsp::kNumGlueAttacks - 1, ix(params::kGlueAttack))];
    p.glueRelease = dsp::kGlueReleases[juce::jlimit(0, dsp::kNumGlueReleases - 1, ix(params::kGlueRelease))];
    p.glueMakeup = r(params::kGlueMakeup);
    p.glueMix = r(params::kGlueMix) * 0.01f;
    p.glueSc = dsp::kScFreqs[juce::jlimit(0, dsp::kNumScFreqs - 1, ix(params::kGlueSc))];
    p.lowCtlOn = on(params::kLowCtlOn); p.lowCtlFreq = r(params::kLowCtlFreq); p.lowCtlThr = r(params::kLowCtlThr);
    p.highCtlOn = on(params::kHighCtlOn); p.highCtlFreq = r(params::kHighCtlFreq); p.highCtlThr = r(params::kHighCtlThr);
    p.stereoOn = on(params::kStereoOn); p.width = r(params::kWidth) * 0.01f;
    p.monoBassOn = on(params::kMonoBassOn); p.monoBassFreq = r(params::kMonoBassFreq);
    p.colourOn = on(params::kColourOn); p.colour = r(params::kColour) * 0.01f; p.colourChar = ix(params::kColourChar);
    p.driveDb = r(params::kDrive);
    p.clipOn = on(params::kClipOn); p.clip = r(params::kClip) * 0.01f;
    p.ceilingDb = r(params::kCeiling);
    p.limChar = ix(params::kLimChar);
    p.limRelease = r(params::kLimRelease) < 1.0f ? 0.0f : r(params::kLimRelease);
    p.dither = ix(params::kDither);
    p.listen = listenMode.load();
    p.mono = monoListen.load();
    return p;
}

void MbaawkaProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int inCh = getTotalNumInputChannels(), outCh = getTotalNumOutputChannels();
    if (n <= 0 || outCh <= 0) return;
    if (inCh == 0) { buffer.clear(); return; }
    if (scratchPre.empty() || ! prepared.load()) return;   // the host has not prepared the plugin yet: let the audio through
    if (! firstBlockNoted.exchange(true)) journal::note("first audio block: %d samples, %d/%d channels", n, inCh, outCh);
    const auto p = currentParams();
    juce::Optional<juce::AudioPlayHead::PositionInfo> pos;
    if (auto* ph = getPlayHead()) pos = ph->getPosition();
    const int chunk = (int) scratchPre.size();
    float inPk = 0, outPk = 0;
    const bool listening = assistState.load() == AssistantState::Listening;
    const bool stereo = inCh > 1 && outCh > 1;
    const bool wantRef = refListen.load() && refState.load() == RefState::Ready;

    for (int off = 0; off < n; off += chunk) {
        const int len = juce::jmin(chunk, n - off);
        float* c0 = buffer.getWritePointer(0, off);
        float* c1 = stereo ? buffer.getWritePointer(1, off) : c0;
        for (int i = 0; i < len; ++i) {
            scratchPre[(size_t) i] = 0.5f * (c0[i] + c1[i]);
            inPk = juce::jmax(inPk, std::abs(c0[i]), std::abs(c1[i]));
        }
        if (listening && ! capL.empty()) {
            // record what the song plays (digital silence is skipped: the transport may start late)
            float pk = 0;
            for (int i = 0; i < len; ++i) pk = juce::jmax(pk, std::abs(c0[i]), std::abs(c1[i]));
            if (pk > 1.0e-5f) {
                int w = captureWrite.load();
                const int target = juce::jmin(captureTarget.load(), (int) capL.size());
                const int take = juce::jmin(len, target - w);
                if (take > 0) {
                    std::copy(c0, c0 + take, capL.data() + w);
                    std::copy(c1, c1 + take, capR.data() + w);
                    w += take;
                    captureWrite.store(w);
                }
                if (w >= target) { assistState.store(AssistantState::Analysing); triggerAsyncUpdate(); }
            }
        }
        preRing.push(scratchPre.data(), len);

        eng.process(c0, c1, len, p);

        for (int i = 0; i < len; ++i) {
            scratchPost[(size_t) i] = 0.5f * (c0[i] + c1[i]);
            scratchScope[(size_t) (2 * i)] = c0[i];
            scratchScope[(size_t) (2 * i + 1)] = c1[i];
        }
        postRing.push(scratchPost.data(), len);
        scopeRing.push(scratchScope.data(), 2 * len);

        // the reference song, at the loudness of the master
        if (wantRef || refW > 0.0f) {
            renderReference(refL.data(), refR.data(), len, pos.hasValue() ? &(*pos) : nullptr);
            const float k = 1.0f - std::exp(-1.0f / (0.02f * (float) sampleRateNow.load()));
            const float t = wantRef ? 1.0f : 0.0f;
            const bool mono = monoListen.load();
            for (int i = 0; i < len; ++i) {
                refW += (t - refW) * k;
                if (std::abs(refW - t) < 1.0e-5f) refW = t;
                float rl = refL[(size_t) i], rr = refR[(size_t) i];
                if (mono) rl = rr = 0.5f * (rl + rr);
                c0[i] += refW * (rl - c0[i]);
                if (stereo) c1[i] += refW * (rr - c1[i]);
            }
        }
        for (int i = 0; i < len; ++i) outPk = juce::jmax(outPk, std::abs(c0[i]), std::abs(c1[i]));
    }
    if (! stereo) for (int c = 1; c < outCh; ++c) buffer.copyFrom(c, 0, buffer, 0, 0, n);
    for (int c = juce::jmax(2, inCh); c < outCh; ++c) buffer.clear(c, 0, n);
    inPeak.store(juce::jmax(inPeak.load(std::memory_order_relaxed), inPk), std::memory_order_relaxed);
    outPeak.store(juce::jmax(outPeak.load(std::memory_order_relaxed), outPk), std::memory_order_relaxed);
}

// ---------------------------------------------------------------- reference playback
void MbaawkaProcessor::renderReference(float* l, float* r, int n, const juce::AudioPlayHead::PositionInfo* pos) {
    const juce::SpinLock::ScopedTryLockType lock(refLock);
    if (! lock.isLocked() || ref == nullptr || ref->length() < 16) {
        std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f);
        return;
    }
    const auto& R = *ref;
    const double host = sampleRateNow.load(), ratio = R.rate / host;
    const int len = R.length();
    const double lenSec = len / R.rate;
    // follow the Cubase cursor: when the song jumps, the reference jumps to the same time
    if (pos != nullptr && pos->getIsPlaying()) {
        if (auto t = pos->getTimeInSeconds()) {
            const double want = std::fmod(std::max(0.0, *t), lenSec);
            const double have = refPos / R.rate;
            if (std::abs(want - have) > 0.25 && std::abs(*t - lastHostTime) > 0.05) {
                refPos = want * R.rate;
                for (auto& i : refInterp) i.reset();
            }
            lastHostTime = *t + n / host;
        }
    }
    // loudness matched to the master (integrated once there is enough, else short-term)
    const auto& t = eng.tele;
    float master = t.outSeconds.load() > 10.0f && t.outI.load() > -70.0f ? t.outI.load() : t.outS.load();
    float gDb = master > -70.0f && R.profile.lufs > -70.0f ? juce::jlimit(-24.0f, 24.0f, master - R.profile.lufs) : 0.0f;
    const float prev = refGainDb.load();
    gDb = prev + (gDb - prev) * 0.05f;
    refGainDb.store(gDb);
    const float g = juce::Decibels::decibelsToGain(gDb) * R.scale;
    int done = 0;
    const int cap = (int) refInL.size() - 16;
    while (done < n) {
        const int outN = juce::jmin(n - done, juce::jmax(1, (int) ((cap - 8) / ratio)));
        const int needIn = (int) std::ceil(outN * ratio) + 8;
        int p0 = (int) refPos % len;
        for (int i = 0; i < needIn; ++i) {
            const int k = (p0 + i) % len;
            refInL[(size_t) i] = (float) R.l[(size_t) k] * g;
            refInR[(size_t) i] = (float) R.r[(size_t) k] * g;
        }
        const int used = refInterp[0].process(ratio, refInL.data(), l + done, outN);
        refInterp[1].process(ratio, refInR.data(), r + done, outN);
        refPos = std::fmod(refPos + used, (double) len);
        done += outN;
    }
}

juce::String MbaawkaProcessor::supportedReferenceFormats() { return "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg"; }

void MbaawkaProcessor::loadReference(const juce::File& f) {
    refState = RefState::Loading;
    ++referenceSerial;
    pool.addJob([this, f] {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rd(fm.createReaderFor(f));
        auto data = std::make_shared<ReferenceData>();
        bool ok = rd != nullptr && rd->lengthInSamples > (juce::int64) (rd->sampleRate * 3.0) && rd->sampleRate > 8000.0;
        if (ok) {
            const juce::int64 maxLen = (juce::int64) (rd->sampleRate * 360.0);   // the first 6 minutes
            const int total = (int) juce::jmin(rd->lengthInSamples, maxLen);
            data->rate = rd->sampleRate;
            data->name = f.getFileName();
            data->path = f.getFullPathName();
            try {
                data->l.resize((size_t) total);
                data->r.resize((size_t) total);
            } catch (...) { ok = false; }
            if (ok) {
                // decode in pieces; full loudness of the whole file, spectrum of its loudest 90 s
                const int piece = 1 << 16;
                juce::AudioBuffer<float> buf((int) juce::jmax(2u, rd->numChannels), piece);
                dsp::LoudnessMeter lm;
                lm.prepare(rd->sampleRate);
                float peak = 0;
                std::vector<float> fl, fr;
                for (int pos = 0; pos < total; pos += piece) {
                    const int len = juce::jmin(piece, total - pos);
                    rd->read(&buf, 0, len, pos, true, true);
                    const float* a = buf.getReadPointer(0);
                    const float* b = rd->numChannels > 1 ? buf.getReadPointer(1) : a;
                    for (int i = 0; i < len; ++i) {
                        lm.push(a[i], b[i]);
                        peak = juce::jmax(peak, std::abs(a[i]), std::abs(b[i]));
                    }
                }
                data->scale = juce::jmax(1.0f, peak) / 32767.0f;
                const float toInt = 32767.0f / juce::jmax(1.0f, peak);
                // second pass: 16-bit copy for listening, and the loudest part for the spectrum
                std::vector<float> e((size_t) (total / (int) rd->sampleRate + 1), 0.0f);
                for (int pos = 0; pos < total; pos += piece) {
                    const int len = juce::jmin(piece, total - pos);
                    rd->read(&buf, 0, len, pos, true, true);
                    const float* a = buf.getReadPointer(0);
                    const float* b = rd->numChannels > 1 ? buf.getReadPointer(1) : a;
                    for (int i = 0; i < len; ++i) {
                        data->l[(size_t) (pos + i)] = (juce::int16) juce::jlimit(-32767.0f, 32767.0f, a[i] * toInt);
                        data->r[(size_t) (pos + i)] = (juce::int16) juce::jlimit(-32767.0f, 32767.0f, b[i] * toInt);
                        const float m = 0.5f * (a[i] + b[i]);
                        e[(size_t) ((pos + i) / (int) rd->sampleRate)] += m * m;
                    }
                }
                const int secs = (int) e.size(), span = juce::jmin(90, secs);
                double best = -1, run = 0; int start = 0;
                for (int i = 0; i < secs; ++i) {
                    run += e[(size_t) i];
                    if (i >= span) run -= e[(size_t) (i - span)];
                    if (i >= span - 1 && run > best) { best = run; start = i - span + 1; }
                }
                const int s0 = start * (int) rd->sampleRate, s1 = juce::jmin(total, s0 + span * (int) rd->sampleRate);
                fl.resize((size_t) (s1 - s0)); fr.resize((size_t) (s1 - s0));
                for (int i = s0; i < s1; ++i) {
                    fl[(size_t) (i - s0)] = data->l[(size_t) i] * data->scale;
                    fr[(size_t) (i - s0)] = data->r[(size_t) i] * data->scale;
                }
                data->profile = assist::measure(fl.data(), fr.data(), (int) fl.size(), rd->sampleRate);
                data->profile.lufs = (float) lm.integratedLufs();
                data->profile.lra = (float) lm.loudnessRange();
                data->profile.tp = 20.0f * std::log10(juce::jmax(lm.truePeakMax(), 1e-9f));
                data->profile.plr = data->profile.tp - data->profile.lufs;
                data->profile.seconds = (float) (total / rd->sampleRate);
                ok = data->profile.valid && data->profile.lufs > -60.0f;
            }
        }
        std::shared_ptr<ReferenceData> old;
        {
            const juce::SpinLock::ScopedLockType lock(refLock);
            if (ok) { old = ref; ref = data; refPos = 0.0; for (auto& i : refInterp) i.reset(); }
        }
        refState = ok ? RefState::Ready : RefState::Failed;
        if (! ok) pendingRefPath = f.getFullPathName();
        ++referenceSerial;
        old.reset();   // freed here, never on the audio thread
    });
}

void MbaawkaProcessor::clearReference() {
    refListen = false;
    std::shared_ptr<ReferenceData> old;
    {
        const juce::SpinLock::ScopedLockType lock(refLock);
        old = ref;
        ref.reset();
    }
    refState = RefState::None;
    ++referenceSerial;
}

juce::String MbaawkaProcessor::referenceName() const {
    const juce::SpinLock::ScopedLockType lock(refLock);
    return ref != nullptr ? ref->name : juce::String();
}
juce::String MbaawkaProcessor::referencePath() const {
    const juce::SpinLock::ScopedLockType lock(refLock);
    return ref != nullptr ? ref->path : pendingRefPath;
}
assist::Profile MbaawkaProcessor::referenceProfile() const {
    const juce::SpinLock::ScopedLockType lock(refLock);
    return ref != nullptr ? ref->profile : assist::Profile();
}

// ---------------------------------------------------------------- Assistant Perfect
void MbaawkaProcessor::startAssistant() {
    if (analysisRunning.load()) return;
    const size_t want = (size_t) (kListenSeconds * sampleRateNow.load()) + 16;
    try {
        if (capL.size() != want) { capL.assign(want, 0.0f); capR.assign(want, 0.0f); }
    } catch (...) {
        capL.clear(); capR.clear();
        return;
    }
    captureWrite = 0;
    captureTarget = (int) (kListenSeconds * sampleRateNow.load());
    analysisProg = 0.0f;
    assistState = AssistantState::Listening;
}

void MbaawkaProcessor::finishListeningNow() {
    if (assistState.load() == AssistantState::Listening && heardSeconds() >= kMinSeconds) {
        assistState = AssistantState::Analysing;
        triggerAsyncUpdate();
    }
}

void MbaawkaProcessor::cancelAssistant() {
    if (assistState.load() == AssistantState::Listening) assistState = AssistantState::Idle;
}

float MbaawkaProcessor::heardSeconds() const { return (float) (captureWrite.load() / sampleRateNow.load()); }

void MbaawkaProcessor::runAnalysis() {
    const int n = juce::jmin(captureWrite.load(), (int) capL.size());
    const auto genre = (assist::Genre) juce::jlimit(0, (int) assist::Genre::kCount - 1,
                                                    (int) std::lround(apvts.getRawParameterValue(params::kGenre)->load()));
    const auto target = (assist::Target) juce::jlimit(0, (int) assist::Target::kCount - 1,
                                                      (int) std::lround(apvts.getRawParameterValue(params::kTarget)->load()));
    const auto refProfile = referenceProfile();
    auto cur = currentParams();
    auto d = assist::analyse(capL.data(), capR.data(), n, sampleRateNow.load(), genre, target,
                             refProfile.valid ? &refProfile : nullptr, cur, [this](float v) { analysisProg = v; });
    { std::lock_guard<std::mutex> l(diagLock); diagnosis = d; }
    if (d.notEnough || ! d.valid) assistState = AssistantState::NotEnough;
    else pendingApply = true;
    triggerAsyncUpdate();
}

void MbaawkaProcessor::handleAsyncUpdate() {
    if (assistState.load() == AssistantState::Analysing && ! pendingApply.load()) {
        if (! analysisRunning.exchange(true)) pool.addJob([this] { runAnalysis(); analysisRunning = false; });
    }
    if (pendingApply.exchange(false)) {
        undoState = apvts.copyState();
        assist::Diagnosis d;
        { std::lock_guard<std::mutex> l(diagLock); d = diagnosis; }
        applyDiagnosis(d, apvts.getRawParameterValue(params::kIntensity)->load());
        diagApplied = true;
        assistState = AssistantState::Done;
        ++diagnosisSerial;
    }
    if (pendingReapply.exchange(false) && diagApplied.load()) {
        assist::Diagnosis d;
        { std::lock_guard<std::mutex> l(diagLock); d = diagnosis; }
        applyDiagnosis(d, apvts.getRawParameterValue(params::kIntensity)->load());
    }
}

void MbaawkaProcessor::parameterChanged(const juce::String& id, float) {
    if (id == params::kIntensity && diagApplied.load() && ! applyingDiagnosis) {
        pendingReapply = true;
        triggerAsyncUpdate();
    }
}

void MbaawkaProcessor::applyDiagnosis(const assist::Diagnosis& d, float intensity) {
    applyingDiagnosis = true;
    const float s = juce::jlimit(0.0f, 1.5f, intensity / 70.0f);
    auto set = [&](const juce::String& id, float v) {
        if (auto* p = apvts.getParameter(id)) {
            const float nv = p->convertTo0to1(v);
            if (std::abs(p->getValue() - nv) < 1e-6f) return;
            p->beginChangeGesture();
            p->setValueNotifyingHost(nv);
            p->endChangeGesture();
        }
    };
    const auto& P = d.proposal;
    set(params::kInput, 0.0f);
    set(params::kEqOn, 1.0f);
    set(params::kSubOn, P.subOn ? 1.0f : 0.0f); set(params::kSubFreq, P.subFreq);
    set(params::kLowGain, P.lowGain * s); set(params::kLowFreq, P.lowFreq); set(params::kLowPlace, (float) P.lowPlace);
    set(params::kLmGain, P.lmGain * s); set(params::kLmFreq, P.lmFreq); set(params::kLmQ, P.lmQ); set(params::kLmPlace, (float) P.lmPlace);
    set(params::kHmGain, P.hmGain * s); set(params::kHmFreq, P.hmFreq); set(params::kHmQ, P.hmQ); set(params::kHmPlace, (float) P.hmPlace);
    set(params::kAirGain, P.airGain * s); set(params::kAirFreq, P.airFreq); set(params::kAirPlace, (float) P.airPlace);
    set(params::kTilt, P.tilt * s);
    set(params::kDynOn, 1.0f);
    set(params::kGlueOn, P.glueOn ? 1.0f : 0.0f);
    set(params::kGlueThr, P.glueThr);
    set(params::kGlueRatio, (float) nearestIndex(dsp::kGlueRatios, dsp::kNumGlueRatios, P.glueRatio));
    set(params::kGlueAttack, (float) nearestIndex(dsp::kGlueAttacks, dsp::kNumGlueAttacks, P.glueAttack));
    set(params::kGlueRelease, (float) nearestIndex(dsp::kGlueReleases, dsp::kNumGlueReleases, P.glueRelease));
    set(params::kGlueMakeup, P.glueMakeup);
    set(params::kGlueMix, P.glueMix * 100.0f);
    set(params::kGlueSc, (float) nearestIndex(dsp::kScFreqs, dsp::kNumScFreqs, P.glueSc));
    set(params::kLowCtlOn, P.lowCtlOn ? 1.0f : 0.0f); set(params::kLowCtlFreq, P.lowCtlFreq); set(params::kLowCtlThr, P.lowCtlThr);
    set(params::kHighCtlOn, P.highCtlOn ? 1.0f : 0.0f); set(params::kHighCtlFreq, P.highCtlFreq); set(params::kHighCtlThr, P.highCtlThr);
    set(params::kStereoOn, 1.0f);
    set(params::kWidth, (1.0f + (P.width - 1.0f) * s) * 100.0f);
    set(params::kMonoBassOn, P.monoBassOn ? 1.0f : 0.0f); set(params::kMonoBassFreq, P.monoBassFreq);
    set(params::kColourOn, P.colourOn && s > 0.01f ? 1.0f : 0.0f);
    set(params::kColour, juce::jlimit(0.0f, 100.0f, P.colour * s * 100.0f));
    set(params::kColourChar, (float) P.colourChar);
    set(params::kDrive, P.driveDb);
    set(params::kClipOn, P.clipOn ? 1.0f : 0.0f); set(params::kClip, P.clip * 100.0f);
    set(params::kCeiling, P.ceilingDb);
    set(params::kLimChar, (float) P.limChar);
    set(params::kLimRelease, 0.0f);
    applyingDiagnosis = false;
}

void MbaawkaProcessor::undoAssistant() {
    if (! undoState.isValid()) return;
    const auto ui = juce::ValueTree(undoState);
    applyingDiagnosis = true;
    for (auto* p : getParameters()) {
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*>(p)) {
            const auto id = rp->getParameterID();
            if (id == params::kIntensity || id == params::kGenre || id == params::kTarget) continue;
            const auto child = ui.getChildWithProperty("id", id);
            if (child.isValid()) {
                rp->beginChangeGesture();
                rp->setValueNotifyingHost(rp->convertTo0to1((float) child.getProperty("value")));
                rp->endChangeGesture();
            }
        }
    }
    applyingDiagnosis = false;
    undoState = {};
    diagApplied = false;
    assistState = AssistantState::Idle;
    ++diagnosisSerial;
}

// ---------------------------------------------------------------- A / B
void MbaawkaProcessor::selectSlot(int slot) {
    slot = juce::jlimit(0, 1, slot);
    if (slot == activeSlot) return;
    slots[(size_t) activeSlot] = apvts.copyState();
    activeSlot = slot;
    if (slots[(size_t) slot].isValid()) {
        const auto t = slots[(size_t) slot];
        for (auto* p : getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*>(p)) {
                const auto child = t.getChildWithProperty("id", rp->getParameterID());
                if (child.isValid()) rp->setValueNotifyingHost(rp->convertTo0to1((float) child.getProperty("value")));
            }
    }
}

void MbaawkaProcessor::copyToOtherSlot() { slots[(size_t) (1 - activeSlot)] = apvts.copyState(); }

// ---------------------------------------------------------------- programs & state
int MbaawkaProcessor::getNumPrograms() { return presets::kCount; }

void MbaawkaProcessor::setCurrentProgram(int index) {
    index = juce::jlimit(0, presets::kCount - 1, index);
    currentProgram = index;
    presets::apply(apvts, index);
}

const juce::String MbaawkaProcessor::getProgramName(int index) {
    return juce::String::fromUTF8(presets::all()[(size_t) juce::jlimit(0, presets::kCount - 1, index)].nameFr);
}

void MbaawkaProcessor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = apvts.copyState();
    state.setProperty("uiScale", uiScale, nullptr);
    state.setProperty("displayMode", displayMode, nullptr);
    state.setProperty("analyserMode", analyserMode, nullptr);
    state.setProperty("program", currentProgram, nullptr);
    state.setProperty("reference", referencePath(), nullptr);
    state.setProperty("version", JucePlugin_VersionString, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary(*xml, destData);
}

void MbaawkaProcessor::setStateInformation(const void* data, int sizeInBytes) {
    journal::note("project data received: %d bytes", sizeInBytes);
    if (auto xml = getXmlFromBinary(data, sizeInBytes)) {
        auto tree = juce::ValueTree::fromXml(*xml);
        if (! tree.hasType(apvts.state.getType())) return;
        // a project may come from another version or be damaged: every value is kept in range
        const double sc = (double) tree.getProperty("uiScale", uiScale);
        uiScale = std::isfinite(sc) ? juce::jlimit(0.6f, 1.4f, (float) sc) : 0.85f;
        displayMode = juce::jlimit(0, 2, (int) tree.getProperty("displayMode", displayMode));
        analyserMode = juce::jlimit(0, 2, (int) tree.getProperty("analyserMode", analyserMode));
        currentProgram = juce::jlimit(0, juce::jmax(0, getNumPrograms() - 1), (int) tree.getProperty("program", currentProgram));
        const juce::String refPath = tree.getProperty("reference", {}).toString();
        apvts.replaceState(tree);
        if (refPath.isNotEmpty() && refPath != referencePath()) {
            const juce::File f(refPath);
            if (f.existsAsFile()) loadReference(f);
            else { pendingRefPath = refPath; refState = RefState::Failed; ++referenceSerial; }
        }
    }
}

juce::AudioProcessorEditor* MbaawkaProcessor::createEditor() {
    journal::note("window: opening");
    return new MbaawkaEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    dm::keepModuleLoaded();         // see HostSafe.h
    return new MbaawkaProcessor();
}
