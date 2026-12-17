#include "Panels.h"
#include "../core/Lang.h"

namespace mbaawka::ui {

using namespace mbaawka::lang;
using AS = MbaawkaProcessor::AssistantState;

namespace {
juce::String fmtDb(double v) { return (v > 0.05 ? "+" : "") + juce::String(v, 1) + " dB"; }
juce::String fmtHz(double v) { return lang::hz((float) v); }
juce::String fmtQ(double v) { return "Q " + juce::String(v, 2); }
juce::String fmtQShort(double v) { return juce::String(v, 1); }
juce::String fmtHzShort(double v) { return v >= 1000.0 ? juce::String(v / 1000.0, v >= 9950.0 ? 0 : 1) + "k" : juce::String(juce::roundToInt(v)); }
juce::String fmtPct(double v) { return juce::String(juce::roundToInt(v)) + " %"; }
juce::String sgn(float v, int dec = 1) { return (v > 0.05f ? "+" : "") + juce::String(v, dec); }

juce::String targetName(int t) { return tr((T) ((int) T::T0 + juce::jlimit(0, 10, t))); }
}

// ============================================================================ helpers
void Choice::attach(juce::Component& parent, juce::AudioProcessorValueTreeState& st, const juce::String& id, int items) {
    for (int i = 0; i < items; ++i) box.addItem("-", i + 1);
    att = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(st, id, box);
    caption.setFont(font(10.5f));
    caption.setColour(juce::Label::textColourId, colours::dim);
    caption.setJustificationType(juce::Justification::centredLeft);
    caption.setInterceptsMouseClicks(false, false);
    parent.addAndMakeVisible(caption);
    parent.addAndMakeVisible(box);
}

void Choice::setBounds(int x, int y, int w) {
    caption.setBounds(x, y, w, 13);
    box.setBounds(x, y + 13, w, 21);
}

void Switch::attach(juce::Component& parent, juce::AudioProcessorValueTreeState& st, const juce::String& id, const char* style) {
    button.getProperties().set("style", style);
    att = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(st, id, button);
    parent.addAndMakeVisible(button);
}

// ============================================================================ module plates
ModulePanel::ModulePanel(MbaawkaProcessor& p, const juce::String& powerParam) : proc(p), powerId(powerParam) {
    if (powerId.isNotEmpty()) power.attach(*this, proc.apvts, powerId);
}

void ModulePanel::knob(Knob& k, const juce::String& id, std::function<juce::String(double)> fmt) {
    addAndMakeVisible(k);
    k.attach(proc.apvts, id);
    k.slider.textFromValueFunction = std::move(fmt);
    k.slider.updateText();
}

void ModulePanel::paint(juce::Graphics& g) {
    const bool on = powerId.isEmpty() || proc.apvts.getRawParameterValue(powerId)->load() > 0.5f;
    drawPlate(g, getLocalBounds().toFloat(), title, {}, kTitleH, (float) getX() * 0.01f, false);
    if (eyebrow.isNotEmpty()) {   // drawn here so it never runs under the power switch
        const int titleW = juce::roundToInt(juce::GlyphArrangement::getStringWidth(font(14.0f, true), title)) + 34;
        const int right = getWidth() - (powerId.isNotEmpty() ? 54 : 16);
        g.setColour(juce::Colour(0xffb4ad9e).withAlpha(0.85f));
        g.setFont(spaced(9.5f, 0.11f));
        g.drawFittedText(eyebrow, titleW, 0, right - titleW, kTitleH, juce::Justification::centredRight, 1, 0.8f);
    }
    if (! on) {
        g.setColour(colours::bg.withAlpha(0.35f));
        g.fillRoundedRectangle(getLocalBounds().toFloat().withTrimmedTop((float) kTitleH).reduced(2.0f), 9.0f);
    }
}

void ModulePanel::resized() {
    if (powerId.isNotEmpty()) power.button.setBounds(getWidth() - 44, 7, 34, 17);
    layout();
}

// ---------------------------------------------------------------- CORRECTION
CorrectionPanel::CorrectionPanel(MbaawkaProcessor& p) : ModulePanel(p, params::kEqOn) {
    knob(low, params::kLowGain, fmtDb);
    knob(lm, params::kLmGain, fmtDb);
    knob(hm, params::kHmGain, fmtDb);
    knob(air, params::kAirGain, fmtDb);
    knob(tilt, params::kTilt, fmtDb);
    knob(lowF, params::kLowFreq, fmtHz);
    knob(lmF, params::kLmFreq, fmtHzShort);
    knob(lmQ, params::kLmQ, fmtQShort);
    knob(hmF, params::kHmFreq, fmtHzShort);
    knob(hmQ, params::kHmQ, fmtQShort);
    knob(airF, params::kAirFreq, fmtHz);
    knob(subF, params::kSubFreq, fmtHz);
    lowP.attach(*this, proc.apvts, params::kLowPlace, 3);
    lmP.attach(*this, proc.apvts, params::kLmPlace, 3);
    hmP.attach(*this, proc.apvts, params::kHmPlace, 3);
    airP.attach(*this, proc.apvts, params::kAirPlace, 3);
    subOn.attach(*this, proc.apvts, params::kSubOn);
    for (auto* k : { &tilt, &tilt }) k->slider.setColour(juce::Slider::rotarySliderFillColourId, colours::teal);
    refreshText();
}

void CorrectionPanel::refreshText() {
    title = tr(T::Correction);
    eyebrow = tr(T::CorrectionEyebrow);
    low.setName(tr(T::Lows)); low.setHint(tr(T::LowsHint));
    lm.setName(tr(T::LowMids)); lm.setHint(tr(T::LowMidsHint));
    hm.setName(tr(T::HighMids)); hm.setHint(tr(T::HighMidsHint));
    air.setName(tr(T::Air)); air.setHint(tr(T::AirHint));
    tilt.setName(tr(T::Tilt)); tilt.setHint(tr(T::TiltHint));
    for (auto* k : { &lowF, &lmF, &hmF, &airF }) { k->setName(tr(T::Freq)); }
    lowF.setHint(tr(T::LowsHint)); lmF.setHint(tr(T::LowMidsHint)); hmF.setHint(tr(T::HighMidsHint)); airF.setHint(tr(T::AirHint));
    lmQ.setName(tr(T::Q)); hmQ.setName(tr(T::Q));
    subF.setName(tr(T::SubCut)); subF.setHint(tr(T::SubCutHint));
    subOn.button.setTooltip(tr(T::SubCutHint));
    for (auto* c : { &lowP, &lmP, &hmP, &airP }) {
        relabel(c->box, { tr(T::PStereo), tr(T::PMid), tr(T::PSide) });
        c->box.setTooltip(tr(T::PlaceHint));
    }
    power.button.setTooltip(tr(T::ModuleHint));
    repaint();
}

void CorrectionPanel::layout() {
    const int x0 = 10, cw = (getWidth() - 20) / 5;
    Knob* big[] = { &low, &lm, &hm, &air, &tilt };
    for (int i = 0; i < 5; ++i) big[i]->setBounds(x0 + i * cw, 36, cw, 92);
    lowF.setBounds(x0, 134, cw, 66);
    lmF.setBounds(x0 + cw, 134, cw / 2 + 2, 66);
    lmQ.setBounds(x0 + cw + cw / 2 - 2, 134, cw / 2 + 2, 66);
    hmF.setBounds(x0 + 2 * cw, 134, cw / 2 + 2, 66);
    hmQ.setBounds(x0 + 2 * cw + cw / 2 - 2, 134, cw / 2 + 2, 66);
    airF.setBounds(x0 + 3 * cw, 134, cw, 66);
    subF.setBounds(x0 + 4 * cw, 134, cw, 66);
    Choice* pl[] = { &lowP, &lmP, &hmP, &airP };
    for (int i = 0; i < 4; ++i) { pl[i]->caption.setVisible(false); pl[i]->box.setBounds(x0 + i * cw + 4, 210, cw - 8, 21); }
    subOn.button.setBounds(x0 + 4 * cw + cw / 2 - 17, 212, 34, 17);
}

// ---------------------------------------------------------------- DYNAMIQUE
DynamicsPanel::DynamicsPanel(MbaawkaProcessor& p) : ModulePanel(p, params::kDynOn) {
    glueOn.attach(*this, proc.apvts, params::kGlueOn, "chip");
    lowOn.attach(*this, proc.apvts, params::kLowCtlOn, "chip");
    highOn.attach(*this, proc.apvts, params::kHighCtlOn, "chip");
    glueOn.button.getProperties().set("colour", (juce::int64) colours::accent.getARGB());
    knob(thr, params::kGlueThr, fmtDb);
    knob(makeup, params::kGlueMakeup, fmtDb);
    knob(mix, params::kGlueMix, fmtPct);
    knob(lowF, params::kLowCtlFreq, fmtHz);
    knob(lowT, params::kLowCtlThr, fmtDb);
    knob(highF, params::kHighCtlFreq, fmtHz);
    knob(highT, params::kHighCtlThr, fmtDb);
    ratio.attach(*this, proc.apvts, params::kGlueRatio, 4);
    attack.attach(*this, proc.apvts, params::kGlueAttack, 6);
    release.attach(*this, proc.apvts, params::kGlueRelease, 5);
    sc.attach(*this, proc.apvts, params::kGlueSc, 4);
    relabel(ratio.box, { "1.5:1", "2:1", "3:1", "4:1" });
    relabel(attack.box, { "0.1 ms", "0.3 ms", "1 ms", "3 ms", "10 ms", "30 ms" });
    relabel(sc.box, { "Off", "60 Hz", "90 Hz", "150 Hz" });
    refreshText();
}

void DynamicsPanel::refreshText() {
    title = tr(T::Dynamics);
    eyebrow = tr(T::DynamicsEyebrow);
    glueOn.button.setButtonText(tr(T::Glue)); glueOn.button.setTooltip(tr(T::GlueHint));
    lowOn.button.setButtonText(tr(T::LowCtl)); lowOn.button.setTooltip(tr(T::LowCtlHint));
    highOn.button.setButtonText(tr(T::HighCtl)); highOn.button.setTooltip(tr(T::HighCtlHint));
    thr.setName(tr(T::Threshold)); thr.setHint(tr(T::GlueHint));
    makeup.setName(tr(T::Makeup));
    mix.setName(tr(T::Mix)); mix.setHint(tr(T::MixHint));
    lowF.setName(tr(T::Freq)); lowT.setName(tr(T::Threshold)); lowF.setHint(tr(T::LowCtlHint)); lowT.setHint(tr(T::LowCtlHint));
    highF.setName(tr(T::Freq)); highT.setName(tr(T::Threshold)); highF.setHint(tr(T::HighCtlHint)); highT.setHint(tr(T::HighCtlHint));
    ratio.caption.setText(tr(T::Ratio), juce::dontSendNotification);
    attack.caption.setText(tr(T::Attack), juce::dontSendNotification); attack.box.setTooltip(tr(T::AttackHint));
    release.caption.setText(tr(T::Release), juce::dontSendNotification); release.box.setTooltip(tr(T::ReleaseHint));
    sc.caption.setText(tr(T::ScFilter), juce::dontSendNotification); sc.box.setTooltip(tr(T::ScFilterHint));
    relabel(release.box, { "0.1 s", "0.3 s", "0.6 s", "1.2 s", tr(T::Auto) });
    power.button.setTooltip(tr(T::ModuleHint));
    repaint();
}

void DynamicsPanel::layout() {
    glueOn.button.setBounds(12, 38, 96, 22);
    thr.setBounds(10, 64, 82, 92);
    makeup.setBounds(92, 64, 56, 70);
    mix.setBounds(146, 64, 56, 70);
    const int cx = 208, cw = getWidth() - cx - 12;
    ratio.setBounds(cx, 36, cw);
    attack.setBounds(cx, 74, cw);
    release.setBounds(cx, 112, cw);
    sc.setBounds(cx, 150, cw);
    const int bw = (getWidth() - 30) / 2;
    lowOn.button.setBounds(12, 196, bw, 22);
    highOn.button.setBounds(18 + bw, 196, bw, 22);
    lowF.setBounds(12, 222, bw / 2, 64);
    lowT.setBounds(12 + bw / 2, 222, bw / 2, 64);
    highF.setBounds(18 + bw, 222, bw / 2, 64);
    highT.setBounds(18 + bw + bw / 2, 222, bw / 2, 64);
}

void DynamicsPanel::paint(juce::Graphics& g) {
    ModulePanel::paint(g);
    g.setColour(juce::Colours::black.withAlpha(0.35f));
    g.drawHorizontalLine(189, 12.0f, (float) getWidth() - 12.0f);
    g.setColour(juce::Colours::white.withAlpha(0.05f));
    g.drawHorizontalLine(190, 12.0f, (float) getWidth() - 12.0f);
}

// ---------------------------------------------------------------- STÉRÉO
StereoPanel::StereoPanel(MbaawkaProcessor& p) : ModulePanel(p, params::kStereoOn) {
    knob(width, params::kWidth, fmtPct);
    knob(monoF, params::kMonoBassFreq, fmtHz);
    monoOn.attach(*this, proc.apvts, params::kMonoBassOn, "chip");
    width.slider.setColour(juce::Slider::rotarySliderFillColourId, colours::teal);
    refreshText();
}
void StereoPanel::refreshText() {
    title = tr(T::Stereo); eyebrow = {};
    width.setName(tr(T::Width)); width.setHint(tr(T::WidthHint));
    monoF.setName(tr(T::Freq)); monoF.setHint(tr(T::MonoBassHint));
    monoOn.button.setButtonText(tr(T::MonoBass)); monoOn.button.setTooltip(tr(T::MonoBassHint));
    power.button.setTooltip(tr(T::ModuleHint));
    repaint();
}
void StereoPanel::layout() {
    width.setBounds(6, 34, 80, 96);
    monoOn.button.setBounds(88, 38, getWidth() - 96, 22);
    monoF.setBounds(90, 64, getWidth() - 98, 66);
}

// ---------------------------------------------------------------- CHALEUR
WarmthPanel::WarmthPanel(MbaawkaProcessor& p) : ModulePanel(p, params::kColourOn) {
    knob(amount, params::kColour, fmtPct);
    type.attach(*this, proc.apvts, params::kColourChar, 3);
    amount.slider.setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(0xfff08a4b));
    refreshText();
}
void WarmthPanel::refreshText() {
    title = tr(T::Warmth); eyebrow = {};
    amount.setName(tr(T::Amount)); amount.setHint(tr(T::WarmthHint));
    relabel(type.box, { tr(T::CTape), tr(T::CTube), tr(T::CConsole) });
    type.box.setTooltip(tr(T::WarmthHint));
    type.caption.setText({}, juce::dontSendNotification);
    power.button.setTooltip(tr(T::ModuleHint));
    repaint();
}
void WarmthPanel::layout() {
    amount.setBounds(6, 34, 80, 96);
    type.setBounds(90, 58, getWidth() - 100);
}

