// MBAAWKA — editor. Everything is laid out on a 1200 x 760 design surface, scaled as a whole.
#pragma once
#include "PluginProcessor.h"
#include "../ui/Displays.h"
#include "../ui/Panels.h"
#include "../core/Updater.h"

class MbaawkaContent : public juce::Component {
public:
    static constexpr int kW = 1200, kH = 760;
    explicit MbaawkaContent(MbaawkaProcessor& p);
    void paint(juce::Graphics&) override;
    void resized() override;
    void tick();
    void refreshText();
    std::function<void()> onSizeMenu;
    void checkUpdatesOnOpen();
private:
    void refreshUpdate();
    void showUpdateMenu();
    juce::String warning() const;
    juce::SharedResourcePointer<Updater> updater;
    juce::TextButton updBtn;
    MbaawkaProcessor& proc;
    mbaawka::ui::MainDisplay display;
    mbaawka::ui::LoudnessPanel loudness;
    mbaawka::ui::AssistantPanel assistant;
    mbaawka::ui::CorrectionPanel correction;
    mbaawka::ui::DynamicsPanel dynamics;
    mbaawka::ui::StereoPanel stereo;
    mbaawka::ui::WarmthPanel warmth;
    mbaawka::ui::OutputPanel output;
    juce::TextButton prevBtn { "<" }, nextBtn { ">" }, aBtn { "A" }, bBtn { "B" }, copyBtn, sizeBtn;
    juce::ComboBox presetBox, langBox, analyserBox;
    std::array<juce::ToggleButton, 3> tabs;
    juce::ToggleButton compareBtn, deltaBtn, monoBtn, refBtn;
    float inDb = -100, outDb = -100;
    juce::String lastWarning;
    int tickCount = 0;
    bool firstPaintNoted = false;
};

class MbaawkaEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit MbaawkaEditor(MbaawkaProcessor&);
    ~MbaawkaEditor() override;
    void paint(juce::Graphics& g) override { g.fillAll(mbaawka::ui::colours::bg); }
    void resized() override;
    void parentHierarchyChanged() override;
    void refreshText() { content.refreshText(); }
private:
    void timerCallback() override;
    void setScale(float s);
    MbaawkaProcessor& proc;
    mbaawka::ui::LookAndFeel lnf;
    MbaawkaContent content;
    juce::TooltipWindow tooltips { this, 650 };
    juce::ComponentBoundsConstrainer constrainer;
    bool constructed = false;
};
