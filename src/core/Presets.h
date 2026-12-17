// MBAAWKA — starting points by style. The loudness ("Puissance") is not set by a preset: it depends
// on the mix; the Assistant Perfect finds it for the chosen platform.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Params.h"
#include <utility>
#include <vector>

namespace mbaawka::presets {

struct Preset {
    const char* nameFr;
    std::vector<std::pair<const char*, float>> values;
};

inline const std::vector<Preset>& all() {
    static const std::vector<Preset> p = {
        { "Neutre (point de départ)", {} },
        { "Afro — chaud et puissant", { { "genre", 0 }, { "low_gain", 1.0f }, { "low_freq", 80 }, { "air_gain", 1.5f }, { "glue_thr", -16 },
                                       { "glue_attack", 5 }, { "lowctl_on", 1 }, { "lowctl_thr", -18 }, { "col_on", 1 }, { "col_char", 0 },
                                       { "colour", 30 }, { "clip", 45 }, { "lim_char", 1 } } },
        { "Mbalax — clair et percutant", { { "genre", 1 }, { "lm_gain", -1.0f }, { "lm_freq", 350 }, { "hm_gain", 1.0f }, { "hm_freq", 2500 },
                                          { "air_gain", 1.5f }, { "glue_thr", -16 }, { "glue_attack", 5 }, { "highctl_on", 1 },
                                          { "highctl_thr", -28 }, { "col_on", 1 }, { "colour", 25 }, { "clip", 45 }, { "lim_char", 1 } } },
        { "Rap / Trap — basses profondes", { { "genre", 2 }, { "sub_freq", 18 }, { "low_gain", 1.5f }, { "low_freq", 60 }, { "lm_gain", -1.5f },
                                            { "lm_freq", 300 }, { "air_gain", 1.0f }, { "glue_sc", 3 }, { "glue_attack", 5 }, { "glue_thr", -14 },
                                            { "col_on", 1 }, { "col_char", 2 }, { "colour", 20 }, { "clip", 50 }, { "lim_char", 1 },
                                            { "monobass_freq", 120 } } },
        { "Pop / R&B — brillant et doux", { { "genre", 3 }, { "lm_gain", -1.0f }, { "lm_freq", 280 }, { "air_gain", 2.0f }, { "glue_thr", -16 },
                                           { "highctl_on", 1 }, { "highctl_thr", -30 }, { "col_on", 1 }, { "colour", 20 }, { "clip", 35 } } },
        { "Acoustique / Traditionnel — naturel", { { "genre", 4 }, { "sub_freq", 28 }, { "lm_gain", -0.5f }, { "lm_freq", 250 }, { "air_gain", 1.0f },
                                                  { "glue_ratio", 0 }, { "glue_thr", -20 }, { "glue_mix", 80 }, { "col_on", 1 }, { "col_char", 1 },
                                                  { "colour", 25 }, { "clip", 20 }, { "monobass_freq", 90 } } },
        { "Électro / Dance — fort pour le club", { { "genre", 5 }, { "target", 9 }, { "low_gain", 1.0f }, { "low_freq", 70 }, { "air_gain", 1.5f },
                                                  { "glue_sc", 3 }, { "glue_ratio", 2 }, { "glue_thr", -14 }, { "col_on", 1 }, { "col_char", 2 },
                                                  { "colour", 25 }, { "clip", 60 }, { "lim_char", 2 }, { "monobass_freq", 130 } } },
        { "Voix et guitare — délicat", { { "genre", 4 }, { "lm_gain", -1.0f }, { "lm_freq", 300 }, { "highctl_on", 1 }, { "highctl_thr", -30 },
                                        { "glue_ratio", 0 }, { "glue_thr", -20 }, { "col_on", 1 }, { "col_char", 1 }, { "colour", 20 }, { "clip", 10 } } },
        { "Radio / TV — EBU R128 (-23 LUFS)", { { "target", 8 }, { "glue_thr", -18 }, { "clip", 10 } } },
        { "Juste le limiteur (sécurité -1 dBTP)", { { "eq_on", 0 }, { "dyn_on", 0 }, { "st_on", 0 }, { "col_on", 0 }, { "clip_on", 0 } } },
    };
    return p;
}

inline const int kCount = 10;

inline void apply(juce::AudioProcessorValueTreeState& st, int index) {
    const auto& list = all();
    if (index < 0 || index >= (int) list.size()) return;
    auto set = [&](const juce::String& id, float plain) {
        if (auto* p = st.getParameter(id)) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->convertTo0to1(plain));
            p->endChangeGesture();
        }
    };
    // back to the defaults (the power, the assistant intensity and the target stay where they are)
    for (auto* p : st.processor.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*>(p)) {
            const auto id = rp->getParameterID();
            if (id == params::kDrive || id == params::kIntensity || id == params::kTarget || id == params::kCeiling || id == params::kDither) continue;
            rp->beginChangeGesture();
            rp->setValueNotifyingHost(rp->getDefaultValue());
            rp->endChangeGesture();
        }
    for (const auto& kv : list[(size_t) index].values) set(kv.first, kv.second);
}

} // namespace mbaawka::presets