// ---------------------------------------------------------------- SORTIE
OutputPanel::OutputPanel(MbaawkaProcessor& p) : ModulePanel(p, {}) {
    knob(drive, params::kDrive, fmtDb);
    knob(ceiling, params::kCeiling, [](double v) { return juce::String(v, 1) + " dBTP"; });
    knob(clip, params::kClip, fmtPct);
    knob(input, params::kInput, fmtDb);
    knob(release, params::kLimRelease, [](double v) { return v < 1.0 ? tr(T::Auto) : juce::String(juce::roundToInt(v)) + " ms"; });
    character.attach(*this, proc.apvts, params::kLimChar, 3);
    dither.attach(*this, proc.apvts, params::kDither, 3);
    clipOn.attach(*this, proc.apvts, params::kClipOn, "chip");
    clipOn.button.getProperties().set("colour", (juce::int64) colours::accent.getARGB());
    drive.slider.setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(0xffffc061));
    ceiling.slider.setColour(juce::Slider::rotarySliderFillColourId, colours::teal);
    refreshText();
}
void OutputPanel::refreshText() {
    title = tr(T::Output); eyebrow = tr(T::OutputEyebrow);
    drive.setName(tr(T::Drive)); drive.setHint(tr(T::DriveHint));
    ceiling.setName(tr(T::Ceiling)); ceiling.setHint(tr(T::CeilingHint));
    clip.setName(tr(T::Clipper)); clip.setHint(tr(T::ClipperHint));
    input.setName(tr(T::Input)); input.setHint(tr(T::InputHint));
    release.setName(tr(T::LimRelease)); release.setHint(tr(T::LimReleaseHint));
    release.slider.updateText();
    character.caption.setText(tr(T::Character), juce::dontSendNotification); character.box.setTooltip(tr(T::CharacterHint));
    dither.caption.setText(tr(T::Dither), juce::dontSendNotification); dither.box.setTooltip(tr(T::DitherHint));
    relabel(character.box, { tr(T::LTransparent), tr(T::LPunch), tr(T::LLoud) });
    relabel(dither.box, { tr(T::DOff), tr(T::D24), tr(T::D16) });
    clipOn.button.setButtonText(tr(T::Clipper)); clipOn.button.setTooltip(tr(T::ClipperHint));
    repaint();
}
void OutputPanel::layout() {
    drive.setBounds(8, 36, 110, 120);
    ceiling.setBounds(118, 44, 82, 92);
    clip.setBounds(200, 44, 80, 92);
    clipOn.button.setBounds(204, 140, 74, 20);
    input.setBounds(10, 170, 62, 66);
    release.setBounds(74, 170, 62, 66);
    character.setBounds(146, 168, getWidth() - 158);
    dither.setBounds(146, 206, getWidth() - 158);
}

