#include "PluginEditor.h"
#include "../core/Lang.h"
#include "../core/Params.h"
#include "../core/Presets.h"
#include "../core/Journal.h"

using namespace mbaawka;
using namespace mbaawka::ui;
using namespace mbaawka::lang;

// ============================================================================ content
MbaawkaContent::MbaawkaContent(MbaawkaProcessor& p)
    : proc(p), display(p), loudness(p), assistant(p), correction(p), dynamics(p), stereo(p), warmth(p), output(p) {
    for (juce::Component* c : { (juce::Component*) &display, (juce::Component*) &loudness, (juce::Component*) &assistant,
                                (juce::Component*) &correction, (juce::Component*) &dynamics, (juce::Component*) &stereo,
                                (juce::Component*) &warmth, (juce::Component*) &output })
        addAndMakeVisible(c);

    for (int i = 0; i < presets::kCount; ++i) presetBox.addItem("-", i + 1);
    presetBox.onChange = [this] {
        const int i = presetBox.getSelectedId() - 1;
        if (i >= 0 && i != proc.getCurrentProgram()) proc.setCurrentProgram(i);
    };
    prevBtn.onClick = [this] { proc.setCurrentProgram((proc.getCurrentProgram() + presets::kCount - 1) % presets::kCount); presetBox.setSelectedId(proc.getCurrentProgram() + 1, juce::dontSendNotification); };
    nextBtn.onClick = [this] { proc.setCurrentProgram((proc.getCurrentProgram() + 1) % presets::kCount); presetBox.setSelectedId(proc.getCurrentProgram() + 1, juce::dontSendNotification); };
    aBtn.onClick = [this] { proc.selectSlot(0); };
    bBtn.onClick = [this] { proc.selectSlot(1); };
    copyBtn.onClick = [this] { proc.copyToOtherSlot(); };
    sizeBtn.onClick = [this] { if (onSizeMenu) onSizeMenu(); };
    langBox.addItemList(languageNames(), 1);
    langBox.setSelectedId(language() + 1, juce::dontSendNotification);
    langBox.onChange = [this] { if (langBox.getSelectedId() > 0) { setLanguage(langBox.getSelectedId() - 1); refreshText(); } };
    for (int i = 0; i < 3; ++i) analyserBox.addItem("-", i + 1);
    analyserBox.onChange = [this] { if (analyserBox.getSelectedId() > 0) proc.analyserMode = analyserBox.getSelectedId() - 1; };
    for (juce::Component* c : { (juce::Component*) &prevBtn, (juce::Component*) &nextBtn, (juce::Component*) &aBtn, (juce::Component*) &bBtn,
                                (juce::Component*) &copyBtn, (juce::Component*) &sizeBtn, (juce::Component*) &presetBox,
                                (juce::Component*) &langBox, (juce::Component*) &analyserBox })
        addAndMakeVisible(c);
    for (int i = 0; i < 3; ++i) {
        auto& t = tabs[(size_t) i];
        t.getProperties().set("style", "chip");
        t.getProperties().set("colour", (juce::int64) colours::teal.getARGB());
        t.setClickingTogglesState(false);
        t.onClick = [this, i] { proc.displayMode = i; display.repaint(); };
        addAndMakeVisible(t);
    }
    auto chip = [this](juce::ToggleButton& b, juce::Colour c) {
        b.getProperties().set("style", "chip");
        b.getProperties().set("colour", (juce::int64) c.getARGB());
        b.setClickingTogglesState(false);
        addAndMakeVisible(b);
    };
    chip(compareBtn, colours::teal);
    chip(deltaBtn, colours::accent);
    chip(monoBtn, juce::Colour(0xffd9c75a));
    chip(refBtn, juce::Colour(0xffc9a0f0));
    compareBtn.onClick = [this] { proc.listenMode = proc.listenMode.load() == dsp::kListenCompare ? dsp::kListenMaster : dsp::kListenCompare; proc.refListen = false; };
    deltaBtn.onClick = [this] { proc.listenMode = proc.listenMode.load() == dsp::kListenDelta ? dsp::kListenMaster : dsp::kListenDelta; proc.refListen = false; };
    monoBtn.onClick = [this] { proc.monoListen = ! proc.monoListen.load(); };
    refBtn.onClick = [this] {
        if (proc.referenceState() != MbaawkaProcessor::RefState::Ready) return;
        proc.refListen = ! proc.refListen.load();
        if (proc.refListen.load()) proc.listenMode = dsp::kListenMaster;
    };
    updBtn.getProperties().set("fontSize", 10.5f);
    updBtn.onClick = [this] {
        const auto st = updater->getInfo().state;
        if (st == Updater::State::Available || st == Updater::State::Downloaded) updater->downloadAndInstall();
        else showUpdateMenu();
    };
    addAndMakeVisible(updBtn);
    refreshText();
}

