#include "Displays.h"
#include "../core/Lang.h"

namespace mbaawka::ui {

using namespace mbaawka::lang;

namespace {
constexpr float kAnBottom = -96.0f, kAnTop = -6.0f;
constexpr float kFMin = 20.0f, kFMax = 20000.0f;
}

MainDisplay::MainDisplay(MbaawkaProcessor& p) : proc(p) {
    window.resize((size_t) fftSize);
    for (int i = 0; i < fftSize; ++i) window[(size_t) i] = 0.5f - 0.5f * std::cos(2.0f * juce::MathConstants<float>::pi * (float) i / (float) (fftSize - 1));
    work.resize((size_t) fftSize * 2);
    for (auto* a : { &pre, &post }) a->ring.assign((size_t) fftSize * 2, 0.0f);
    scopeL.assign(2048, 0.0f);
    scopeR.assign(2048, 0.0f);
    setOpaque(false);
}

float MainDisplay::targetLufs() const {
    const auto t = (assist::Target) juce::jlimit(0, (int) assist::Target::kCount - 1,
                                                 (int) std::lround(proc.apvts.getRawParameterValue(params::kTarget)->load()));
    const auto rp = proc.referenceProfile();
    return assist::targetSpec(t, rp.valid ? rp.lufs : -14.0f).lufs;
}

void MainDisplay::resized() {
    plot = getLocalBounds().toFloat().reduced(14.0f, 12.0f).withTrimmedLeft(22.0f).withTrimmedBottom(14.0f);
    columnsSr = 0;
}

float MainDisplay::xToFreq(float x) const {
    const float t = (x - plot.getX()) / std::max(1.0f, plot.getWidth());
    return kFMin * std::pow(kFMax / kFMin, t);
}
float MainDisplay::freqToX(float f) const {
    return plot.getX() + plot.getWidth() * std::log(std::max(f, 1.0f) / kFMin) / std::log(kFMax / kFMin);
}

void MainDisplay::buildColumns() {
    const double sr = proc.currentSampleRate() > 0 ? proc.currentSampleRate() : 48000.0;
    const int cols = juce::jmax(1, (int) plot.getWidth());
    if (std::abs(columnsSr - sr) < 0.5 && (int) columnBins.size() == cols) return;
    columnsSr = sr;
    columnBins.assign((size_t) cols, { 1, 1 });
    const double binHz = sr / fftSize;
    for (int c = 0; c < cols; ++c) {
        const double f0 = xToFreq(plot.getX() + (float) c), f1 = xToFreq(plot.getX() + (float) c + 1.0f);
        const int b0 = juce::jlimit(1, fftSize / 2 - 1, (int) std::floor(f0 / binHz));
        const int b1 = juce::jlimit(b0, fftSize / 2 - 1, (int) std::ceil(f1 / binHz));
        columnBins[(size_t) c] = { b0, b1 };
    }
    for (auto* a : { &pre, &post }) a->shown.assign((size_t) cols, kAnBottom);
}

void MainDisplay::pull(SampleRing& r, Analyser& a) {
    float tmp[2048];
    a.fresh = false;
    for (;;) {
        const int n = r.pull(tmp, 2048);
        if (n <= 0) break;
        a.fresh = true;
        for (int i = 0; i < n; ++i) {
            a.ring[(size_t) a.write] = tmp[i];
            a.write = (a.write + 1) % (int) a.ring.size();
        }
    }
}

void MainDisplay::compute(Analyser& a) {
    const int N = fftSize, R = (int) a.ring.size();
    for (int i = 0; i < N; ++i) work[(size_t) i] = a.ring[(size_t) ((a.write - N + i + R) % R)] * window[(size_t) i];
    std::fill(work.begin() + N, work.end(), 0.0f);
    fft.performFrequencyOnlyForwardTransform(work.data(), true);
    const float norm = 2.0f / ((float) N * 0.5f);
    const double sr = columnsSr > 0 ? columnsSr : 48000.0;
    for (size_t c = 0; c < columnBins.size(); ++c) {
        const auto [b0, b1] = columnBins[c];
        float m = 0;
        for (int b = b0; b <= b1; ++b) m = std::max(m, work[(size_t) b] * norm);
        const float f = xToFreq(plot.getX() + (float) c + 0.5f);
        float db = 20.0f * std::log10(m + 1e-9f) + 4.5f * std::log2(f / 1000.0f);   // a balanced master looks roughly flat
        if (f > 0.5 * sr) db = kAnBottom;
        float& s = a.shown[c];
        s = db > s ? db : std::max(db, s - 1.4f);
    }
}

void MainDisplay::tick() {
    buildColumns();
    pull(proc.preRing, pre);
    pull(proc.postRing, post);
    if (pre.fresh) compute(pre);
    if (post.fresh) compute(post);
    // goniometer samples
    float tmp[2048];
    for (;;) {
        const int n = proc.scopeRing.pull(tmp, 2048);
        if (n <= 0) break;
        for (int i = 0; i + 1 < n; i += 2) {
            scopeL[(size_t) scopeWrite] = tmp[i];
            scopeR[(size_t) scopeWrite] = tmp[i + 1];
            scopeWrite = (scopeWrite + 1) % (int) scopeL.size();
        }
    }
    float pk = 0;
    for (size_t i = 0; i < scopeL.size(); ++i) pk = std::max(pk, std::max(std::abs(scopeL[i]), std::abs(scopeR[i])));
    scopePeak = std::max(0.05f, std::max(pk, scopePeak * 0.97f));
    const int hc = proc.engine().history.count.load();
    if (proc.displayMode != 0 || hc != lastHistory || pre.fresh || post.fresh) {
        lastHistory = hc;
        repaint();
    }
}

void MainDisplay::paint(juce::Graphics& g) {
    const auto r = getLocalBounds().toFloat();
    drawScreen(g, r);
    g.saveState();
    g.reduceClipRegion(r.reduced(7.0f).toNearestInt());
    switch (proc.displayMode) {
        case 1: paintSpectrum(g, r); break;
        case 2: paintStereo(g, r); break;
        default: paintVolume(g, r); break;
    }
    g.restoreState();
}

// ---------------------------------------------------------------- Volume
void MainDisplay::paintVolume(juce::Graphics& g, juce::Rectangle<float>) {
    const auto& H = proc.engine().history;
    const int count = H.count.load(std::memory_order_acquire);
    const float target = targetLufs();
    const float top = std::max(-4.0f, std::ceil((target + 10.0f) / 2.0f) * 2.0f), bottom = top - 36.0f;
    auto yOf = [&](float l) { return plot.getBottom() - (juce::jlimit(bottom, top, l) - bottom) / (top - bottom) * plot.getHeight(); };
    // grid
    g.setFont(font(10.0f));
    for (float l = bottom; l <= top + 0.1f; l += 6.0f) {
        const float y = yOf(l);
        g.setColour(juce::Colours::white.withAlpha(0.06f));
        g.drawHorizontalLine((int) y, plot.getX(), plot.getRight());
        g.setColour(colours::dim);
        g.drawText(juce::String((int) l), (int) plot.getX() - 30, (int) y - 6, 26, 12, juce::Justification::centredRight);
    }
    // target band ±1 LU
    const float ty = yOf(target);
    g.setColour(colours::accent.withAlpha(0.10f));
    g.fillRect(plot.getX(), yOf(target + 1.0f), plot.getWidth(), yOf(target - 1.0f) - yOf(target + 1.0f));
    {
        juce::Path dash, line;
        line.startNewSubPath(plot.getX(), ty);
        line.lineTo(plot.getRight(), ty);
        const float dl[] = { 6.0f, 4.0f };
        juce::PathStrokeType(1.2f).createDashedStroke(dash, line, dl, 2);
        g.setColour(colours::accent.withAlpha(0.85f));
        g.fillPath(dash);
        g.setFont(font(10.5f, true));
        g.drawText(tr(T::DTarget) + " " + juce::String(target, 0) + " LUFS", (int) plot.getX() + 6, (int) ty + 3, 146, 13, juce::Justification::centredLeft);
    }
    // seconds grid: 60 s on screen, 10 values a second
    const int shown = 600;
    const float dx = plot.getWidth() / (float) shown;
    g.setColour(juce::Colours::white.withAlpha(0.04f));
    for (int s = 10; s < 60; s += 10) g.drawVerticalLine((int) (plot.getRight() - (float) s * 10.0f * dx), plot.getY(), plot.getBottom());
    if (count < 2) {
        g.setColour(colours::dim);
        g.setFont(font(13.0f));
        g.drawText(tr(T::DSilence), plot.toNearestInt(), juce::Justification::centred);
        return;
    }
    const int n = std::min(count, std::min(shown, dsp::History::kSize));
    auto path = [&](const std::array<float, dsp::History::kSize>& v, float floorLufs) {
        juce::Path p;
        bool started = false;
        for (int i = 0; i < n; ++i) {
            const int idx = (count - n + i) % dsp::History::kSize;
            const float val = v[(size_t) idx];
            const float x = plot.getRight() - (float) (n - 1 - i) * dx;
            if (val < floorLufs) { started = false; continue; }
            const float y = yOf(val);
            if (! started) { p.startNewSubPath(x, y); started = true; } else p.lineTo(x, y);
        }
        return p;
    };
    const auto pin = path(H.in, bottom - 20.0f), pm = path(H.m, bottom - 20.0f), ps = path(H.s, bottom - 20.0f);
    g.setColour(juce::Colour(0xff8d8a83).withAlpha(0.55f));
    g.strokePath(pin, juce::PathStrokeType(1.2f));
    g.setColour(colours::teal.withAlpha(0.35f));
    g.strokePath(pm, juce::PathStrokeType(1.0f));
    // short term: filled like a VU of light
    {
        juce::Path fill = ps;
        if (! fill.isEmpty()) {
            const auto b = fill.getBounds();
            fill.lineTo(b.getRight(), plot.getBottom());
            fill.lineTo(b.getX(), plot.getBottom());
            fill.closeSubPath();
            juce::ColourGradient gr(colours::teal.withAlpha(0.22f), 0, plot.getY(), colours::teal.withAlpha(0.02f), 0, plot.getBottom(), false);
            g.setGradientFill(gr);
            g.fillPath(fill);
        }
    }
    g.setColour(colours::teal.withAlpha(0.25f));
    g.strokePath(ps, juce::PathStrokeType(4.0f));
    g.setColour(juce::Colour(0xffa8efe3));
    g.strokePath(ps, juce::PathStrokeType(1.8f));
    // legend
    auto legend = [&](float x, juce::Colour c, const juce::String& s) {
        g.setColour(c);
        g.fillRoundedRectangle(x, plot.getY() + 4.0f, 14.0f, 3.0f, 1.5f);
        g.setColour(colours::muted);
        g.setFont(font(10.5f));
        g.drawText(s, (int) x + 18, (int) plot.getY() - 2, 120, 14, juce::Justification::centredLeft);
        return x + 24.0f + juce::GlyphArrangement::getStringWidth(font(10.5f), s);
    };
    float lx = plot.getX() + 6.0f;
    lx = legend(lx, juce::Colour(0xffa8efe3), tr(T::DShortTerm));
    lx = legend(lx, colours::teal.withAlpha(0.6f), tr(T::DMomentary));
    legend(lx, juce::Colour(0xff8d8a83), tr(T::DOriginal));
}

// ---------------------------------------------------------------- Spectre
void MainDisplay::paintSpectrum(juce::Graphics& g, juce::Rectangle<float>) {
    const float dbRange = 12.0f;
    auto yCurve = [&](float db) { return plot.getCentreY() - db / dbRange * plot.getHeight() * 0.5f; };
    auto yAn = [&](float db) { return plot.getBottom() - (juce::jlimit(kAnBottom, kAnTop, db) - kAnBottom) / (kAnTop - kAnBottom) * plot.getHeight(); };
    // frequency grid
    g.setFont(font(10.0f));
    for (float f : { 30.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f }) {
        const float x = freqToX(f);
        g.setColour(juce::Colours::white.withAlpha(f == 100.0f || f == 1000.0f || f == 10000.0f ? 0.09f : 0.05f));
        g.drawVerticalLine((int) x, plot.getY(), plot.getBottom());
        g.setColour(colours::dim);
        g.drawText(f >= 1000.0f ? juce::String((int) (f / 1000.0f)) + "k" : juce::String((int) f), (int) x - 16, (int) plot.getBottom() + 1, 32, 12, juce::Justification::centred);
    }
    for (float db : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f }) {
        const float y = yCurve(db);
        g.setColour(juce::Colours::white.withAlpha(db == 0.0f ? 0.10f : 0.045f));
        g.drawHorizontalLine((int) y, plot.getX(), plot.getRight());
        g.setColour(colours::dim);
        g.drawText((db > 0 ? "+" : "") + juce::String((int) db), (int) plot.getX() - 30, (int) y - 6, 26, 12, juce::Justification::centredRight);
    }
    // analyser
    const int mode = proc.analyserMode;
    auto drawAn = [&](const Analyser& a, juce::Colour fillC, juce::Colour lineC, bool filled) {
        if (a.shown.empty()) return;
        juce::Path p;
        for (size_t c = 0; c < a.shown.size(); ++c) {
            const float x = plot.getX() + (float) c, y = yAn(a.shown[c]);
            if (c == 0) p.startNewSubPath(x, y); else p.lineTo(x, y);
        }
        if (filled) {
            juce::Path f = p;
            f.lineTo(plot.getRight(), plot.getBottom()); f.lineTo(plot.getX(), plot.getBottom()); f.closeSubPath();
            juce::ColourGradient gr(fillC, 0, plot.getY(), fillC.withAlpha(0.0f), 0, plot.getBottom(), false);
            g.setGradientFill(gr);
            g.fillPath(f);
        }
        g.setColour(lineC);
        g.strokePath(p, juce::PathStrokeType(1.0f));
    };
    if (mode == 2) drawAn(pre, juce::Colours::white.withAlpha(0.05f), juce::Colour(0xff8d8a83).withAlpha(0.6f), false);
    if (mode >= 1) drawAn(post, colours::teal.withAlpha(0.20f), colours::teal.withAlpha(0.75f), true);