// ============================================================================ loudness meters
LoudnessPanel::LoudnessPanel(MbaawkaProcessor& p) : proc(p) {
    target.attach(*this, proc.apvts, params::kTarget, (int) assist::Target::kCount);
    reset.onClick = [this] { proc.resetMeters(); };
    reset.getProperties().set("fontSize", 11.0f);
    addAndMakeVisible(reset);
    refreshText();
}

void LoudnessPanel::refreshText() {
    juce::StringArray names;
    for (int i = 0; i < (int) assist::Target::kCount; ++i) {
        const auto spec = assist::targetSpec((assist::Target) i, -14.0f);
        names.add(targetName(i) + (i == (int) assist::Target::Reference ? juce::String() : "  " + juce::String(spec.lufs, 0) + " LUFS"));
    }
    relabel(target.box, names);
    target.box.setTooltip(tr(T::TargetHint));
    target.caption.setText(tr(T::Target), juce::dontSendNotification);
    reset.setButtonText(tr(T::Reset));
    reset.setTooltip(tr(T::ResetHint));
    repaint();
}

void LoudnessPanel::resized() {
    target.caption.setBounds(14, 82, 50, 21);
    target.box.setBounds(62, 82, getWidth() - 74, 22);
    reset.setBounds(getWidth() - 104, getHeight() - 30, 94, 22);
}

