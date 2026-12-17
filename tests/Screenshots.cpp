// MBAAWKA — renders the interface in every view and language (for checking the design by eye).
// Usage: MBAAWKA_SHOTS=/some/folder MbaawkaShots
#include "../src/plugin/PluginProcessor.h"
#include "../src/plugin/PluginEditor.h"
#include "../src/core/Lang.h"
#include <cstdio>
#include <cstdlib>
#include <random>
#if JUCE_LINUX
 #include <dlfcn.h>
static int ignoreXError(void*, void*) { return 0; }
static void installTolerantXErrorHandler() {
    if (auto* lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_GLOBAL))
        if (auto* setHandler = (void* (*)(int (*)(void*, void*))) dlsym(lib, "XSetErrorHandler"))
            setHandler(ignoreXError);
}
#endif

using namespace mbaawka;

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
            for (int h = 1; h <= 10; ++h) voice += 0.12 * std::sin(pi2 * 330.0 * h * t) / h;
            const float n = nd(rng);
            hp = 0.6f * hp + 0.4f * n;
            const double hat = 0.12 * std::exp(-std::fmod(t, 0.3) * 50.0) * (n - hp);
            const double chL = 0.08 * (std::sin(pi2 * 220.0 * t) + std::sin(pi2 * 277.2 * t));
            const double chR = 0.08 * (std::sin(pi2 * 220.4 * t + 0.5) + std::sin(pi2 * 277.6 * t + 1.0));
            const double m = sec * (kick + bass) + voice * sec + hat;
            b.setSample(0, i, gain * (float) (m + sec * chL + 0.3 * std::sin(pi2 * 70.0 * t) * 0.2));
            b.setSample(1, i, gain * (float) (m + sec * chR - 0.3 * std::sin(pi2 * 70.0 * t) * 0.2));
        }
    }
};

int main() {
    juce::ScopedJuceInitialiser_GUI init;
#if JUCE_LINUX
    installTolerantXErrorHandler();
#endif
    const char* dirEnv = std::getenv("MBAAWKA_SHOTS");
    const juce::File dir(dirEnv != nullptr ? juce::String::fromUTF8(dirEnv) : juce::String("/tmp"));
    dir.createDirectory();
    MbaawkaProcessor p;
    const double sr = 48000.0;
    const int block = 512;
    p.setRateAndBufferSizeDetails(sr, block);
    p.prepareToPlay(sr, block);
    juce::AudioBuffer<float> buf(2, block);
    juce::MidiBuffer midi;
    Song song { sr, 0.14f };
    int pos = 0;
    auto play = [&](double seconds, bool pump) {
        for (int k = 0; k < (int) (seconds * sr / block); ++k) {
            song.fill(buf, pos); pos += block;
            p.processBlock(buf, midi);
            if (pump) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
            else if ((k & 31) == 0) juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
        }
    };
    // a reference song
    const auto refFile = dir.getChildFile("Reference - Mon titre prefere.wav");
    {
        juce::WavAudioFormat wav;
        refFile.deleteFile();
        std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(new juce::FileOutputStream(refFile), 48000.0, 2, 24, {}, 0));
        Song ref { 48000.0, 0.4f };
        juce::AudioBuffer<float> b(2, 4800);
        for (int s = 0; s < 48000 * 20; s += 4800) { ref.fill(b, s); w->writeFromAudioSampleBuffer(b, 0, 4800); }
    }
    p.loadReference(refFile);
    for (int i = 0; i < 1000 && p.referenceState() == MbaawkaProcessor::RefState::Loading; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    // assistant
    p.startAssistant();
    play(14.0, false);
    p.finishListeningNow();
    for (int i = 0; i < 3000 && p.assistantState() == MbaawkaProcessor::AssistantState::Analysing; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    std::printf("assistant: %d\n", (int) p.assistantState());
    std::unique_ptr<MbaawkaEditor> ed(static_cast<MbaawkaEditor*>(p.createEditor()));
    juce::DocumentWindow window("MBAAWKA", juce::Colours::black, juce::DocumentWindow::closeButton);
    window.setUsingNativeTitleBar(true);
    window.setContentNonOwned(ed.get(), true);
    window.setVisible(true);
    play(12.0, true);
    const char* langs[] = { "fr", "en", "ff", "ar" };
    for (int l = 0; l < 4; ++l) {
        lang::setLanguage(l);
        ed->refreshText();
        for (int mode = 0; mode < 3; ++mode) {
            if (l > 0 && mode > 0) continue;
            p.displayMode = mode;
            play(1.5, true);
            auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, std::getenv("MBAAWKA_SHOTS_SCALE") != nullptr ? (float) std::atof(std::getenv("MBAAWKA_SHOTS_SCALE")) : 1.0f);
            const auto f = dir.getChildFile(juce::String("mbaawka_") + langs[l] + "_" + juce::String(mode) + ".png");
            f.deleteFile();
            juce::FileOutputStream os(f);
            juce::PNGImageFormat().writeImageToStream(img, os);
            std::printf("wrote %s\n", f.getFullPathName().toRawUTF8());
        }
    }
    // listening to the original: the warning
    lang::setLanguage(0);
    ed->refreshText();
    p.displayMode = 0;
    p.listenMode = dsp::kListenCompare;
    play(1.0, true);
    {
        auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, std::getenv("MBAAWKA_SHOTS_SCALE") != nullptr ? (float) std::atof(std::getenv("MBAAWKA_SHOTS_SCALE")) : 1.0f);
        const auto f = dir.getChildFile("mbaawka_fr_compare.png");
        f.deleteFile();
        juce::FileOutputStream os(f);
        juce::PNGImageFormat().writeImageToStream(img, os);
    }
    window.setVisible(false);
    window.clearContentComponent();
    ed.reset();
    refFile.deleteFile();
    return 0;
}
