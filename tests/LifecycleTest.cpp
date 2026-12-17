// MBAAWKA — the plugin's life in a DAW, the way Cubase (5 included) and other hosts drive it:
// the window opened before the audio starts, audio before preparation, odd block sizes, every
// sample rate, mono tracks, a project reopened with damaged or foreign data, several copies at once,
// a window opened and closed many times, the plugin removed while its window is open.
// Nothing here may crash, hang, read outside a buffer or produce a NaN.
#include "../src/plugin/PluginProcessor.h"
#include "../src/core/Params.h"
#include "../src/core/Lang.h"
#include <cstdio>
#include <cmath>
#include <fstream>
#include <string>
#if JUCE_LINUX
 #include <dlfcn.h>
// the virtual X server of the test machine rejects a few window properties: not the plugin's concern
static int ignoreXError(void*, void*) { return 0; }
static void installTolerantXErrorHandler() {
    if (auto* lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_GLOBAL))
        if (auto* setHandler = (void* (*)(int (*)(void*, void*))) dlsym(lib, "XSetErrorHandler"))
            setHandler(ignoreXError);
}
#else
static void installTolerantXErrorHandler() {}
#endif

using namespace mbaawka;

static int failures = 0;
static void check(bool ok, const juce::String& what) {
    std::printf("  %s %s\n", ok ? "ok:  " : "FAIL:", what.toRawUTF8());
    if (! ok) ++failures;
    std::fflush(stdout);
}

static long rssKb() {
    std::ifstream f("/proc/self/status");
    std::string line;
    while (std::getline(f, line))
        if (line.rfind("VmRSS:", 0) == 0) return std::stol(line.substr(6));
    return -1;
}

static void pump(int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil(ms); }

static bool finite(const juce::AudioBuffer<float>& b) {
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
            if (! std::isfinite(b.getSample(c, i))) return false;
    return true;
}

static void fillTone(juce::AudioBuffer<float>& b, double sr, long& pos, float gain = 0.3f) {
    for (int i = 0; i < b.getNumSamples(); ++i, ++pos) {
        const double t = (double) pos / sr;
        const float v = gain * (float) (std::sin(2.0 * juce::MathConstants<double>::pi * 110.0 * t)
                                        + 0.5 * std::sin(2.0 * juce::MathConstants<double>::pi * 2300.0 * t));
        for (int c = 0; c < b.getNumChannels(); ++c) b.setSample(c, i, c == 0 ? v : -0.8f * v);
    }
}

// a window like the one a host gives the editor
struct HostWindow : juce::DocumentWindow {
    HostWindow() : juce::DocumentWindow("host", juce::Colours::black, juce::DocumentWindow::closeButton) {}
    void closeButtonPressed() override {}
};

static void showEditor(MbaawkaProcessor& p, int ms, bool cycleViews) {
    std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditorIfNeeded());
    HostWindow w;
    w.setContentNonOwned(ed.get(), true);
    w.setVisible(true);
    pump(ms);
    if (cycleViews) {
        for (int mode = 0; mode < 3; ++mode) {
            p.displayMode = mode;
            ed->repaint();
            pump(250);
            auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
            juce::ignoreUnused(img);
        }
        p.displayMode = 0;
    }
    w.clearContentComponent();
    p.editorBeingDeleted(ed.get());
    ed.reset();
}