void MbaawkaContent::checkUpdatesOnOpen() {
    if (Updater::autoCheckEnabled()) updater->check(false);
}

void MbaawkaContent::refreshUpdate() {
    const auto i = updater->getInfo();
    const auto cur = Updater::currentVersion();
    juce::String text, tip = tr(T::UpdHint);
    bool hl = false;
    switch (i.state) {
        case Updater::State::Checking: text = tr(T::UpdChecking); break;
        case Updater::State::Available: text = tr(T::UpdAvailable, { { "v", i.latestVersion } }); hl = true; break;
        case Updater::State::Downloading: text = tr(T::UpdDownloading, { { "p", juce::String(juce::roundToInt(i.progress * 100.0f)) } }); hl = true; break;
        case Updater::State::Downloaded: text = tr(T::UpdInstall, { { "v", i.latestVersion } }); hl = true; break;
        case Updater::State::UpToDate: text = tr(T::UpdUpToDate, { { "v", cur } }); break;
        case Updater::State::Failed: text = tr(T::UpdOffline, { { "v", cur } }); tip = tr(T::UpdOfflineHint, { { "e", i.error } }); break;
        case Updater::State::Idle: text = "v" + cur; break;
    }
    text = "MBAAWKA  " + text;
    if (updBtn.getButtonText() != text) updBtn.setButtonText(text);
    if (updBtn.getTooltip() != tip) updBtn.setTooltip(tip);
    if ((bool) updBtn.getProperties()["primary"] != hl) { updBtn.getProperties().set("primary", hl); updBtn.repaint(); }
    if (i.state == Updater::State::Available && isShowing() && updater->claimNotification()) {
        auto notes = i.notes.length() > 600 ? i.notes.substring(0, 600) + "..." : i.notes;
        const auto body = tr(T::DlgBody, { { "v", i.latestVersion }, { "c", cur }, { "n", notes } });
        juce::AlertWindow::showAsync(juce::MessageBoxOptions()
                                         .withIconType(juce::MessageBoxIconType::InfoIcon)
                                         .withTitle(tr(T::DlgTitle))
                                         .withMessage(body)
                                         .withButton(tr(T::DlgInstall))
                                         .withButton(tr(T::DlgLater))
                                         .withAssociatedComponent(this),
                                     [u = updater](int r) { if (r == 1) u->downloadAndInstall(); });
    }
}

void MbaawkaContent::showUpdateMenu() {
    const auto i = updater->getInfo();
    juce::PopupMenu m;
    if (i.state == Updater::State::Available || i.state == Updater::State::Downloaded)
        m.addItem(1, tr(T::MenuInstallUpd, { { "v", i.latestVersion } }));
    m.addItem(2, tr(T::MenuCheckNow), i.state != Updater::State::Checking && i.state != Updater::State::Downloading);
    m.addItem(3, tr(T::MenuAutoCheck), true, Updater::autoCheckEnabled());
    m.addItem(4, tr(T::MenuReleasePage));
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&updBtn), [u = updater](int r) {
        if (r == 1) u->downloadAndInstall();
        else if (r == 2) u->check(true);
        else if (r == 3) { const bool on = ! Updater::autoCheckEnabled(); Updater::setAutoCheckEnabled(on); if (on) u->check(false); }
        else if (r == 4) u->openReleasePage();
    });
}