void LoudnessPanel::refreshState() {
    auto& t = proc.engine().tele;
    gr[0] = t.glueGr.exchange(0.0f);
    gr[1] = t.lowGr.load();
    gr[2] = t.highGr.load();
    gr[3] = t.clipDb.load();
    gr[4] = t.limGr.load();
    for (int i = 0; i < 5; ++i) grShown[i] = std::max(gr[i], grShown[i] - 0.35f);
    tpRecent = std::max(t.outTpRecent.exchange(0.0f), tpRecent * 0.97f);
    repaint();
}

void LoudnessPanel::paint(juce::Graphics& g) {
    drawPlate(g, getLocalBounds().toFloat(), tr(T::Loudness), tr(T::LoudnessEyebrow), 30, 3.3f, false);
    const auto& t = proc.engine().tele;
    const int tIdx = juce::jlimit(0, (int) assist::Target::kCount - 1, (int) std::lround(proc.apvts.getRawParameterValue(params::kTarget)->load()));
    const auto rp = proc.referenceProfile();
    const auto spec = assist::targetSpec((assist::Target) tIdx, rp.valid ? rp.lufs : -14.0f);
    const float W = (float) getWidth();
    const float I = t.outI.load(), S = t.outS.load(), M = t.outM.load();
    const bool haveI = I > -70.0f;
    const float shownL = haveI && t.outSeconds.load() >= 8.0f ? I : S;
    // big integrated value
    {
        const juce::String v = haveI ? juce::String(I, 1) : juce::String("--.-");
        const float diff = I - spec.lufs;
        const auto col = ! haveI ? colours::dim : std::abs(diff) <= 1.0f ? juce::Colour(0xffa8efe3) : diff > 1.0f ? colours::accent : colours::muted;
        g.setFont(font(36.0f, true));
        g.setColour(juce::Colours::black.withAlpha(0.6f));
        g.drawText(v, 15, 35, 130, 42, juce::Justification::centredLeft);
        g.setColour(col);
        g.drawText(v, 14, 34, 130, 42, juce::Justification::centredLeft);
        g.setColour(colours::muted);
        g.setFont(spaced(9.5f, 0.1f, true));
        g.drawText("LUFS", 140, 40, (int) W - 152, 14, juce::Justification::centredLeft);
        g.setColour(colours::dim);
        g.setFont(font(10.5f));
        g.drawText(tr(T::Integrated), 140, 55, (int) W - 152, 14, juce::Justification::centredLeft);
    }
    // short-term bar against the target
    {
        const float lo = spec.lufs - 18.0f, hi = spec.lufs + 6.0f;
        const juce::Rectangle<float> bar(14.0f, 112.0f, W - 28.0f, 9.0f);
        g.setColour(juce::Colour(0xff101213));
        g.fillRoundedRectangle(bar, 4.0f);
        const float frac = juce::jlimit(0.0f, 1.0f, (S - lo) / (hi - lo));
        juce::ColourGradient grad(colours::teal.withAlpha(0.6f), bar.getX(), 0, colours::accent, bar.getRight(), 0, false);
        g.setGradientFill(grad);
        if (S > -70.0f) g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * frac), 4.0f);
        const float tx = bar.getX() + bar.getWidth() * (18.0f / 24.0f);
        g.setColour(colours::cream);
        g.fillRect(tx - 1.0f, bar.getY() - 3.0f, 2.0f, bar.getHeight() + 6.0f);
    }
    // numbers
    auto cell = [&](int col, int row, const juce::String& cap, const juce::String& val, juce::Colour c) {
        const int x = 14 + col * ((int) W - 28) / 2, y = 128 + row * 21, w = ((int) W - 28) / 2;
        g.setColour(colours::dim);
        g.setFont(font(10.5f));
        g.drawFittedText(cap, x, y, w - 50, 20, juce::Justification::centredLeft, 1, 0.8f);
        g.setColour(c);
        g.setFont(font(12.5f, true));
        g.drawText(val, x, y, w - 8, 20, juce::Justification::centredRight, true);
    };
    auto lu = [](float v) { return v > -70.0f ? juce::String(v, 1) : juce::String("--"); };
    const float tp = 20.0f * std::log10(std::max(t.outTp.load(), 1e-9f));
    const float tpNow = 20.0f * std::log10(std::max(tpRecent, 1e-9f));
    const float corr = t.corr.load();
    cell(0, 0, tr(T::Momentary), lu(M), colours::text);
    cell(1, 0, tr(T::ShortTerm), lu(S), colours::text);
    cell(0, 1, tr(T::Lra), haveI ? juce::String(t.outLra.load(), 1) + " LU" : "--", colours::text);
    cell(1, 1, tr(T::TruePeak), tp > -90.0f ? juce::String(tp, 1) : "--", tp > spec.tp + 0.05f ? colours::red : colours::text);
    cell(0, 2, tr(T::Plr), haveI ? juce::String(tp - I, 1) + " dB" : "--", colours::text);
    cell(1, 2, tr(T::Phase), juce::String(corr, 2), corr < 0.0f ? colours::red : corr < 0.3f ? colours::accent : colours::text);
    juce::ignoreUnused(tpNow);
    // verdict
    {
        juce::String v;
        const float diff = shownL - spec.lufs;
        const auto pname = targetName(tIdx);
        if (S < -70.0f && ! haveI) v = tr(T::VerdictWait);
        else if (tp > spec.tp + 0.05f) v = tr(T::VerdictPeak, { { "c", juce::String(spec.tp, 1) } });
        else if (diff > 1.0f) v = tr(T::VerdictLoud, { { "p", pname }, { "d", juce::String(diff, 1) } });
        else if (diff < -1.0f) v = tr(T::VerdictQuiet, { { "p", pname }, { "d", juce::String(-diff, 1) } });
        else v = tr(T::VerdictOk, { { "p", pname } });
        g.setColour(colours::muted);
        g.setFont(font(11.0f));
        g.drawFittedText(v, 14, 192, (int) W - 28, 30, juce::Justification::centredLeft, 2, 0.9f);
    }
    // gain reduction meters
    {
        g.setColour(colours::dim);
        g.setFont(spaced(9.0f, 0.1f, true));
        g.drawText(tr(T::Reduction), 14, 224, 120, 12, juce::Justification::centredLeft);
        const T names[5] = { T::GrGlue, T::GrLow, T::GrHigh, T::GrClip, T::GrLim };
        const float bw = (W - 28.0f) / 5.0f;
        for (int i = 0; i < 5; ++i) {
            const float x = 14.0f + bw * (float) i + 6.0f, w = bw - 12.0f;
            const juce::Rectangle<float> m(x, 240.0f, w, 34.0f);
            g.setColour(juce::Colour(0xff101213));
            g.fillRoundedRectangle(m, 3.0f);
            const float f = juce::jlimit(0.0f, 1.0f, grShown[i] / 12.0f);
            g.setColour(i == 4 ? colours::red.withAlpha(0.85f) : i == 3 ? colours::accent : juce::Colour(0xffd9c75a));
            if (f > 0.0f) g.fillRoundedRectangle(m.withHeight(m.getHeight() * f), 3.0f);
            g.setColour(colours::muted);
            g.setFont(font(10.0f));
            g.drawText(tr(names[i]), (int) (x - 6), 276, (int) bw, 12, juce::Justification::centred, true);
            if (grShown[i] > 0.05f) {
                g.setColour(colours::text);
                g.setFont(font(10.0f, true));
                g.drawText(juce::String(grShown[i], 1), (int) x, 252, (int) w, 14, juce::Justification::centred);
            }
        }
    }
}