int main() {
    juce::ScopedJuceInitialiser_GUI init;
    std::printf("[lifecycle test]\n");
    installTolerantXErrorHandler();
    juce::MidiBuffer midi;
    long pos = 0;

    // ---------------------------------------------------------------- 1. memory of one copy
    {
        const long before = rssKb();
        auto p = std::make_unique<MbaawkaProcessor>();
        p->setRateAndBufferSizeDetails(192000.0, 4096);
        p->prepareToPlay(192000.0, 4096);
        const long after = rssKb();
        std::printf("  one copy prepared at 192 kHz: %ld MB\n", (after - before) / 1024);
        check(after - before < 120 * 1024, "one copy stays light enough for a 32-bit host (< 120 MB)");
    }

    // ---------------------------------------------------------------- 2. window before any audio
    {
        MbaawkaProcessor p;
        showEditor(p, 1200, true);
        check(true, "window opened, every view shown, before the host prepared the plugin");
        juce::AudioBuffer<float> b(2, 512);
        fillTone(b, 44100.0, pos);
        p.processBlock(b, midi);            // a host may send audio before preparing: must not hang or crash
        check(finite(b), "audio before preparation passes without hanging");
        juce::MemoryBlock st;
        p.getStateInformation(st);
        check(st.getSize() > 100, "state saved before preparation");
    }

    // ---------------------------------------------------------------- 3. Cubase-like insert: prepare, window, silence
    {
        MbaawkaProcessor p;
        p.setRateAndBufferSizeDetails(44100.0, 512);
        p.prepareToPlay(44100.0, 512);
        juce::AudioBuffer<float> b(2, 512);
        b.clear();
        for (int k = 0; k < 40; ++k) { b.clear(); p.processBlock(b, midi); }      // stopped transport: digital silence
        showEditor(p, 1500, true);
        check(finite(b), "silence in, silence out, window open on silence");
    }

    // ---------------------------------------------------------------- 4. block sizes the host did not announce
    {
        MbaawkaProcessor p;
        p.setRateAndBufferSizeDetails(48000.0, 256);
        p.prepareToPlay(48000.0, 256);
        bool ok = true;
        for (int n : { 256, 1, 7, 0, 1024, 4096, 333, 8192, 64 }) {
            juce::AudioBuffer<float> b(2, juce::jmax(1, n));
            fillTone(b, 48000.0, pos, 0.5f);
            juce::AudioBuffer<float> view(b.getArrayOfWritePointers(), 2, n);
            p.processBlock(view, midi);
            ok = ok && finite(b);
        }
        check(ok, "blocks of 0, 1, 7, 333, 1024, 4096 and 8192 samples after preparing for 256");
    }

    // ---------------------------------------------------------------- 5. every sample rate, re-prepared without release
    {
        MbaawkaProcessor p;
        bool ok = true;
        for (double sr : { 22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0, 384000.0, 8000.0 }) {
            for (int bs : { 32, 512, 2048 }) {
                p.setRateAndBufferSizeDetails(sr, bs);
                p.prepareToPlay(sr, bs);
                juce::AudioBuffer<float> b(2, bs);
                for (int k = 0; k < 8; ++k) { fillTone(b, sr, pos, 0.9f); p.processBlock(b, midi); }
                ok = ok && finite(b) && p.getLatencySamples() >= 0;
            }
            p.releaseResources();
        }
        check(ok, "8 kHz to 384 kHz, blocks of 32 to 2048, prepared again and again");
    }

    // ---------------------------------------------------------------- 6. mono tracks
    {
        bool ok = true;
        for (auto layout : { std::pair { 1, 1 }, std::pair { 1, 2 }, std::pair { 2, 2 } }) {
            MbaawkaProcessor p;
            juce::AudioProcessor::BusesLayout l;
            l.inputBuses.add(layout.first == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo());
            l.outputBuses.add(layout.second == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo());
            ok = ok && p.setBusesLayout(l);
            p.setRateAndBufferSizeDetails(44100.0, 512);
            p.prepareToPlay(44100.0, 512);
            juce::AudioBuffer<float> b(juce::jmax(layout.first, layout.second), 512);
            for (int k = 0; k < 20; ++k) { fillTone(b, 44100.0, pos); p.processBlock(b, midi); }
            ok = ok && finite(b);
            showEditor(p, 300, false);
        }
        check(ok, "mono in / mono out, mono in / stereo out, stereo");
    }

    // ---------------------------------------------------------------- 7. projects with damaged or foreign data
    {
        MbaawkaProcessor p;
        p.setRateAndBufferSizeDetails(44100.0, 512);
        p.prepareToPlay(44100.0, 512);
        juce::Random rnd(7);
        bool ok = true;
        for (int k = 0; k < 40; ++k) {
            juce::MemoryBlock junk((size_t) rnd.nextInt(5000));
            for (size_t i = 0; i < junk.getSize(); ++i) junk[i] = (char) rnd.nextInt(256);
            p.setStateInformation(junk.getData(), (int) junk.getSize());
        }
        p.setStateInformation(nullptr, 0);
        // a real state whose values are out of range and whose reference song is gone
        juce::ValueTree t("MBAAWKA");
        t.setProperty("reference", "/nonexistent/song.wav", nullptr);
        t.setProperty("analyserMode", 77, nullptr);
        t.setProperty("uiScale", 1e9, nullptr);
        t.setProperty("displayMode", -5, nullptr);
        t.setProperty("program", 999, nullptr);
        juce::ValueTree prm("PARAM");
        prm.setProperty("id", params::kDrive, nullptr);
        prm.setProperty("value", 1e9, nullptr);
        t.appendChild(prm, nullptr);
        juce::MemoryBlock mb;
        if (auto xml = t.createXml()) juce::AudioProcessor::copyXmlToBinary(*xml, mb);
        p.setStateInformation(mb.getData(), (int) mb.getSize());
        juce::AudioBuffer<float> b(2, 512);
        for (int k = 0; k < 30; ++k) { fillTone(b, 44100.0, pos); p.processBlock(b, midi); ok = ok && finite(b); }
        pump(300);
        showEditor(p, 400, true);
        check(ok, "random and out-of-range project data, missing reference song");
        // and a state from another copy, then programs
        MbaawkaProcessor q;
        juce::MemoryBlock good;
        p.getStateInformation(good);
        q.setStateInformation(good.getData(), (int) good.getSize());
        for (int i = -1; i <= q.getNumPrograms(); ++i) { q.setCurrentProgram(i); juce::ignoreUnused(q.getProgramName(i)); }
        check(true, "state moved to another copy, every program selected (and out-of-range ones)");
    }

    // ---------------------------------------------------------------- 8. several copies, windows opened and closed many times
    {
        std::vector<std::unique_ptr<MbaawkaProcessor>> ps;
        for (int i = 0; i < 4; ++i) {
            ps.push_back(std::make_unique<MbaawkaProcessor>());
            ps.back()->setRateAndBufferSizeDetails(48000.0, 512);
            ps.back()->prepareToPlay(48000.0, 512);
        }
        std::vector<std::unique_ptr<juce::AudioProcessorEditor>> eds;
        for (auto& p : ps) eds.emplace_back(p->createEditorIfNeeded());
        juce::AudioBuffer<float> b(2, 512);
        for (int k = 0; k < 50; ++k)
            for (auto& p : ps) { fillTone(b, 48000.0, pos); p->processBlock(b, midi); }
        pump(500);
        for (size_t i = 0; i < eds.size(); ++i) { ps[i]->editorBeingDeleted(eds[i].get()); }
        eds.clear();
        for (int k = 0; k < 15; ++k) showEditor(*ps[(size_t) (k % 4)], 60, false);
        ps.erase(ps.begin() + 1);
        for (int k = 0; k < 5; ++k) showEditor(*ps[0], 60, false);
        ps.clear();
        check(true, "four copies, windows opened and closed 20 times, copies removed in any order");
    }

    // ---------------------------------------------------------------- 9. removed while the assistant listens, window open
    {
        auto p = std::make_unique<MbaawkaProcessor>();
        p->setRateAndBufferSizeDetails(44100.0, 512);
        p->prepareToPlay(44100.0, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed(p->createEditorIfNeeded());
        p->startAssistant();
        juce::AudioBuffer<float> b(2, 512);
        for (int k = 0; k < 1200; ++k) { fillTone(b, 44100.0, pos); p->processBlock(b, midi); }
        p->finishListeningNow();
        pump(30);                      // the analysis is now running on its thread
        p->editorBeingDeleted(ed.get());
        ed.reset();
        p.reset();                     // removed in the middle of the analysis
        check(true, "plugin removed while the assistant analyses");
    }

    // ---------------------------------------------------------------- 10. every language, Arabic included
    // (right-to-left text mixed with numbers made JUCE 8.0.4 read outside a buffer: Cubase closed)
    {
        const int saved = lang::language();
        MbaawkaProcessor p;
        p.setRateAndBufferSizeDetails(44100.0, 512);
        p.prepareToPlay(44100.0, 512);
        juce::AudioBuffer<float> b(2, 512);
        for (int k = 0; k < 200; ++k) { fillTone(b, 44100.0, pos); p.processBlock(b, midi); }
        for (int l = 0; l < 4; ++l) {
            lang::setLanguage(l);
            showEditor(p, 300, true);
        }
        lang::setLanguage(saved);
        check(true, "window drawn in French, English, Pulaar and Arabic, every view");
    }

    std::printf(failures == 0 ? "LIFECYCLE TEST PASSED\n" : "LIFECYCLE TEST FAILED (%d)\n", failures);
    return failures == 0 ? 0 : 1;
}