    // the curve aimed at: reference song, else the assistant's target
    std::array<float, assist::kBands> aim {};
    bool haveAim = false;
    const auto rp = proc.referenceProfile();
    if (rp.valid) { aim = rp.curve; haveAim = true; }
    else if (proc.hasDiagnosis()) { aim = proc.lastDiagnosis().target; haveAim = true; }
    if (haveAim && ! post.shown.empty()) {
        // align on the analyser around 500 Hz .. 1.6 kHz
        float sum = 0; int cnt = 0;
        for (size_t c = 0; c < post.shown.size(); ++c) {
            const float f = xToFreq(plot.getX() + (float) c);
            if (f >= 500.0f && f <= 1600.0f) { sum += post.shown[c]; ++cnt; }
        }
        const float base = cnt > 0 ? sum / (float) cnt : -40.0f;
        if (base > kAnBottom + 10.0f) {
            juce::Path p;
            const auto& fc = assist::bandCentres();
            for (int b = 0; b < assist::kBands - 1; ++b) {
                const float x = freqToX(fc[(size_t) b]);
                const float y = yAn(base + aim[(size_t) b] + 1.5f * std::log2(fc[(size_t) b] / 1000.0f) - 6.0f);
                if (b == 0) p.startNewSubPath(x, y); else p.lineTo(x, y);
            }
            juce::Path dash;
            const float dl[] = { 5.0f, 4.0f };
            juce::PathStrokeType(1.5f, juce::PathStrokeType::curved).createDashedStroke(dash, p, dl, 2);
            g.setColour(juce::Colour(0xffc9a0f0).withAlpha(0.85f));
            g.fillPath(dash);
        }
    }