// ============================================================================ Assistant Perfect
AssistantPanel::AssistantPanel(MbaawkaProcessor& p) : proc(p) {
    genre.attach(*this, proc.apvts, params::kGenre, (int) assist::Genre::kCount);
    addAndMakeVisible(intensity);
    intensity.attach(proc.apvts, params::kIntensity);
    intensity.slider.textFromValueFunction = fmtPct;
    intensity.slider.updateText();
    analyse.getProperties().set("primary", true);
    analyse.onClick = [this] {
        const auto st = proc.assistantState();
        if (st == AS::Listening) {
            if (proc.heardSeconds() >= MbaawkaProcessor::kMinSeconds) proc.finishListeningNow();
            else proc.cancelAssistant();
        } else if (st != AS::Analysing) {
            scroll = 0;
            proc.startAssistant();
        }
        refreshState();
    };
    undo.onClick = [this] { proc.undoAssistant(); refreshState(); };
    refLoad.onClick = [this] { chooseReference(); };
    refClear.onClick = [this] { proc.clearReference(); refreshState(); };
    refLoad.getProperties().set("fontSize", 11.5f);
    refClear.getProperties().set("fontSize", 11.0f);
    for (auto* b : { &analyse, &undo, &refLoad, &refClear }) addAndMakeVisible(b);
    refreshText();
}

