// MBAAWKA — Assistant Perfect for mastering.
// Listens to the mix (or the loudest part of it), measures it like a mastering engineer would
// (loudness, peaks, dynamics, tonal balance against a target, low end, stereo, phase) and proposes
// a complete master: gentle corrections, glue, low-end and harshness control, stereo, a touch of
// analogue warmth, and the exact "Puissance" that reaches the loudness of the chosen platform,
// found by running the whole chain on what it heard. With a reference song, it aims at that song.
#pragma once
#include "../dsp/MasterEngine.h"
#include <array>
#include <functional>
#include <string>
#include <vector>

namespace mbaawka::assist {

enum class Genre { Afro = 0, Mbalax, Rap, Pop, Acoustic, Electro, kCount };

enum class Target { Spotify = 0, YouTube, AppleMusic, Tidal, Amazon, Deezer, SoundCloud, Social, Broadcast, Club, Reference, kCount };

struct TargetSpec { float lufs; float tp; };
TargetSpec targetSpec(Target t, float referenceLufs = -14.0f);

constexpr int kBands = 31;                       // third octaves 20 Hz .. 20 kHz
const std::array<float, kBands>& bandCentres();
constexpr int kZones = 7;
enum Zone { ZSub = 0, ZBass, ZLowMid, ZMid, ZPresence, ZBrilliance, ZAir };

// what is known about a song (the mix, or the reference)
struct Profile {
    bool valid = false;
    float lufs = -200, lra = 0, tp = -200, plr = 0, corr = 1, widthDb = -60, lowSideDb = -60, seconds = 0;
    std::array<float, kBands> curve {};          // third-octave levels, dB, 0 = average of 500 Hz .. 2 kHz
    std::array<float, kZones> zones {};
};

enum class Kind {
    Loudness, AlreadyClipping, VeryDynamic, OverCompressed, Bright, Dark, BassHeavy, BassLight, SubExcess,
    Mud, Thin, Harsh, Dull, AirLow, AirHigh, BassWide, PhaseIssue, TooNarrow, TooWide, LowBoomy, HighSpiky,
    HardLimiting, ReferenceLoudness, Healthy, kCount
};

struct Finding {
    Kind kind = Kind::Healthy;
    float value = 0, value2 = 0, freq = 0;
};

struct Diagnosis {
    bool valid = false, notEnough = false;
    Profile mix;
    std::array<float, kBands> target {};          // the curve aimed at (genre or reference), same scale
    dsp::EngineParams proposal;                   // complete settings
    float targetLufs = -14, targetTp = -1;
    float resultLufs = -200, resultTp = -200, resultGrAvg = 0, resultGrMax = 0, resultPlr = 0;
    std::vector<Finding> findings;
};

using Progress = std::function<void(float)>;     // 0..1, called from the analysis thread

// measures one song (used for the mix and for the reference file)
Profile measure(const float* l, const float* r, int n, double sr);

// full diagnosis; `current` keeps what the assistant does not decide (monitoring, dither...)
Diagnosis analyse(const float* l, const float* r, int n, double sr, Genre genre, Target target,
                  const Profile* reference, const dsp::EngineParams& current, const Progress& progress = {});

// loudness of the chain output for a given drive (used by the search, exposed for tests)
float simulateLoudness(const float* l, const float* r, int n, double sr, const dsp::EngineParams& p,
                       float* grAvg = nullptr, float* grMax = nullptr, float* tp = nullptr);

} // namespace mbaawka::assist
