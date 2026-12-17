// MBAAWKA — the plugin itself, end to end: Assistant Perfect (listen -> master built -> settings
// applied -> the master really reaches the platform loudness -> intensity -> undo), the reference
// song (decode, measure, listen at matched loudness), presets, A/B, state.
#include "../src/plugin/PluginProcessor.h"
#include "../src/core/Params.h"
#include <cstdio>
#include <random>

using namespace mbaawka;

static int failures = 0;
static void check(bool ok, const juce::String& what) {
    std::printf("  %s %s\n", ok ? "ok:  " : "FAIL:", what.toRawUTF8());
    if (! ok) ++failures;
    std::fflush(stdout);
}

// a song: kick, bass, chords, a voice, hats; quieter verse and louder chorus
struct Song {
    double sr; float gain;
    std::mt19937 rng { 5 };
    std::normal_distribution<float> nd { 0.0f, 1.0f };
    float hp = 0;
    void fill(juce::AudioBuffer<float>& b, int start) {
        const double pi2 = 2.0 * juce::MathConstants<double>::pi;
        for (int i = 0; i < b.getNumSamples(); ++i) {
            const double t = (start + i) / sr, beat = std::fmod(t, 0.6);
            const double sec = std::fmod(t, 16.0) < 8.0 ? 0.6 : 1.0;
            const double kick = 0.9 * std::exp(-beat * 16.0) * std::sin(pi2 * (48.0 + 80.0 * std::exp(-beat * 30.0)) * beat);
            const double bass = 0.33 * std::sin(pi2 * (std::fmod(t, 2.4) < 1.2 ? 55.0 : 73.4) * t);
            double voice = 0;
            for (int h = 1; h <= 10; ++h) voice += 0.12 * std::sin(pi2 * 330.0 * h * t * (1.0 + 0.003 * std::sin(pi2 * 5 * t))) / h;
            const float n = nd(rng);
            hp = 0.6f * hp + 0.4f * n;
            const double hat = 0.12 * std::exp(-std::fmod(t, 0.3) * 50.0) * (n - hp);
            const double chL = 0.08 * (std::sin(pi2 * 220.0 * t) + std::sin(pi2 * 277.2 * t));
            const double chR = 0.08 * (std::sin(pi2 * 220.4 * t + 0.5) + std::sin(pi2 * 277.6 * t + 1.0));
            const double m = sec * (kick + bass) + voice * sec + hat;
            b.setSample(0, i, gain * (float) (m + sec * chL));
            b.setSample(1, i, gain * (float) (m + sec * chR));
        }
    }
};