void AssistantPanel::chooseReference() {
    chooser = std::make_unique<juce::FileChooser>(tr(T::RefChooser), juce::File::getSpecialLocation(juce::File::userMusicDirectory),
                                                  MbaawkaProcessor::supportedReferenceFormats());
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                         [this](const juce::FileChooser& fc) {
                             const auto f = fc.getResult();
                             if (f.existsAsFile()) proc.loadReference(f);
                             refreshState();
                         });
}

void AssistantPanel::refreshText() {
    juce::StringArray g;
    for (int i = 0; i < (int) assist::Genre::kCount; ++i) g.add(tr((T) ((int) T::G0 + i)));
    relabel(genre.box, g);
    genre.caption.setText(tr(T::Genre), juce::dontSendNotification);
    genre.box.setTooltip(tr(T::GenreHint));
    intensity.setName(tr(T::Intensity));
    intensity.setHint(tr(T::IntensityHint));
    undo.setButtonText(tr(T::UndoAssistant));
    refLoad.setButtonText(tr(T::RefLoad));
    refLoad.setTooltip(tr(T::RefHint));
    refClear.setTooltip(tr(T::RefClear));
    lastSerial = -1;
    refreshState();
}

void AssistantPanel::resized() {
    genre.setBounds(14, 36, 150);
    intensity.setBounds(getWidth() - 76, 30, 64, 64);
    analyse.setBounds(14, 98, 148, 28);
    undo.setBounds(168, 98, getWidth() - 182, 28);
    progressArea = { 14, 132, getWidth() - 28, 5 };
    textArea = { 14, 142, getWidth() - 28, getHeight() - 142 - 64 };
    refArea = { 14, getHeight() - 60, getWidth() - 28, 52 };
    refLoad.setBounds(refArea.getX(), refArea.getY(), refArea.getWidth() - 34, 24);
    refClear.setBounds(refArea.getRight() - 28, refArea.getY(), 28, 24);
}

