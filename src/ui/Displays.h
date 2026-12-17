// MBAAWKA — the screen, three views:
//   Volume   the loudness history (short-term, momentary, the original) with the platform target
//   Spectre  analyser before / after, the correction curves (centre and sides), the curve aimed at
//   Stéréo   goniometer and phase correlation
#pragma once
#include <juce_dsp/juce_dsp.h>
#include "Style.h"
#include "../plugin/PluginProcessor.h"

namespace mbaawka::ui {

class MainDisplay : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit MainDisplay(MbaawkaProcessor& p);
    void tick();
    void paint(juce::Graphics&) override;
    void resized() override;
    float targetLufs() const;

private:
    struct Analyser {
        std::vector<float> ring;
        int write = 0;
        std::vector<float> shown;
        bool fresh = false;
    };
    void pull(SampleRing& r, Analyser& a);
    void compute(Analyser& a);
    void buildColumns();
    float xToFreq(float x) const;
    float freqToX(float f) const;
    void paintVolume(juce::Graphics&, juce::Rectangle<float> r);
    void paintSpectrum(juce::Graphics&, juce::Rectangle<float> r);
    void paintStereo(juce::Graphics&, juce::Rectangle<float> r);

    MbaawkaProcessor& proc;
    juce::Rectangle<float> plot;
    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft { fftOrder };
    std::vector<float> window, work;
    Analyser pre, post;
    std::vector<std::pair<int, int>> columnBins;
    double columnsSr = 0;
    std::vector<float> scopeL, scopeR;
    int scopeWrite = 0;
    float scopePeak = 0.1f;
    int lastHistory = -1;
};

} // namespace mbaawka::ui
