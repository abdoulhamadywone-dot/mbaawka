// MBAAWKA — suite de mastering. Made By Diagnostic Music (Khus)
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../core/Params.h"
#include "../dsp/MasterEngine.h"
#include "../assistant/MasterDoctor.h"
#include <atomic>
#include <memory>
#include <mutex>

// Lock-free single-producer / single-consumer sample ring for the displays
struct SampleRing {
    explicit SampleRing(int size = 1 << 15) : fifo(size), data((size_t) size, 0.0f) {}
    void push(const float* x, int n) {
        int s1, n1, s2, n2;
        fifo.prepareToWrite(n, s1, n1, s2, n2);
        if (n1 > 0) std::copy(x, x + n1, data.begin() + s1);
        if (n2 > 0) std::copy(x + n1, x + n1 + n2, data.begin() + s2);
        fifo.finishedWrite(n1 + n2);
    }
    int pull(float* out, int maxN) {
        int s1, n1, s2, n2;
        fifo.prepareToRead(maxN, s1, n1, s2, n2);
        if (n1 > 0) std::copy(data.begin() + s1, data.begin() + s1 + n1, out);
        if (n2 > 0) std::copy(data.begin() + s2, data.begin() + s2 + n2, out + n1);
        fifo.finishedRead(n1 + n2);
        return n1 + n2;
    }
    juce::AbstractFifo fifo;
    std::vector<float> data;
};

// the reference song, decoded once (16-bit in memory: a 6 minute song takes about 60 MB)
struct ReferenceData {
    std::vector<juce::int16> l, r;
    double rate = 44100.0;
    float scale = 1.0f / 32767.0f;
    juce::String name, path;
    mbaawka::assist::Profile profile;
    int length() const { return (int) l.size(); }
};

class MbaawkaProcessor : public juce::AudioProcessor,
                         private juce::AsyncUpdater,
                         private juce::AudioProcessorValueTreeState::Listener {
public:
    MbaawkaProcessor();
    ~MbaawkaProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "MBAAWKA"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.1; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;

    // ------------------------------------------------------------ UI services
    SampleRing preRing, postRing, scopeRing { 1 << 14 };
    std::atomic<float> inPeak { 0.0f }, outPeak { 0.0f };
    mbaawka::dsp::MasterEngine& engine() { return eng; }
    double currentSampleRate() const { return sampleRateNow.load(); }
    mbaawka::dsp::EngineParams currentParams() const;
    void resetMeters() { eng.requestMeterReset(); }

    // monitoring: never saved, so a project always opens on the master
    std::atomic<int> listenMode { mbaawka::dsp::kListenMaster };
    std::atomic<bool> monoListen { false }, refListen { false };

    // Assistant Perfect
    enum class AssistantState { Idle, Listening, Analysing, Done, NotEnough };
    void startAssistant();
    void finishListeningNow();          // analyse what has been heard so far (at least 10 s)
    void cancelAssistant();
    AssistantState assistantState() const { return assistState.load(); }
    float heardSeconds() const;
    float listenTargetSeconds() const { return kListenSeconds; }
    float analysisProgress() const { return analysisProg.load(); }
    mbaawka::assist::Diagnosis lastDiagnosis() const { std::lock_guard<std::mutex> l(diagLock); return diagnosis; }
    bool hasDiagnosis() const { return diagApplied.load(); }
    bool canUndoAssistant() const { return undoState.isValid(); }
    void undoAssistant();
    std::atomic<int> diagnosisSerial { 0 };
    static constexpr float kListenSeconds = 40.0f, kMinSeconds = 10.0f;

    // reference song
    enum class RefState { None, Loading, Ready, Failed };
    void loadReference(const juce::File& f);
    void clearReference();
    RefState referenceState() const { return refState.load(); }
    juce::String referenceName() const;
    juce::String referencePath() const;
    mbaawka::assist::Profile referenceProfile() const;
    float referenceGainDb() const { return refGainDb.load(); }
    std::atomic<int> referenceSerial { 0 };
    static juce::String supportedReferenceFormats();

    // A / B comparison
    int abSlot() const { return activeSlot; }
    void selectSlot(int slot);
    void copyToOtherSlot();

    // editor settings saved with the project
    float uiScale = 0.85f;
    int displayMode = 0;      // 0 volume, 1 spectre, 2 stéréo
    int analyserMode = 2;     // 0 off, 1 after, 2 before + after

private:
    void handleAsyncUpdate() override;
    void parameterChanged(const juce::String& id, float v) override;
    void applyDiagnosis(const mbaawka::assist::Diagnosis& d, float intensity);
    void runAnalysis();
    void renderReference(float* l, float* r, int n, const juce::AudioPlayHead::PositionInfo* pos);

    mbaawka::dsp::MasterEngine eng;
    std::atomic<double> sampleRateNow { 48000.0 };
    std::vector<float> scratchPre, scratchPost, scratchScope, refL, refR, refInL, refInR;
    int currentProgram = 0;

    // capture for the assistant
    std::vector<float> capL, capR;
    std::atomic<int> captureWrite { 0 }, captureTarget { 0 };
    std::atomic<AssistantState> assistState { AssistantState::Idle };
    std::atomic<bool> analysisRunning { false };
    std::atomic<bool> prepared { false }, firstBlockNoted { false };
    std::atomic<float> analysisProg { 0.0f };
    juce::ThreadPool pool { 1 };
    mutable std::mutex diagLock;
    mbaawka::assist::Diagnosis diagnosis;
    std::atomic<bool> diagApplied { false }, pendingApply { false }, pendingReapply { false };
    juce::ValueTree undoState;
    bool applyingDiagnosis = false;

    // reference
    std::shared_ptr<ReferenceData> ref;                 // swapped under refLock
    juce::SpinLock refLock;
    std::atomic<RefState> refState { RefState::None };
    std::atomic<float> refGainDb { 0.0f };
    juce::LagrangeInterpolator refInterp[2];
    double refPos = 0.0, lastHostTime = -1.0;
    float refW = 0.0f;
    juce::String pendingRefPath;

    std::array<juce::ValueTree, 2> slots;
    int activeSlot = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MbaawkaProcessor)
};