void MbaawkaContent::refreshText() {
    {
        juce::StringArray pn;
        for (int i = 0; i < presets::kCount; ++i) pn.add(tr((T) ((int) T::P0 + i)));
        relabel(presetBox, pn);
        presetBox.setSelectedId(proc.getCurrentProgram() + 1, juce::dontSendNotification);
    }
    presetBox.setTooltip(tr(T::Preset));
    prevBtn.setTooltip(tr(T::PrevPreset));
    nextBtn.setTooltip(tr(T::NextPreset));
    aBtn.setTooltip(tr(T::ABHint));
    bBtn.setTooltip(tr(T::ABHint));
    copyBtn.setButtonText(juce::String::fromUTF8("A ⇄ B"));
    copyBtn.setTooltip(tr(T::CopyAB));
    sizeBtn.setButtonText(tr(T::Size));
    langBox.setTooltip(tr(T::Language));
    langBox.setSelectedId(language() + 1, juce::dontSendNotification);
    relabel(analyserBox, { tr(T::AnOff), tr(T::AnAfter), tr(T::AnBoth) });
    analyserBox.setSelectedId(juce::jlimit(0, 2, proc.analyserMode) + 1, juce::dontSendNotification);
    const T tn[3] = { T::TabVolume, T::TabSpectrum, T::TabStereo }, th[3] = { T::TabVolumeHint, T::TabSpectrumHint, T::TabStereoHint };
    for (int i = 0; i < 3; ++i) { tabs[(size_t) i].setButtonText(tr(tn[i])); tabs[(size_t) i].setTooltip(tr(th[i])); }
    compareBtn.setButtonText(tr(T::Compare)); compareBtn.setTooltip(tr(T::CompareHint));
    deltaBtn.setButtonText(tr(T::Delta)); deltaBtn.setTooltip(tr(T::DeltaHint));
    monoBtn.setButtonText(tr(T::Mono)); monoBtn.setTooltip(tr(T::MonoHint));
    refBtn.setButtonText(tr(T::RefListen)); refBtn.setTooltip(tr(T::RefListenHint) + "\n\n" + tr(T::RefHint));
    loudness.refreshText();
    assistant.refreshText();
    correction.refreshText();
    dynamics.refreshText();
    stereo.refreshText();
    warmth.refreshText();
    output.refreshText();
    repaint();
}

void MbaawkaContent::resized() {
    // header
    prevBtn.setBounds(392, 16, 28, 28);
    presetBox.setBounds(424, 16, 268, 28);
    nextBtn.setBounds(696, 16, 28, 28);
    aBtn.setBounds(740, 16, 32, 28);
    bBtn.setBounds(776, 16, 32, 28);
    copyBtn.setBounds(812, 16, 66, 28);
    sizeBtn.setBounds(892, 16, 76, 28);
    langBox.setBounds(976, 16, 110, 28);
    // motif bar
    int x = 12;
    for (auto& t : tabs) { t.setBounds(x, 66, 98, 24); x += 102; }
    analyserBox.setBounds(x + 6, 66, 170, 24);
    refBtn.setBounds(kW - 12 - 112, 66, 112, 24);
    monoBtn.setBounds(refBtn.getX() - 6 - 84, 66, 84, 24);
    deltaBtn.setBounds(monoBtn.getX() - 6 - 84, 66, 84, 24);
    compareBtn.setBounds(deltaBtn.getX() - 6 - 110, 66, 110, 24);
    // main
    display.setBounds(12, 104, 650, 320);
    loudness.setBounds(672, 104, 250, 320);
    assistant.setBounds(932, 104, 256, 320);
    correction.setBounds(12, 432, 400, 302);
    dynamics.setBounds(418, 432, 300, 302);
    stereo.setBounds(724, 432, 170, 148);
    warmth.setBounds(724, 586, 170, 148);
    output.setBounds(900, 432, 288, 302);
    updBtn.setBounds(10, kH - 20, 236, 17);
}

juce::String MbaawkaContent::warning() const {
    if (proc.refListen.load()) return tr(T::WarnRef);
    if (proc.listenMode.load() == dsp::kListenCompare) return tr(T::WarnCompare);
    if (proc.listenMode.load() == dsp::kListenDelta) return tr(T::WarnDelta);
    if (proc.monoListen.load()) return tr(T::WarnMono);
    return {};
}