juce::String AssistantPanel::statusText() const {
    switch (proc.assistantState()) {
        case AS::Listening:
            if (proc.heardSeconds() < 0.05f) return tr(T::StWaiting);
            return tr(T::StListening, { { "s", juce::String((int) proc.heardSeconds()) }, { "t", juce::String((int) proc.listenTargetSeconds()) } });
        case AS::Analysing: return tr(T::StAnalysing, { { "p", juce::String(juce::roundToInt(proc.analysisProgress() * 100.0f)) } });
        case AS::NotEnough: return tr(T::StNotEnough);
        case AS::Done: {
            const auto d = proc.lastDiagnosis();
            return tr(T::StDone, { { "l", juce::String(d.resultLufs, 1) }, { "t", juce::String(d.resultTp, 1) } });
        }
        case AS::Idle:
        default: return tr(T::StIdle);
    }
}

juce::StringArray AssistantPanel::findingLines() const {
    juce::StringArray out;
    if (proc.assistantState() != AS::Done || ! proc.hasDiagnosis()) return out;
    const auto d = proc.lastDiagnosis();
    using assist::Kind;
    for (const auto& f : d.findings) {
        juce::String s;
        const auto hzs = lang::hz(f.freq);
        switch (f.kind) {
            case Kind::Loudness: s = tr(T::FLoudness, { { "v", juce::String(f.value, 1) }, { "w", juce::String(f.value2, 0) } }); break;
            case Kind::AlreadyClipping: s = tr(T::FAlreadyClipping, { { "v", sgn(f.value) } }); break;
            case Kind::VeryDynamic: s = tr(T::FVeryDynamic, { { "v", juce::String(f.value, 1) } }); break;
            case Kind::OverCompressed: s = tr(T::FOverCompressed, { { "v", juce::String(f.value, 1) } }); break;
            case Kind::Bright: s = tr(T::FBright, { { "w", sgn(f.value2) } }); break;
            case Kind::Dark: s = tr(T::FDark, { { "w", juce::String(f.value2, 1) } }); break;
            case Kind::BassHeavy: s = tr(T::FBassHeavy, { { "w", sgn(f.value2) }, { "f", hzs } }); break;
            case Kind::BassLight: s = tr(T::FBassLight, { { "w", juce::String(f.value2, 1) }, { "f", hzs } }); break;
            case Kind::SubExcess: s = tr(T::FSubExcess, { { "f", hzs } }); break;
            case Kind::Mud: s = tr(T::FMud, { { "w", sgn(f.value2) }, { "f", hzs } }); break;
            case Kind::Thin: s = tr(T::FThin, { { "w", juce::String(f.value2, 1) }, { "f", hzs } }); break;
            case Kind::Harsh: s = tr(T::FHarsh, { { "w", sgn(f.value2) }, { "f", hzs } }); break;
            case Kind::Dull: s = tr(T::FDull, { { "w", juce::String(f.value2, 1) }, { "f", hzs } }); break;
            case Kind::AirLow: s = tr(T::FAirLow, { { "w", juce::String(f.value2, 1) }, { "f", hzs } }); break;
            case Kind::AirHigh: s = tr(T::FAirHigh, { { "w", sgn(f.value2) }, { "f", hzs } }); break;
            case Kind::BassWide: s = tr(T::FBassWide, { { "f", hzs } }); break;
            case Kind::PhaseIssue: s = tr(T::FPhaseIssue, { { "v", juce::String(f.value, 2) } }); break;
            case Kind::TooNarrow: s = tr(T::FTooNarrow, { { "w", fmtPct(f.value2 * 100.0) } }); break;
            case Kind::TooWide: s = tr(T::FTooWide, { { "w", fmtPct(f.value2 * 100.0) } }); break;
            case Kind::LowBoomy: s = tr(T::FLowBoomy); break;
            case Kind::HighSpiky: s = tr(T::FHighSpiky); break;
            case Kind::HardLimiting: s = tr(T::FHardLimiting, { { "v", juce::String(f.value, 1) } }); break;
            case Kind::ReferenceLoudness: s = tr(T::FReferenceLoudness, { { "v", juce::String(f.value, 1) }, { "w", juce::String(f.value2, 1) } }); break;
            case Kind::Healthy: s = tr(T::FHealthy); break;
            case Kind::kCount:
            default: break;
        }
        if (s.isNotEmpty()) out.add(s);
    }
    return out;
}