    // correction curves (centre and sides)
    const auto prm = proc.currentParams();
    const double sr = columnsSr > 0 ? columnsSr : 48000.0;
    juce::Path mid, side;
    bool sidesDiffer = false;
    for (int c = 0; c <= (int) plot.getWidth(); c += 2) {
        const float x = plot.getX() + (float) c, f = xToFreq(x);
        const float dm = (float) dsp::MasterEngine::eqResponseDb(prm, f, sr, false) + (prm.eqOn ? 0.0f : 0.0f);
        const float ds = (float) dsp::MasterEngine::eqResponseDb(prm, f, sr, true);
        if (std::abs(dm - ds) > 0.05f) sidesDiffer = true;
        const float ym = yCurve(juce::jlimit(-dbRange, dbRange, dm)), ys = yCurve(juce::jlimit(-dbRange, dbRange, ds));
        if (c == 0) { mid.startNewSubPath(x, ym); side.startNewSubPath(x, ys); } else { mid.lineTo(x, ym); side.lineTo(x, ys); }
    }
    if (sidesDiffer) {
        g.setColour(juce::Colour(0xff6fa8e0).withAlpha(0.9f));
        g.strokePath(side, juce::PathStrokeType(1.6f));
    }
    g.setColour(colours::accent.withAlpha(0.25f));
    g.strokePath(mid, juce::PathStrokeType(5.0f));
    g.setColour(prm.eqOn ? colours::accent : colours::dim);
    g.strokePath(mid, juce::PathStrokeType(2.0f));

