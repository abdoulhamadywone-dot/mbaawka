// MBAAWKA — the mastering chain.
//
//   input ─► CORRECTION (mid/side) ─► DYNAMIQUE ─► STÉRÉO ─► CHALEUR ─► PUISSANCE ─► clipper 4x ─► limiter true peak ─► dither ─► output
//            coupe-sub, basses, bas-médium,   glue, graves      basses mono,  tape / tube /   drive      shaves peaks   look-ahead,          16 / 24 bits
//            haut-médium, air, pente          et aigus          largeur       console                                plafond dBTP
//
// Loudness is measured at the input and at the output (BS.1770-4). "Comparer" plays the input at the
// same loudness as the master, so the comparison is about the sound and not about the volume.
// "Delta" plays what the clipper and the limiter take away.
#pragma once
#include "Svf.h"
#include "Loudness.h"
#include "Limiter.h"
#include "Dynamics.h"
#include "MasterColour.h"
#include <atomic>
#include <array>
#include <vector>

namespace mbaawka::dsp {

enum Place { kPlaceStereo = 0, kPlaceMid, kPlaceSide, kNumPlaces };
enum ListenMode { kListenMaster = 0, kListenCompare, kListenDelta, kNumListen };
enum DitherMode { kDitherOff = 0, kDither24, kDither16, kNumDither };

struct EngineParams {
    float inputDb = 0.0f;
    // CORRECTION
    bool eqOn = true;
    bool subOn = true;  float subFreq = 25.0f;
    float lowGain = 0.0f, lowFreq = 90.0f;                 int lowPlace = kPlaceStereo;
    float lmGain = 0.0f, lmFreq = 300.0f, lmQ = 0.9f;      int lmPlace = kPlaceStereo;
    float hmGain = 0.0f, hmFreq = 3000.0f, hmQ = 0.9f;     int hmPlace = kPlaceStereo;
    float airGain = 0.0f, airFreq = 12000.0f;              int airPlace = kPlaceStereo;
    float tilt = 0.0f;           // dB from 20 Hz to 20 kHz, turning around 1 kHz
    // DYNAMIQUE
    bool dynOn = true;
    bool glueOn = true; float glueThr = -14.0f, glueRatio = 2.0f, glueAttack = 10.0f, glueRelease = 0.0f,
                              glueMakeup = 0.0f, glueMix = 1.0f, glueSc = 90.0f;
    bool lowCtlOn = false;  float lowCtlFreq = 120.0f, lowCtlThr = -20.0f;
    bool highCtlOn = false; float highCtlFreq = 4500.0f, highCtlThr = -32.0f;
    // STÉRÉO
    bool stereoOn = true; float width = 1.0f; bool monoBassOn = true; float monoBassFreq = 110.0f;
    // CHALEUR
    bool colourOn = false; float colour = 0.3f; int colourChar = kTape;
    // SORTIE
    float driveDb = 0.0f; bool clipOn = true; float clip = 0.4f; float ceilingDb = -1.0f;
    int limChar = kLimTransparent; float limRelease = 0.0f; int dither = kDitherOff;
    // écoute
    int listen = kListenMaster; bool mono = false;
};

struct Telemetry {
    std::atomic<float> glueGr { 0 }, lowGr { 0 }, highGr { 0 }, clipDb { 0 }, limGr { 0 };
    std::atomic<float> outM { -200 }, outS { -200 }, outI { -200 }, outLra { 0 }, outTp { 0 }, outTpRecent { 0 };
    std::atomic<float> inM { -200 }, inS { -200 }, inI { -200 }, inTp { 0 };
    std::atomic<float> corr { 1 }, widthDb { -60 }, matchDb { 0 };
    std::atomic<float> outSeconds { 0 };
};

// 10 values a second for the history graph (single writer: the audio thread)
struct History {
    static constexpr int kSize = 4096;
    std::array<float, kSize> m {}, s {}, in {};
    std::atomic<int> count { 0 };
    void push(float mv, float sv, float iv) {
        const int c = count.load(std::memory_order_relaxed);
        m[(size_t) (c % kSize)] = mv; s[(size_t) (c % kSize)] = sv; in[(size_t) (c % kSize)] = iv;
        count.store(c + 1, std::memory_order_release);
    }
    void clear() { count.store(0); }
};

class MasterEngine {
public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    int latency() const { return latencySamples; }
    // l and r in place (r may equal l: then the engine works in mono)
    void process(float* l, float* r, int n, const EngineParams& p);
    void requestMeterReset() { meterResetPending.store(true); }

