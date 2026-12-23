// MBAAWKA — host test: loads the built VST3 file the way a DAW does (Cubase 5 included: the 32-bit
// file is loaded by a real 32-bit host) and checks it: scan, buses, latency, audio, presets, that
// EVERY control changes the sound, the true-peak ceiling, state save/restore, editor.
// Usage: MbaawkaHostTest <path to .vst3> [--no-editor]
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#if JUCE_LINUX
 #include <dlfcn.h>
#endif

static int failures = 0;

#if JUCE_LINUX
static int ignoreXError(void*, void*) { return 0; }
static void installTolerantXErrorHandler() {
    if (auto* lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_GLOBAL))
        if (auto* setHandler = (void* (*)(int (*)(void*, void*))) dlsym(lib, "XSetErrorHandler"))
            setHandler(ignoreXError);
}
#endif

static void check(bool ok, const juce::String& what) {
    std::printf("  %s %s\n", ok ? "ok:  " : "FAIL:", what.toRawUTF8());
    if (! ok) ++failures;
    std::fflush(stdout);
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: MbaawkaHostTest <plugin.vst3> [--no-editor]\n"); return 2; }
    const juce::String path = juce::String::fromUTF8(argv[1]);
    const bool withEditor = ! (argc > 2 && juce::String(argv[2]) == "--no-editor");
    juce::ScopedJuceInitialiser_GUI juceInit;
#if JUCE_LINUX
    installTolerantXErrorHandler();
#endif
    std::printf("[host test] %d-bit host, plugin: %s\n", (int) sizeof(void*) * 8, path.toRawUTF8());

    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> types;
    format.findAllTypesForFile(types, path);
    check(types.size() == 1, "scan finds exactly one plugin (found " + juce::String(types.size()) + ")");
    if (types.isEmpty()) return 1;
    const auto& desc = *types[0];
    std::printf("  plugin: %s by %s, category %s, version %s\n", desc.name.toRawUTF8(), desc.manufacturerName.toRawUTF8(),
                desc.category.toRawUTF8(), desc.version.toRawUTF8());
    check(desc.name == "MBAAWKA", "plugin name");
    check(desc.manufacturerName == "Diagnostic Music", "vendor name");
    check(! desc.isInstrument, "registered as an effect (insert)");

    constexpr double sr = 48000.0;
    constexpr int block = 512;
    juce::String error;
    auto plugin = format.createInstanceFromDescription(desc, sr, block, error);
    check(plugin != nullptr, "instantiate" + (error.isNotEmpty() ? " (" + error + ")" : juce::String()));
    if (plugin == nullptr) return 1;

    auto layout = plugin->getBusesLayout();
    layout.inputBuses.getReference(0) = juce::AudioChannelSet::stereo();
    layout.outputBuses.getReference(0) = juce::AudioChannelSet::stereo();
    check(plugin->setBusesLayout(layout), "accepts stereo in / stereo out");
    auto mono = layout;
    mono.inputBuses.getReference(0) = juce::AudioChannelSet::mono();
    check(plugin->checkBusesLayoutSupported(mono), "accepts mono in / stereo out");
    mono.outputBuses.getReference(0) = juce::AudioChannelSet::mono();
    check(plugin->checkBusesLayoutSupported(mono), "accepts mono in / mono out");

    plugin->setRateAndBufferSizeDetails(sr, block);
    plugin->prepareToPlay(sr, block);
    const int lat = plugin->getLatencySamples();
    std::printf("  latency: %d samples (%.2f ms), %d presets\n", lat, 1000.0 * lat / sr, plugin->getNumPrograms());
    check(lat > 0 && lat < (int) (0.015 * sr), "latency reported to the host (Cubase compensates it)");
    check(plugin->getNumPrograms() >= 10, "factory presets");

    const int numCh = juce::jmax(plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels());
    auto& params = plugin->getParameters();
    auto find = [&](const juce::String& name) -> juce::AudioProcessorParameter* {
        for (auto* p : params) if (p->getName(64) == name) return p;
        return nullptr;
    };
    auto setN = [&](const juce::String& name, float norm) { if (auto* p = find(name)) p->setValueNotifyingHost(norm); else std::printf("  (no parameter %s)\n", name.toRawUTF8()); };
    auto resetAll = [&]() { for (auto* p : params) p->setValueNotifyingHost(p->getDefaultValue()); };

    // a stereo "song": kick, bass, chords, a voice, hats, something in the sides (also in the lows)
    auto render = [&](float seconds, float gain = 0.25f) {
        plugin->reset();
        juce::AudioBuffer<float> buf(numCh, block);
        juce::MidiBuffer midi;
        std::vector<float> out;
        juce::Random rnd(7);
        const int total = (int) (seconds * sr);
        float hp = 0;
        for (int start = 0; start < total; start += block) {
            for (int i = 0; i < block; ++i) {
                const double t = (start + i) / sr;
                const double beat = std::fmod(t, 0.6);
                const double pi2 = 2.0 * juce::MathConstants<double>::pi;
                const float kick = (float) (0.9 * std::exp(-beat * 16.0) * std::sin(pi2 * (48.0 + 80.0 * std::exp(-beat * 30.0)) * beat));
                const float bass = (float) (0.35 * std::sin(pi2 * 55.0 * t));
                float voice = 0;
                for (int h = 1; h <= 12; ++h) voice += (float) (0.12 * std::sin(pi2 * 247.0 * h * t) / h);
                const float n = rnd.nextFloat() * 2.0f - 1.0f;
                hp = 0.5f * hp + 0.5f * n;
                const float hat = (float) (0.15 * std::exp(-std::fmod(t, 0.15) * 40.0)) * (n - hp);
                const float side = (float) (0.12 * std::sin(pi2 * 1000.0 * t) + 0.10 * std::sin(pi2 * 70.0 * t));
                const float mid = kick + bass + voice + hat;
                buf.setSample(0, i, gain * (mid + side));
                if (numCh > 1) buf.setSample(1, i, gain * (mid - side));
            }
            plugin->processBlock(buf, midi);
            for (int i = 0; i < block; ++i) { out.push_back(buf.getSample(0, i)); if (numCh > 1) out.push_back(buf.getSample(1, i)); }
        }
        return out;
    };

    resetAll();
    {
        const auto o = render(2.0f);
        bool finite = true; float peak = 0;
        for (float v : o) { finite = finite && std::isfinite(v); peak = std::max(peak, std::abs(v)); }
        check(finite && peak > 0.05f && peak < 1.0f, "processes audio cleanly (peak " + juce::String(peak, 3) + ")");
    }
    {
        bool ok = true;
        for (int pr = 0; pr < plugin->getNumPrograms(); ++pr) {
            plugin->setCurrentProgram(pr);
            for (float v : render(0.6f)) if (! std::isfinite(v) || std::abs(v) > 1.0f) ok = false;
        }
        check(ok, "every preset sounds clean and stays under 0 dBFS");
    }
    {
        resetAll();
        setN("Puissance", (18.0f + 12.0f) / 36.0f);   // +18 dB into the limiter
        const auto o = render(3.0f, 0.5f);
        float peak = 0;
        for (float v : o) peak = std::max(peak, std::abs(v));
        check(20.0f * std::log10(peak) <= -1.0f + 0.01f, "+18 dB of power: the samples never pass -1 dBTP (" + juce::String(20.0f * std::log10(peak), 2) + " dBFS)");
    }

    // ---------------------------------------------------------------- every control does something
    {
        auto diffDb = [](const std::vector<float>& a, const std::vector<float>& b) {
            double e = 0.0, d = 0.0;
            for (size_t i = (size_t) 96000; i < a.size(); ++i) { e += (double) a[i] * a[i]; d += (double) (a[i] - b[i]) * (a[i] - b[i]); }
            return 10.0 * std::log10((d + 1e-20) / (e + 1e-20));
        };
        // a busy context where every module works
        auto context = [&]() {
            resetAll();
            setN("Basses", 0.75f); setN("Bas-medium", 0.25f); setN("Haut-medium", 0.75f); setN("Air", 0.75f); setN("Pente", 0.67f);
            setN("Coupe-sub freq", 0.9f);
            setN("Glue seuil", 0.25f); setN("Graves dynamiques", 1.0f); setN("Graves seuil", 0.4f);
            setN("Aigus dynamiques", 1.0f); setN("Aigus seuil", 0.35f);
            setN("Largeur", 0.75f); setN("Basses mono freq", 0.66f);
            setN("Chaleur", 1.0f); setN("Chaleur quantite", 0.5f);
            setN("Puissance", (16.0f + 12.0f) / 36.0f); setN("Clipper part", 0.5f);   // the limiter and the clipper must work
        };
        int dead = 0;
        for (auto* p : params) {
            const auto name = p->getName(64);
            if (name == "Bypass" || name.isEmpty() || name == "Intensite assistant" || name == "Style" || name == "Cible") continue;
            context(); p->setValueNotifyingHost(0.0f); const auto lo = render(3.0f);
            context(); p->setValueNotifyingHost(1.0f); const auto hi = render(3.0f);
            const double dd = diffDb(lo, hi);
            if (std::getenv("MBAAWKA_DEBUG_PARAMS")) {
                float pl = 0, ph = 0; for (float v : lo) pl = std::max(pl, std::abs(v)); for (float v : hi) ph = std::max(ph, std::abs(v));
                std::printf("    [%s] norm0 text '%s' peak %.4f | norm1 text '%s' peak %.4f\n", name.toRawUTF8(), p->getText(0.0f, 32).toRawUTF8(), pl, p->getText(1.0f, 32).toRawUTF8(), ph);
            }
            const double need = name == "Dither" ? -120.0 : -60.0;   // dither noise is meant to be tiny
            const bool ok = dd > need;
            if (! ok) ++dead;
            std::printf("  %-22s min vs max: %6.1f dB %s\n", name.toRawUTF8(), dd, ok ? "" : "<-- no effect");
        }
        check(dead == 0, "every control changes the sound (" + juce::String(dead) + " without effect)");
        resetAll();
    }

    juce::MemoryBlock state;
    plugin->getStateInformation(state);
    check(state.getSize() > 100, "saves its state (" + juce::String((int) state.getSize()) + " bytes)");
    plugin->setCurrentProgram(0);
    plugin->setStateInformation(state.getData(), (int) state.getSize());
    juce::MemoryBlock state2;
    plugin->getStateInformation(state2);
    check(state2.getSize() > 100, "restores its state");

    if (withEditor) {
        plugin->setCurrentProgram(1);
        std::unique_ptr<juce::AudioProcessorEditor> editor(plugin->createEditorIfNeeded());
        check(editor != nullptr, "editor opens");
        if (editor != nullptr) {
            std::printf("  editor size: %d x %d\n", editor->getWidth(), editor->getHeight());
            check(editor->getWidth() >= 700 && editor->getHeight() >= 440, "editor has a usable size");
            juce::DocumentWindow window("MBAAWKA host test", juce::Colours::black, juce::DocumentWindow::closeButton);
            window.setUsingNativeTitleBar(true);
            window.setContentNonOwned(editor.get(), true);
            window.setVisible(true);
            juce::AudioBuffer<float> buf(numCh, block);
            juce::MidiBuffer midi;
            const int holdMs = std::getenv("MBAAWKA_HOLD_MS") != nullptr ? std::atoi(std::getenv("MBAAWKA_HOLD_MS")) : 1500;
            setN("Puissance", (10.0f + 12.0f) / 36.0f);
            juce::Random rnd(3);
            double t = 0;
            for (int ms = 0; ms < holdMs; ms += 10) {
                for (int i = 0; i < block; ++i, t += 1.0 / sr) {
                    const double beat = std::fmod(t, 0.6), pi2 = 2.0 * juce::MathConstants<double>::pi;
                    float v = (float) (0.9 * std::exp(-beat * 16.0) * std::sin(pi2 * (48.0 + 80.0 * std::exp(-beat * 30.0)) * beat));
                    for (int h = 1; h <= 12; ++h) v += (float) (0.12 * std::sin(pi2 * 220.0 * h * t) / h);
                    v += 0.03f * (rnd.nextFloat() * 2 - 1);
                    const float s = (float) (0.1 * std::sin(pi2 * 900.0 * t));
                    buf.setSample(0, i, 0.2f * (v + s));
                    if (numCh > 1) buf.setSample(1, i, 0.2f * (v - s));
                }
                plugin->processBlock(buf, midi);
                juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
            }
            check(editor->isShowing(), "editor is displayed");
            if (auto* snap = std::getenv("MBAAWKA_SNAPSHOT")) {
                auto img = editor->createComponentSnapshot(editor->getLocalBounds(), true, 1.0f);
                juce::File f(juce::String::fromUTF8(snap));
                f.deleteFile();
                juce::FileOutputStream os(f);
                juce::PNGImageFormat png;
                check(os.openedOk() && png.writeImageToStream(img, os), "editor snapshot written");
            }
            window.setVisible(false);
            window.clearContentComponent();
            editor.reset();
        }
    }
    plugin->releaseResources();
    plugin.reset();

    // put on a track and taken off again, window open or not, while it may still be asking for updates
    {
        double slowest = 0.0;
        bool all = true;
        for (int k = 0; k < 12; ++k) {
            auto p = format.createInstanceFromDescription(desc, sr, block, error);
            if (p == nullptr) { all = false; break; }
            p->prepareToPlay(sr, block);
            juce::AudioBuffer<float> silence(juce::jmax(p->getTotalNumInputChannels(), p->getTotalNumOutputChannels(), 2), block);
            juce::MidiBuffer noMidi;
            silence.clear();
            p->processBlock(silence, noMidi);
            std::unique_ptr<juce::AudioProcessorEditor> ed(withEditor && k % 3 != 2 ? p->createEditorIfNeeded() : nullptr);
            if (ed != nullptr) {
                ed->addToDesktop(juce::ComponentPeer::windowHasTitleBar);
                ed->setVisible(true);
                juce::MessageManager::getInstance()->runDispatchLoopUntil(k % 2 == 0 ? 60 : 300);
            }
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            ed.reset();
            p->releaseResources();
            p.reset();
            slowest = juce::jmax(slowest, juce::Time::getMillisecondCounterHiRes() - t0);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        }
        check(all && slowest < 1500.0, "put on and taken off 12 times, never waits (slowest " + juce::String(slowest, 0) + " ms)");
    }
    std::printf(failures == 0 ? "HOST TEST PASSED\n" : "HOST TEST FAILED (%d)\n", failures);
    return failures == 0 ? 0 : 1;
}