    // legend
    auto legend = [&](float x, juce::Colour c, const juce::String& s) {
        g.setColour(c);
        g.fillRoundedRectangle(x, plot.getY() + 4.0f, 14.0f, 3.0f, 1.5f);
        g.setColour(colours::muted);
        g.setFont(font(10.5f));
        g.drawText(s, (int) x + 18, (int) plot.getY() - 2, 140, 14, juce::Justification::centredLeft);
        return x + 24.0f + juce::GlyphArrangement::getStringWidth(font(10.5f), s);
    };
    float lx = plot.getX() + 6.0f;
    if (mode == 2) lx = legend(lx, juce::Colour(0xff8d8a83), tr(T::DBefore));
    if (mode >= 1) lx = legend(lx, colours::teal, tr(T::DAfter));
    lx = legend(lx, colours::accent, tr(T::DCorrection) + (sidesDiffer ? " (M)" : ""));
    if (sidesDiffer) lx = legend(lx, juce::Colour(0xff6fa8e0), tr(T::DCorrection) + " (S)");
    if (haveAim) legend(lx, juce::Colour(0xffc9a0f0), rp.valid ? tr(T::DReference) : tr(T::DTarget));
}

// ---------------------------------------------------------------- Stéréo
void MainDisplay::paintStereo(juce::Graphics& g, juce::Rectangle<float>) {
    const float corr = proc.engine().tele.corr.load(), wdb = proc.engine().tele.widthDb.load();
    auto area = plot.withTrimmedBottom(34.0f).withTrimmedTop(20.0f);
    const float R = std::min(area.getHeight() - 6.0f, area.getWidth() * 0.5f - 30.0f);
    const juce::Point<float> c(area.getCentreX(), area.getBottom() - 2.0f);
    // half-disc frame with L / M / R axes
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    for (float k : { 0.33f, 0.66f, 1.0f }) {
        juce::Path arc;
        arc.addCentredArc(c.x, c.y, R * k, R * k, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
        g.strokePath(arc, juce::PathStrokeType(1.0f));
    }
    for (float a : { -0.785f, 0.0f, 0.785f }) {
        const auto e = c.getPointOnCircumference(R, a);
        g.drawLine({ c, e }, 1.0f);
    }
    g.setColour(colours::dim);
    g.setFont(font(10.5f, true));
    { const auto e = c.getPointOnCircumference(R + 10.0f, -0.785f); g.drawText("L", (int) e.x - 8, (int) e.y - 7, 16, 14, juce::Justification::centred); }
    { const auto e = c.getPointOnCircumference(R + 10.0f, 0.785f); g.drawText("R", (int) e.x - 8, (int) e.y - 7, 16, 14, juce::Justification::centred); }
    { const auto e = c.getPointOnCircumference(R + 10.0f, 0.0f); g.drawText("M", (int) e.x - 8, (int) e.y - 7, 16, 14, juce::Justification::centred); }
    // the points: x = side, y = mid (absolute, as a half-disc goniometer)
    const float k = R * 0.95f / (scopePeak * 1.4142f);
    for (size_t i = 0; i < scopeL.size(); ++i) {
        const float l = scopeL[i], r = scopeR[i];
        float m = (l + r) * 0.7071f, s = (r - l) * 0.7071f;
        if (m < 0) { m = -m; s = -s; }
        const float x = c.x + s * k, y = c.y - m * k;
        g.setColour(colours::teal.withAlpha(0.35f));
        g.fillRect(x, y, 1.6f, 1.6f);
    }
    // correlation bar
    const auto bar = juce::Rectangle<float>(plot.getX() + 60.0f, plot.getBottom() - 18.0f, plot.getWidth() - 200.0f, 10.0f);
    g.setColour(juce::Colour(0xff101213));
    g.fillRoundedRectangle(bar, 4.0f);
    const float cx = bar.getCentreX(), vx = bar.getX() + (corr + 1.0f) * 0.5f * bar.getWidth();
    g.setColour(corr < 0.0f ? colours::red : corr < 0.3f ? colours::accent : colours::teal);
    g.fillRoundedRectangle(juce::Rectangle<float>(std::min(cx, vx), bar.getY() + 1.0f, std::abs(vx - cx) + 2.0f, bar.getHeight() - 2.0f), 3.0f);
    g.setColour(juce::Colours::white.withAlpha(0.3f));
    g.drawVerticalLine((int) cx, bar.getY() - 2.0f, bar.getBottom() + 2.0f);
    g.setColour(colours::dim);
    g.setFont(font(10.0f));
    g.drawText("-1", (int) bar.getX() - 22, (int) bar.getY() - 2, 18, 14, juce::Justification::centredRight);
    g.drawText("+1", (int) bar.getRight() + 4, (int) bar.getY() - 2, 18, 14, juce::Justification::centredLeft);
    g.setColour(colours::muted);
    g.setFont(font(11.0f));
    g.drawText(tr(T::DCorr), (int) plot.getX() - 18, (int) bar.getY() - 3, 74, 16, juce::Justification::centredLeft);
    g.drawText(juce::String(corr, 2) + "   " + tr(T::DWidth) + " S/M " + juce::String(wdb, 1) + " dB",
               (int) bar.getRight() + 26, (int) bar.getY() - 3, 160, 16, juce::Justification::centredLeft);
}

} // namespace mbaawka::ui
