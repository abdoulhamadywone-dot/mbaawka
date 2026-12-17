// MBAAWKA — the plates under the screen (Correction, Dynamique, Stéréo, Chaleur, Sortie), the
// loudness meters and the Assistant Perfect.
#pragma once
#include "Style.h"
#include "../plugin/PluginProcessor.h"

namespace mbaawka::ui {

// a combo box with its caption, bound to a choice parameter
struct Choice {
    juce::Label caption;
    juce::ComboBox box;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> att;
    void attach(juce::Component& parent, juce::AudioProcessorValueTreeState& st, const juce::String& id, int items);
    void setBounds(int x, int y, int w);
};

// an on/off switch bound to a bool parameter
struct Switch {
    juce::ToggleButton button;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> att;
    void attach(juce::Component& parent, juce::AudioProcessorValueTreeState& st, const juce::String& id, const char* style = "power");
};

// a plate with a title, an eyebrow and (optionally) a power switch on its title bar
class ModulePanel : public juce::Component {
public:
    ModulePanel(MbaawkaProcessor& p, const juce::String& powerParam);
    void paint(juce::Graphics&) override;
    void resized() override;
    virtual void refreshText() = 0;
    virtual void layout() = 0;
protected:
    void knob(Knob& k, const juce::String& id, std::function<juce::String(double)> fmt);
    MbaawkaProcessor& proc;
    juce::String title, eyebrow;
    juce::String powerId;
    Switch power;
    static constexpr int kTitleH = 30;
};

class CorrectionPanel : public ModulePanel {
public:
    explicit CorrectionPanel(MbaawkaProcessor& p);
    void refreshText() override;
    void layout() override;
private:
    Knob low { Knob::Big }, lm { Knob::Big }, hm { Knob::Big }, air { Knob::Big }, tilt { Knob::Big };
    Knob lowF { Knob::Small }, lmF { Knob::Small }, lmQ { Knob::Small }, hmF { Knob::Small }, hmQ { Knob::Small }, airF { Knob::Small }, subF { Knob::Small };
    Choice lowP, lmP, hmP, airP;
    Switch subOn;
};

class DynamicsPanel : public ModulePanel {
public:
    explicit DynamicsPanel(MbaawkaProcessor& p);
    void refreshText() override;
    void layout() override;
    void paint(juce::Graphics&) override;
private:
    Switch glueOn, lowOn, highOn;
    Knob thr { Knob::Big }, makeup { Knob::Small }, mix { Knob::Small };
    Choice ratio, attack, release, sc;
    Knob lowF { Knob::Small }, lowT { Knob::Small }, highF { Knob::Small }, highT { Knob::Small };
};

class StereoPanel : public ModulePanel {
public:
    explicit StereoPanel(MbaawkaProcessor& p);
    void refreshText() override;
    void layout() override;
private:
    Knob width { Knob::Big }, monoF { Knob::Small };
    Switch monoOn;
};

class WarmthPanel : public ModulePanel {
public:
    explicit WarmthPanel(MbaawkaProcessor& p);
    void refreshText() override;
    void layout() override;
private:
    Knob amount { Knob::Big };
    Choice type;
};

class OutputPanel : public ModulePanel {
public:
    explicit OutputPanel(MbaawkaProcessor& p);
    void refreshText() override;
    void layout() override;
private:
    Knob drive { Knob::Big }, ceiling { Knob::Big }, clip { Knob::Big }, input { Knob::Small }, release { Knob::Small };
    Choice character, dither;
    Switch clipOn;
};

class LoudnessPanel : public juce::Component {
public:
    explicit LoudnessPanel(MbaawkaProcessor& p);
    void paint(juce::Graphics&) override;
    void resized() override;
    void refreshText();
    void refreshState();
private:
    MbaawkaProcessor& proc;
    Choice target;
    juce::TextButton reset;
    float gr[5] {}, grShown[5] {};
    float tpRecent = 0;
};

class AssistantPanel : public juce::Component {
public:
    explicit AssistantPanel(MbaawkaProcessor& p);
    void paint(juce::Graphics&) override;
    void resized() override;
    void refreshText();
    void refreshState();
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
private:
    juce::String statusText() const;
    juce::StringArray findingLines() const;
    void chooseReference();
    MbaawkaProcessor& proc;
    Choice genre;
    Knob intensity { Knob::Small };
    juce::TextButton analyse, undo, refLoad, refClear { juce::String::fromUTF8("✕") };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> textArea, refArea, progressArea;
    int lastSerial = -1, lastRefSerial = -1, scroll = 0;
    MbaawkaProcessor::AssistantState lastState = MbaawkaProcessor::AssistantState::Idle;
    float lastProgress = -1;
};

} // namespace mbaawka::ui