void MbaawkaContent::paint(juce::Graphics& g) {
    if (! firstPaintNoted) { firstPaintNoted = true; mbaawka::journal::note("window: first drawing"); }
    const float W = (float) kW, H = (float) kH;
    // the frame behind the plates: a slightly darker satin aluminium
    juce::ColourGradient bg(juce::Colour(0xffcfccc5), 0, 0, juce::Colour(0xffb9b5ac), W, H, false);
    bg.addColour(0.5, juce::Colour(0xffc4c0b8));
    g.setGradientFill(bg);
    g.fillAll();
    g.setTiledImageFill(brushedLightTexture(), 0, 0, 1.0f);
    g.fillAll();

    // ---- header plate
    const float hh = 60.0f;
    juce::ColourGradient hg(juce::Colour(0xfff6f4f0), 0, 0, juce::Colour(0xffd3cfc7), 0, hh, false);
    hg.addColour(0.30, juce::Colour(0xffeceae4));
    g.setGradientFill(hg);
    g.fillRect(0.0f, 0.0f, W, hh);
    g.setTiledImageFill(brushedLightTexture(), 0, 0, 1.0f);
    g.fillRect(0.0f, 0.0f, W, hh);
    g.setColour(juce::Colours::white);
    g.drawHorizontalLine(0, 0, W);
    g.setColour(juce::Colour(0xff8f897e));
    g.drawHorizontalLine((int) hh - 1, 0, W);
    drawScrew(g, { 9.0f, 9.0f }, 3.0f, 0.6f);
    drawScrew(g, { 9.0f, hh - 9.0f }, 3.0f, 2.1f);
    drawScrew(g, { W - 9.0f, 9.0f }, 3.0f, 1.2f);
    drawScrew(g, { W - 9.0f, hh - 9.0f }, 3.0f, 0.2f);

    // logo: MBAAWKA + the wave that meets its ceiling
    const auto lf = font(26.0f, true).withExtraKerningFactor(0.04f);
    const float lw = juce::GlyphArrangement::getStringWidth(lf, "MBAAWKA");
    g.setFont(lf);
    g.setColour(juce::Colours::white.withAlpha(0.9f));
    g.drawText("MBAAWKA", 24, 5, (int) lw + 8, 30, juce::Justification::centredLeft);
    juce::ColourGradient lg(juce::Colour(0xff3a3732), 0, 8, juce::Colour(0xff15140f), 0, 32, false);
    g.setGradientFill(lg);
    g.drawText("MBAAWKA", 24, 4, (int) lw + 8, 30, juce::Justification::centredLeft);
    drawBrandMark(g, { 24.0f + lw + 10.0f, 7.0f, 84.0f, 26.0f });
    g.setColour(colours::inkSoft);
    g.setFont(spaced(9.0f, 0.13f));
    g.drawText(tr(T::Subtitle), 25, 33, 330, 12, juce::Justification::centredLeft);
    g.setFont(font(9.5f));
    const float mbw = juce::GlyphArrangement::getStringWidth(font(9.5f), "Made By ");
    g.setColour(colours::inkDim);
    g.drawText("Made By ", 25, 45, 60, 12, juce::Justification::centredLeft);
    g.setColour(juce::Colour(0xff94601f));
    g.setFont(font(9.5f, true));
    g.drawText("Diagnostic Music (Khus)", 25 + (int) mbw, 45, 200, 12, juce::Justification::centredLeft);

    // IN / OUT meters
    auto meter = [&](float y, const juce::String& cap, float dbv) {
        const float x0 = 1126.0f, w = 60.0f;
        g.setColour(colours::inkSoft);
        g.setFont(spaced(8.5f, 0.1f));
        g.drawText(cap, 1096, (int) y - 5, 28, 10, juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff111213));
        g.fillRoundedRectangle(x0, y - 3.5f, w, 7.0f, 3.0f);
        const float t = juce::jlimit(0.0f, 1.0f, (dbv + 60.0f) / 60.0f);
        juce::ColourGradient mg(colours::teal, x0, 0, juce::Colour(0xffa8e5b6), x0 + w, 0, false);
        mg.addColour(0.9, colours::accent);
        mg.addColour(0.98, colours::red);
        g.setGradientFill(mg);
        g.fillRoundedRectangle(x0, y - 3.5f, w * t, 7.0f, 3.0f);
    };
    meter(22.0f, "IN", inDb);
    meter(38.0f, "OUT", outDb);

    // ---- motif bar
    const float by = hh, bh = 36.0f;
    juce::ColourGradient mb(juce::Colour(0xffdcd8d0), 0, by, juce::Colour(0xffc9c5bc), 0, by + bh, false);
    g.setGradientFill(mb);
    g.fillRect(0.0f, by, W, bh);
    g.setTiledImageFill(brushedLightTexture(), 0, 0, 1.0f);
    g.fillRect(0.0f, by, W, bh);
    g.setColour(juce::Colours::black.withAlpha(0.12f));
    g.drawHorizontalLine((int) by, 0, W);
    drawMotifBand(g, { 0.0f, by + 3.0f, W, bh - 6.0f }, 0.55f, true);
    g.setColour(juce::Colour(0xf0303234));
    g.fillRoundedRectangle(tabs[0].getBounds().getUnion(proc.displayMode == 1 ? analyserBox.getBounds() : tabs[2].getBounds()).expanded(6, 3).toFloat(), 6.0f);
    g.fillRoundedRectangle(compareBtn.getBounds().getUnion(refBtn.getBounds()).expanded(6, 3).toFloat(), 6.0f);
    g.setColour(juce::Colours::black.withAlpha(0.22f));
    g.drawHorizontalLine((int) (by + bh) - 1, 0, W);

    // ---- footer
    const int fy = kH - 22;
    juce::ColourGradient fg(juce::Colour(0xffe4e1da), 0, (float) fy, juce::Colour(0xffcac6bd), 0, H, false);
    g.setGradientFill(fg);
    g.fillRect(0, fy, kW, kH - fy);
    g.setColour(juce::Colour(0xff8f897e));
    g.drawHorizontalLine(fy, 0, W);
    const auto warn = warning();
    if (warn.isNotEmpty()) {
        const bool blink = (tickCount / 15) % 2 == 0;
        g.setColour(colours::redInk.withAlpha(blink ? 1.0f : 0.6f));
        g.setFont(font(11.0f, true));
        g.drawText(warn, 280, fy, 620, kH - fy, juce::Justification::centred, true);
        g.setColour(colours::red.withAlpha(0.7f));
        g.drawRoundedRectangle(display.getBounds().toFloat().expanded(1.5f), 10.0f, 1.5f);
    } else {
        g.setColour(colours::inkDim);
        g.setFont(font(10.0f));
        g.drawText(tr(T::Footer) + juce::String::fromUTF8("  ·  ") + "ITU-R BS.1770-4 / EBU R128  ·  True peak 4x", 280, fy, 620, kH - fy, juce::Justification::centred, true);
    }
    const double sr = proc.currentSampleRate();
    const double ms = 1000.0 * proc.getLatencySamples() / std::max(1.0, sr);
    juce::String right = juce::String(sr / 1000.0, std::abs(sr - std::floor(sr / 1000.0) * 1000.0) < 1.0 ? 0 : 1) + " kHz  " + juce::String::fromUTF8("·") + "  "
                         + tr(T::Latency, { { "ms", juce::String(ms, 1) } });
    g.setColour(colours::inkSoft);
    g.setFont(font(10.0f));
    g.drawText(right, kW - 300, fy, 288, kH - fy, juce::Justification::centredRight, true);
}