    Telemetry tele;
    History history;
    // offline use (assistant): direct access, never from another thread while processing
    LoudnessMeter& outputMeter() { return outMeter; }
    LoudnessMeter& inputMeter() { return inMeter; }
    double sampleRate() const { return sr; }

    // exact response of the correction EQ (mid or side) for the display
    static double eqResponseDb(const EngineParams& p, double f, double sr, bool side);

private:
    struct Band {
        SvfKind kind = SvfKind::Bell;
        float f = 1000, gM = 0, gS = 0, q = 0.7071f;
        float tf = 1000, tgM = 0, tgS = 0, tq = 0.7071f;
        SvfCoeffs cM, cS;
        SvfState sM, sS;
        bool activeM = false, activeS = false;
    };
    void updateTargets(const EngineParams& p);
    void smoothStep();                      // once every kSub samples
    void snapAll();
    void designTilt(float tiltDb);
    void designSub(float f);
    void designMonoBass(float f);
    void publishMeters();

    static constexpr int kSub = 32;
    double sr = 48000.0;
    int latencySamples = 0, outStageLatency = 0;
    float subA = 0.1f;                      // smoothing per sub-block

    // correction
    std::array<Band, 4> bands;
    float tiltNow = 0, tiltTarget = 0;
    std::array<SvfCoeffs, 5> tiltC {};
    std::array<SvfState, 5> tiltM {}, tiltS {};
    bool tiltActive = false;
    float subF = 25, subFT = 25;
    std::array<SvfCoeffs, 2> subC {};
    std::array<SvfState, 2> subM {}, subS {};
    float subWet = 1, subWetT = 1, eqWet = 1, eqWetT = 1;
    // dynamics
    GlueCompressor glue;
    DynamicShelf lowCtl, highCtl;
    // stereo
    float monoF = 110, monoFT = 110, monoWet = 1, monoWetT = 1, width = 1, widthT = 1;
    std::array<SvfCoeffs, 2> monoC {};
    std::array<SvfState, 2> monoS {};
    // colour
    ColourStage colour;
    // output
    float drive = 1, driveT = 1, inGain = 1, inGainT = 1;
    SoftClipper4x clipper;
    float clipWet = 0, clipWetT = 0, clipThr = 1, clipThrT = 1;
    std::vector<float> clipDry[2]; int clipDryPos = 0;
    TruePeakLimiter limiter;
    int lastLimChar = -1; float lastLimRel = -1, lastCeiling = 99;
    std::vector<float> deltaDly[2]; int deltaPos = 0;
    std::vector<float> inDly[2]; int inPos = 0;
    std::array<float, kNumListen> lw { 1, 0, 0 }, lwTarget { 1, 0, 0 };
    float monoW = 0, monoWTarget = 0;
    bool snapPending = true;
    unsigned int rng = 0x2545F491u;

    // meters
    LoudnessMeter inMeter, outMeter;
    int lastOutBlocks = 0;
    float matchDb = 0;
    double cLR = 0, cLL = 0, cRR = 0, eM = 0, eS = 0; int cN = 0;
    float clipPkIn = 0, clipPkOut = 0, limGrMax = 0;
    std::atomic<bool> meterResetPending { false };
    int subCounter = 0;
};

} // namespace mbaawka::dsp
