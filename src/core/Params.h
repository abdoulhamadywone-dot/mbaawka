// MBAAWKA — parameters (automatable in Cubase, saved with the project)
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "../dsp/MasterEngine.h"

namespace mbaawka::params {

// CORRECTION
inline const juce::String kInput { "input" }, kEqOn { "eq_on" }, kSubOn { "sub_on" }, kSubFreq { "sub_freq" },
    kLowGain { "low_gain" }, kLowFreq { "low_freq" }, kLowPlace { "low_place" },
    kLmGain { "lm_gain" }, kLmFreq { "lm_freq" }, kLmQ { "lm_q" }, kLmPlace { "lm_place" },
    kHmGain { "hm_gain" }, kHmFreq { "hm_freq" }, kHmQ { "hm_q" }, kHmPlace { "hm_place" },
    kAirGain { "air_gain" }, kAirFreq { "air_freq" }, kAirPlace { "air_place" }, kTilt { "tilt" };
// DYNAMIQUE
inline const juce::String kDynOn { "dyn_on" }, kGlueOn { "glue_on" }, kGlueThr { "glue_thr" }, kGlueRatio { "glue_ratio" },
    kGlueAttack { "glue_attack" }, kGlueRelease { "glue_release" }, kGlueMakeup { "glue_makeup" }, kGlueMix { "glue_mix" },
    kGlueSc { "glue_sc" }, kLowCtlOn { "lowctl_on" }, kLowCtlFreq { "lowctl_freq" }, kLowCtlThr { "lowctl_thr" },
    kHighCtlOn { "highctl_on" }, kHighCtlFreq { "highctl_freq" }, kHighCtlThr { "highctl_thr" };
// STÉRÉO, CHALEUR
inline const juce::String kStereoOn { "st_on" }, kWidth { "width" }, kMonoBassOn { "monobass_on" }, kMonoBassFreq { "monobass_freq" },
    kColourOn { "col_on" }, kColour { "colour" }, kColourChar { "col_char" };
// SORTIE
inline const juce::String kDrive { "drive" }, kClipOn { "clip_on" }, kClip { "clip" }, kCeiling { "ceiling" },
    kLimChar { "lim_char" }, kLimRelease { "lim_release" }, kDither { "dither" };
// ASSISTANT
inline const juce::String kIntensity { "intensity" }, kGenre { "genre" }, kTarget { "target" };

inline juce::NormalisableRange<float> freqRange(float lo, float hi) {
    juce::NormalisableRange<float> r(lo, hi, [](float a, float b, float t) { return a * std::pow(b / a, t); },
                                     [](float a, float b, float v) { return std::log(v / a) / std::log(b / a); },
                                     [](float a, float b, float v) { return juce::jlimit(a, b, v); });
    return r;
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout() {
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto fl = [&](const String& id, const String& name, NormalisableRange<float> r, float def, const String& unit = {}) {
        l.add(std::make_unique<AudioParameterFloat>(ParameterID { id, 1 }, name, r, def, AudioParameterFloatAttributes().withLabel(unit)));
    };
    auto bo = [&](const String& id, const String& name, bool def) { l.add(std::make_unique<AudioParameterBool>(ParameterID { id, 1 }, name, def)); };
    auto ch = [&](const String& id, const String& name, const StringArray& items, int def) {
        l.add(std::make_unique<AudioParameterChoice>(ParameterID { id, 1 }, name, items, def));
    };
    const StringArray places { "Stereo", "Mid", "Side" };
    fl(kInput, "Entree", NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f, "dB");
    bo(kEqOn, "Correction", true);
    bo(kSubOn, "Coupe-sub", true);
    fl(kSubFreq, "Coupe-sub freq", freqRange(15.0f, 60.0f), 24.0f, "Hz");
    fl(kLowGain, "Basses", NormalisableRange<float>(-6.0f, 6.0f, 0.1f), 0.0f, "dB");
    fl(kLowFreq, "Basses freq", freqRange(30.0f, 300.0f), 90.0f, "Hz");
    ch(kLowPlace, "Basses M/S", places, 0);
    fl(kLmGain, "Bas-medium", NormalisableRange<float>(-6.0f, 6.0f, 0.1f), 0.0f, "dB");
    fl(kLmFreq, "Bas-medium freq", freqRange(100.0f, 1500.0f), 300.0f, "Hz");
    fl(kLmQ, "Bas-medium Q", freqRange(0.3f, 4.0f), 1.0f);
    ch(kLmPlace, "Bas-medium M/S", places, 0);
    fl(kHmGain, "Haut-medium", NormalisableRange<float>(-6.0f, 6.0f, 0.1f), 0.0f, "dB");
    fl(kHmFreq, "Haut-medium freq", freqRange(1000.0f, 10000.0f), 3000.0f, "Hz");
    fl(kHmQ, "Haut-medium Q", freqRange(0.3f, 4.0f), 1.0f);
    ch(kHmPlace, "Haut-medium M/S", places, 0);
    fl(kAirGain, "Air", NormalisableRange<float>(-6.0f, 6.0f, 0.1f), 0.0f, "dB");
    fl(kAirFreq, "Air freq", freqRange(4000.0f, 20000.0f), 12000.0f, "Hz");
    ch(kAirPlace, "Air M/S", places, 0);
    fl(kTilt, "Pente", NormalisableRange<float>(-6.0f, 6.0f, 0.1f), 0.0f, "dB");

    bo(kDynOn, "Dynamique", true);
    bo(kGlueOn, "Glue", true);
    fl(kGlueThr, "Glue seuil", NormalisableRange<float>(-40.0f, 0.0f, 0.5f), -14.0f, "dB");
    ch(kGlueRatio, "Glue ratio", { "1.5:1", "2:1", "3:1", "4:1" }, 1);
    ch(kGlueAttack, "Glue attaque", { "0.1 ms", "0.3 ms", "1 ms", "3 ms", "10 ms", "30 ms" }, 4);
    ch(kGlueRelease, "Glue relachement", { "0.1 s", "0.3 s", "0.6 s", "1.2 s", "Auto" }, 4);
    fl(kGlueMakeup, "Glue gain", NormalisableRange<float>(0.0f, 12.0f, 0.1f), 0.0f, "dB");
    fl(kGlueMix, "Glue melange", NormalisableRange<float>(0.0f, 100.0f, 1.0f), 100.0f, "%");
    ch(kGlueSc, "Glue filtre", { "Off", "60 Hz", "90 Hz", "150 Hz" }, 2);
    bo(kLowCtlOn, "Graves dynamiques", false);
    fl(kLowCtlFreq, "Graves freq", freqRange(40.0f, 300.0f), 120.0f, "Hz");
    fl(kLowCtlThr, "Graves seuil", NormalisableRange<float>(-60.0f, 0.0f, 0.5f), -20.0f, "dB");
    bo(kHighCtlOn, "Aigus dynamiques", false);
    fl(kHighCtlFreq, "Aigus freq", freqRange(2000.0f, 12000.0f), 4500.0f, "Hz");
    fl(kHighCtlThr, "Aigus seuil", NormalisableRange<float>(-70.0f, 0.0f, 0.5f), -32.0f, "dB");

    bo(kStereoOn, "Stereo", true);
    fl(kWidth, "Largeur", NormalisableRange<float>(0.0f, 200.0f, 1.0f), 100.0f, "%");
    bo(kMonoBassOn, "Basses mono", true);
    fl(kMonoBassFreq, "Basses mono freq", freqRange(40.0f, 300.0f), 110.0f, "Hz");

    bo(kColourOn, "Chaleur", false);
    fl(kColour, "Chaleur quantite", NormalisableRange<float>(0.0f, 100.0f, 1.0f), 30.0f, "%");
    ch(kColourChar, "Chaleur type", { "Bande", "Lampe", "Console" }, 0);

    fl(kDrive, "Puissance", NormalisableRange<float>(-12.0f, 24.0f, 0.1f), 0.0f, "dB");
    bo(kClipOn, "Clipper", true);
    fl(kClip, "Clipper part", NormalisableRange<float>(0.0f, 100.0f, 1.0f), 40.0f, "%");
    fl(kCeiling, "Plafond", NormalisableRange<float>(-6.0f, 0.0f, 0.1f), -1.0f, "dBTP");
    ch(kLimChar, "Limiteur", { "Transparent", "Punch", "Fort" }, 0);
    {
        NormalisableRange<float> r(0.0f, 1000.0f, 1.0f);
        r.setSkewForCentre(150.0f);
        fl(kLimRelease, "Limiteur relachement", r, 0.0f, "ms");
    }
    ch(kDither, "Dither", { "Off", "24 bits", "16 bits" }, 0);

    fl(kIntensity, "Intensite assistant", NormalisableRange<float>(0.0f, 100.0f, 1.0f), 70.0f, "%");
    ch(kGenre, "Style", { "Afro", "Mbalax", "Rap / Trap", "Pop / R&B", "Acoustique", "Electro" }, 0);
    ch(kTarget, "Cible", { "Spotify", "YouTube", "Apple Music", "Tidal", "Amazon Music", "Deezer", "SoundCloud",
                            "Reseaux sociaux", "Radio / TV", "Club", "Reference" }, 0);
    return l;
}

} // namespace mbaawka::params