void MbaawkaContent::tick() {
    ++tickCount;
    display.tick();
    loudness.refreshState();
    assistant.refreshState();
    if (tickCount % 3 == 0) refreshUpdate();
    for (int i = 0; i < 3; ++i) tabs[(size_t) i].setToggleState(proc.displayMode == i, juce::dontSendNotification);
    analyserBox.setVisible(proc.displayMode == 1);
    if (analyserBox.getSelectedId() != proc.analyserMode + 1) analyserBox.setSelectedId(proc.analyserMode + 1, juce::dontSendNotification);
    compareBtn.setToggleState(proc.listenMode.load() == dsp::kListenCompare, juce::dontSendNotification);
    deltaBtn.setToggleState(proc.listenMode.load() == dsp::kListenDelta, juce::dontSendNotification);
    monoBtn.setToggleState(proc.monoListen.load(), juce::dontSendNotification);
    refBtn.setToggleState(proc.refListen.load(), juce::dontSendNotification);
    refBtn.setEnabled(proc.referenceState() == MbaawkaProcessor::RefState::Ready);
    aBtn.setToggleState(proc.abSlot() == 0, juce::dontSendNotification);
    bBtn.setToggleState(proc.abSlot() == 1, juce::dontSendNotification);
    if (presetBox.getSelectedId() != proc.getCurrentProgram() + 1)
        presetBox.setSelectedId(proc.getCurrentProgram() + 1, juce::dontSendNotification);
    // module plates dim when switched off
    for (juce::Component* c : { (juce::Component*) &correction, (juce::Component*) &dynamics, (juce::Component*) &stereo, (juce::Component*) &warmth })
        if (tickCount % 6 == 0) c->repaint();
    const auto w = warning();
    if (w != lastWarning || (w.isNotEmpty() && tickCount % 15 == 0)) { lastWarning = w; repaint(0, kH - 24, kW, 24); repaint(display.getBounds().expanded(4)); }
    // meters with a gentle fall
    const float ip = proc.inPeak.exchange(0.0f), op = proc.outPeak.exchange(0.0f);
    const float idb = 20.0f * std::log10(ip + 1e-9f), odb = 20.0f * std::log10(op + 1e-9f);
    const float ni = std::max(idb, inDb - 1.2f), no = std::max(odb, outDb - 1.2f);
    if (std::abs(ni - inDb) > 0.05f || std::abs(no - outDb) > 0.05f) {
        inDb = ni; outDb = no;
        repaint(1090, 10, 104, 40);
    }
}