int main() {
    juce::ScopedJuceInitialiser_GUI init;
    std::printf("[processor test]\n");
    MbaawkaProcessor p;
    const double sr = 44100.0;
    const int block = 256;
    p.setRateAndBufferSizeDetails(sr, block);
    p.prepareToPlay(sr, block);
    auto val = [&](const juce::String& id) { return p.apvts.getRawParameterValue(id)->load(); };
    auto setPlain = [&](const juce::String& id, float v) { auto* q = p.apvts.getParameter(id); q->setValueNotifyingHost(q->convertTo0to1(v)); };
    check(p.getLatencySamples() == p.engine().latency() && p.getLatencySamples() > 0, "latency reported: " + juce::String(p.getLatencySamples()) + " samples");

    juce::AudioBuffer<float> buf(2, block);
    juce::MidiBuffer midi;
    Song song { sr, 0.12f };
    int pos = 0;
    auto play = [&](double seconds) {
        for (int k = 0; k < (int) (seconds * sr / block); ++k) {
            song.fill(buf, pos); pos += block;
            p.processBlock(buf, midi);
            if ((k & 31) == 0) juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
        }
    };

    // ---------------------------------------------------------------- Assistant: Spotify, Afro
    setPlain(params::kTarget, 0.0f);
    setPlain(params::kGenre, 0.0f);
    p.startAssistant();
    check(p.assistantState() == MbaawkaProcessor::AssistantState::Listening, "assistant starts listening");
    play(12.0);
    check(p.heardSeconds() > 11.0f, "it records what the song plays (" + juce::String(p.heardSeconds(), 1) + " s)");
    p.finishListeningNow();
    for (int i = 0; i < 2000 && p.assistantState() != MbaawkaProcessor::AssistantState::Done
                     && p.assistantState() != MbaawkaProcessor::AssistantState::NotEnough; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    check(p.assistantState() == MbaawkaProcessor::AssistantState::Done, "master built and applied after 12 s (Analyser maintenant)");
    const auto d = p.lastDiagnosis();
    std::printf("  mix %.1f LUFS -> %.1f LUFS, TP %.2f dBTP, drive +%.1f dB, %d findings\n", d.mix.lufs, d.resultLufs, d.resultTp,
                d.proposal.driveDb, (int) d.findings.size());
    check(std::abs(val(params::kDrive) - d.proposal.driveDb) < 0.11f && val(params::kDrive) > 3.0f, "Puissance set to " + juce::String(val(params::kDrive), 1) + " dB");
    check(std::abs(val(params::kCeiling) + 1.0f) < 0.01f, "ceiling -1 dBTP for Spotify");
    check(val(params::kColourOn) > 0.5f && val(params::kMonoBassOn) > 0.5f && val(params::kDynOn) > 0.5f, "glue, mono bass and warmth set up");
    // the master really is at the platform loudness when the song plays on
    p.resetMeters();
    play(30.0);
    const float outI = p.engine().tele.outI.load(), tp = 20.0f * std::log10(p.engine().tele.outTp.load());
    check(std::abs(outI + 14.0f) < 1.0f && tp <= -0.95f, "the song now plays at " + juce::String(outI, 1) + " LUFS (Spotify -14), true peak " + juce::String(tp, 2) + " dBTP");
    check(p.canUndoAssistant(), "the assistant can be undone");

    // intensity doses the tone moves
    const float air70 = val(params::kAirGain), tilt70 = val(params::kTilt), low70 = val(params::kLowGain);
    setPlain(params::kIntensity, 35.0f);
    for (int i = 0; i < 20; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
    const float air35 = val(params::kAirGain), tilt35 = val(params::kTilt), low35 = val(params::kLowGain);
    const bool any = std::abs(air70) > 0.2f || std::abs(tilt70) > 0.2f || std::abs(low70) > 0.2f;
    check(! any || (std::abs(air35 - 0.5f * air70) < 0.15f && std::abs(tilt35 - 0.5f * tilt70) < 0.15f && std::abs(low35 - 0.5f * low70) < 0.15f),
          "Intensité doses the corrections (air " + juce::String(air70, 1) + " -> " + juce::String(air35, 1) + ", tilt " + juce::String(tilt70, 1) + " -> " + juce::String(tilt35, 1) + ")");
    check(std::abs(val(params::kDrive) - d.proposal.driveDb) < 0.11f, "the power stays on target when the intensity moves");
    p.undoAssistant();
    check(std::abs(val(params::kDrive)) < 0.01f && ! p.canUndoAssistant(), "Annuler gives back the settings as they were");
    setPlain(params::kIntensity, 70.0f);

    // silence: waits; too short: no analysis
    p.startAssistant();
    for (int k = 0; k < (int) (3 * sr / block); ++k) { buf.clear(); p.processBlock(buf, midi); }
    check(p.assistantState() == MbaawkaProcessor::AssistantState::Listening && p.heardSeconds() < 0.01f, "silence: still waiting for the music");
    play(4.0);
    p.finishListeningNow();
    check(p.assistantState() == MbaawkaProcessor::AssistantState::Listening, "less than 10 s: keeps listening");
    p.cancelAssistant();

    // ---------------------------------------------------------------- reference song
    {
        const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("mbaawka_reference_test.wav");
        file.deleteFile();
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(new juce::FileOutputStream(file), 48000.0, 2, 24, {}, 0));
            Song ref { 48000.0, 0.45f };
            juce::AudioBuffer<float> b(2, 4800);
            for (int s = 0; s < 48000 * 20; s += 4800) { ref.fill(b, s); for (int c = 0; c < 2; ++c) for (int i = 0; i < 4800; ++i) b.setSample(c, i, juce::jlimit(-0.98f, 0.98f, b.getSample(c, i))); w->writeFromAudioSampleBuffer(b, 0, 4800); }
        }
        p.loadReference(file);
        for (int i = 0; i < 1000 && p.referenceState() == MbaawkaProcessor::RefState::Loading; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        const auto rp = p.referenceProfile();
        check(p.referenceState() == MbaawkaProcessor::RefState::Ready && rp.valid, "reference WAV loaded and measured: " + p.referenceName()
              + " " + juce::String(rp.lufs, 1) + " LUFS, PLR " + juce::String(rp.plr, 1));
        // listen to it at the loudness of the master
        setPlain(params::kDrive, 6.0f);
        p.resetMeters();
        play(12.0);
        p.refListen = true;
        double e = 0; int cnt = 0;
        dsp::LoudnessMeter lm; lm.prepare(sr);
        for (int k = 0; k < (int) (12 * sr / block); ++k) {
            song.fill(buf, pos); pos += block;
            p.processBlock(buf, midi);
            if (k > (int) (2 * sr / block)) for (int i = 0; i < block; ++i) lm.push(buf.getSample(0, i), buf.getSample(1, i));
            juce::ignoreUnused(e, cnt);
        }
        const float master = p.engine().tele.outI.load();
        check(std::abs((float) lm.integratedLufs() - master) < 1.5f, "Référence plays at the master's loudness (" + juce::String(lm.integratedLufs(), 1)
              + " vs master " + juce::String(master, 1) + " LUFS)");
        p.refListen = false;
        // the assistant aims at the reference
        setPlain(params::kTarget, (float) (int) assist::Target::Reference);
        setPlain(params::kDrive, 0.0f);
        p.startAssistant();
        play(15.0);
        p.finishListeningNow();
        for (int i = 0; i < 2000 && p.assistantState() == MbaawkaProcessor::AssistantState::Analysing; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        const auto d2 = p.lastDiagnosis();
        check(p.assistantState() == MbaawkaProcessor::AssistantState::Done && std::abs(d2.resultLufs - juce::jlimit(-20.0f, -7.0f, rp.lufs)) < 0.5f,
              "target = reference: master at " + juce::String(d2.resultLufs, 1) + " LUFS (reference " + juce::String(rp.lufs, 1) + ")");
        // the reference is remembered with the project
        juce::MemoryBlock mb;
        p.getStateInformation(mb);
        MbaawkaProcessor q;
        q.setStateInformation(mb.getData(), (int) mb.getSize());
        for (int i = 0; i < 1000 && q.referenceState() == MbaawkaProcessor::RefState::Loading; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        check(q.referenceState() == MbaawkaProcessor::RefState::Ready && q.referenceName() == file.getFileName(), "the reference reloads with the project");
        file.deleteFile();
    }

    // ---------------------------------------------------------------- presets and A/B
    p.setCurrentProgram(3);
    check(std::abs(val(params::kLowFreq) - 60.0f) < 0.5f && (int) val(params::kGenre) == 2, "preset « Rap / Trap — basses profondes »");
    p.selectSlot(1);
    p.setCurrentProgram(0);
    p.selectSlot(0);
    check(std::abs(val(params::kLowFreq) - 60.0f) < 0.5f, "A keeps its settings while B is changed");
    p.selectSlot(1);
    check(std::abs(val(params::kLowFreq) - 90.0f) < 0.5f, "B comes back as it was left");

    juce::MemoryBlock mb;
    p.getStateInformation(mb);
    MbaawkaProcessor q;
    q.setStateInformation(mb.getData(), (int) mb.getSize());
    check(std::abs(q.apvts.getRawParameterValue(params::kLowFreq)->load() - 90.0f) < 0.5f, "state reloads in a new instance");
    check(q.listenMode.load() == dsp::kListenMaster && ! q.refListen.load() && ! q.monoListen.load(), "a project always opens listening to the master");

    std::printf(failures == 0 ? "PROCESSOR TEST PASSED\n" : "PROCESSOR TEST FAILED (%d)\n", failures);
    return failures == 0 ? 0 : 1;
}