void AssistantPanel::refreshState() {
    const auto st = proc.assistantState();
    juce::String btn;
    bool enabled = true;
    switch (st) {
        case AS::Listening: btn = proc.heardSeconds() >= MbaawkaProcessor::kMinSeconds ? tr(T::AnalyseNow) : tr(T::Stop); break;
        case AS::Analysing: btn = juce::String::fromUTF8("…"); enabled = false; break;
        case AS::Done: btn = tr(T::Again); break;
        case AS::Idle:
        case AS::NotEnough:
        default: btn = tr(T::Analyse); break;
    }
    if (analyse.getButtonText() != btn) analyse.setButtonText(btn);
    analyse.setEnabled(enabled);
    undo.setEnabled(proc.canUndoAssistant());
    refClear.setVisible(proc.referenceState() != MbaawkaProcessor::RefState::None);
    const float prog = st == AS::Listening ? proc.heardSeconds() / proc.listenTargetSeconds() : st == AS::Analysing ? proc.analysisProgress() : -1.0f;
    if (st != lastState || proc.diagnosisSerial.load() != lastSerial || proc.referenceSerial.load() != lastRefSerial
        || std::abs(prog - lastProgress) > 0.004f) {
        lastState = st;
        lastSerial = proc.diagnosisSerial.load();
        lastRefSerial = proc.referenceSerial.load();
        lastProgress = prog;
        repaint();
    }
}

void AssistantPanel::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) {
    scroll = juce::jmax(0, scroll - (int) std::round(w.deltaY * 60.0f));
    repaint();
}

void AssistantPanel::paint(juce::Graphics& g) {
    drawPlate(g, getLocalBounds().toFloat(), tr(T::Assistant), tr(T::AssistantEyebrow), 30, 5.1f, proc.assistantState() == AS::Listening);
    // progress
    const auto st = proc.assistantState();
    if (st == AS::Listening || st == AS::Analysing) {
        const float prog = st == AS::Listening ? proc.heardSeconds() / proc.listenTargetSeconds() : proc.analysisProgress();
        const auto pr = progressArea.toFloat();
        g.setColour(juce::Colour(0xff101213));
        g.fillRoundedRectangle(pr, 2.5f);
        g.setColour(st == AS::Listening ? colours::teal : colours::accent);
        g.fillRoundedRectangle(pr.withWidth(pr.getWidth() * juce::jlimit(0.0f, 1.0f, prog)), 2.5f);
        if (st == AS::Listening) {
            const float m = pr.getX() + pr.getWidth() * (MbaawkaProcessor::kMinSeconds / proc.listenTargetSeconds());
            g.setColour(colours::cream.withAlpha(0.7f));
            g.fillRect(m - 0.5f, pr.getY() - 2.0f, 1.0f, pr.getHeight() + 4.0f);
        }
    }
    // status + findings
    {
        juce::AttributedString as;
        as.setWordWrap(juce::AttributedString::byWord);
        as.append(statusText() + "\n", font(12.0f, st == AS::Done), st == AS::Done ? juce::Colour(0xffa8efe3) : colours::text);
        for (const auto& l : findingLines()) {
            as.append(juce::String::fromUTF8("•  "), font(11.5f, true), colours::accent);
            as.append(l + "\n", font(11.5f), colours::muted);
        }
        juce::TextLayout tl;
        tl.createLayout(as, (float) textArea.getWidth());
        const int maxScroll = juce::jmax(0, (int) tl.getHeight() - textArea.getHeight());
        const int sc = juce::jmin(scroll, maxScroll);
        g.saveState();
        g.reduceClipRegion(textArea);
        tl.draw(g, textArea.toFloat().translated(0.0f, (float) -sc).withHeight(tl.getHeight()));
        g.restoreState();
        if (maxScroll > 0) {
            g.setColour(colours::dim);
            g.setFont(font(10.0f));
            g.drawText(sc < maxScroll ? juce::String::fromUTF8("▾") : juce::String::fromUTF8("▴"), textArea.getRight() - 12, textArea.getBottom() - 12, 12, 12, juce::Justification::centred);
        }
    }
    // reference
    {
        juce::String line;
        auto col = colours::dim;
        switch (proc.referenceState()) {
            case MbaawkaProcessor::RefState::Ready: {
                const auto p = proc.referenceProfile();
                line = proc.referenceName() + juce::String::fromUTF8("  ·  ") + juce::String(p.lufs, 1) + " LUFS";
                col = juce::Colour(0xffc9a0f0);
                break;
            }
            case MbaawkaProcessor::RefState::Loading: line = tr(T::RefLoading); col = colours::accent; break;
            case MbaawkaProcessor::RefState::Failed: line = tr(T::RefFailed) + " : " + juce::File(proc.referencePath()).getFileName(); col = colours::red; break;
            case MbaawkaProcessor::RefState::None:
            default: line = tr(T::RefNone); break;
        }
        g.setColour(col);
        g.setFont(font(11.0f));
        g.drawFittedText(line, refArea.getX(), refArea.getY() + 27, refArea.getWidth(), 20, juce::Justification::centredLeft, 1, 0.7f);
    }
}

} // namespace mbaawka::ui