// ============================================================================ editor
MbaawkaEditor::MbaawkaEditor(MbaawkaProcessor& p) : AudioProcessorEditor(p), proc(p), content(p) {
    lang::loadSavedLanguage();
    setLookAndFeel(&lnf);
    juce::LookAndFeel::setDefaultLookAndFeel(&lnf);
    content.refreshText();
    addAndMakeVisible(content);
    content.setBounds(0, 0, MbaawkaContent::kW, MbaawkaContent::kH);
    content.onSizeMenu = [this] {
        juce::PopupMenu m;
        const float sizes[] = { 0.70f, 0.85f, 1.0f, 1.2f };
        const lang::T names[] = { lang::T::Size70, lang::T::Size85, lang::T::Size100, lang::T::Size120 };
        for (int i = 0; i < 4; ++i) m.addItem(i + 1, lang::tr(names[i]), true, std::abs(proc.uiScale - sizes[i]) < 0.01f);
        m.showMenuAsync(juce::PopupMenu::Options(), [this, sizes](int r) { if (r > 0) setScale(sizes[r - 1]); });
    };
    const float s = juce::jlimit(0.6f, 1.4f, proc.uiScale);
    constrainer.setFixedAspectRatio((double) MbaawkaContent::kW / MbaawkaContent::kH);
    constrainer.setSizeLimits((int) (MbaawkaContent::kW * 0.6f), (int) (MbaawkaContent::kH * 0.6f),
                              (int) (MbaawkaContent::kW * 1.4f), (int) (MbaawkaContent::kH * 1.4f));
    setConstrainer(&constrainer);
    setResizable(true, true);
    setSize(juce::roundToInt(MbaawkaContent::kW * s), juce::roundToInt(MbaawkaContent::kH * s));
    constructed = true;
    resized();
    content.checkUpdatesOnOpen();
    startTimerHz(30);
    mbaawka::journal::note("window: built (%d x %d)", getWidth(), getHeight());
}

// On Windows the window is drawn by the classic software renderer rather than Direct2D: it is what
// older hosts (Cubase 5 and its era) and every graphics driver handle without surprises.
void MbaawkaEditor::parentHierarchyChanged() {
   #if JUCE_WINDOWS
    if (auto* peer = getPeer()) {
        const int sw = peer->getAvailableRenderingEngines().indexOf("Software Renderer");
        if (sw >= 0 && peer->getCurrentRenderingEngine() != sw) {
            peer->setCurrentRenderingEngine(sw);
            mbaawka::journal::note("window: software renderer");
        }
    }
   #endif
}

MbaawkaEditor::~MbaawkaEditor() {
    mbaawka::journal::note("window: closed");
    stopTimer();
    juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
    setLookAndFeel(nullptr);
}

void MbaawkaEditor::setScale(float s) {
    proc.uiScale = s;
    setSize(juce::roundToInt(MbaawkaContent::kW * s), juce::roundToInt(MbaawkaContent::kH * s));
}

void MbaawkaEditor::resized() {
    const float s = (float) getWidth() / (float) MbaawkaContent::kW;
    content.setTransform(juce::AffineTransform::scale(s));
    if (constructed) proc.uiScale = s;
}

void MbaawkaEditor::timerCallback() { content.tick(); }
