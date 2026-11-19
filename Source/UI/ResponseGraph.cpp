#include "ResponseGraph.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace openref
{

namespace
{
const juce::Colour kBgColor       = juce::Colour(0xff0f1216);
const juce::Colour kPanelBorder   = juce::Colour(0xff252b36);
const juce::Colour kGridMajor     = juce::Colour(0xff242a34);
const juce::Colour kGridMinor     = juce::Colour(0xff191e26);
const juce::Colour kZeroLine      = juce::Colour(0xff384252);
const juce::Colour kRawColor      = juce::Colour(0xff94a3b8);
const juce::Colour kCalColor      = juce::Colour(0xff38bdf8);
const juce::Colour kTransColor    = juce::Colour(0xfff59e0b);
const juce::Colour kNetColor      = juce::Colour(0xff10b981);
const juce::Colour kPreFftColor   = juce::Colour(0x6694a3b8);
const juce::Colour kPostFftColor  = juce::Colour(0x9938bdf8);
} // namespace

ResponseGraph::ResponseGraph(DualStageEngine& engineRef)
    : engine(engineRef)
{
    for (int i = 0; i < kFftSize; ++i)
    {
        hannWindow[static_cast<size_t>(i)] =
            0.5f * (1.0f - std::cos(2.0f * std::numbers::pi_v<float>
                                    * static_cast<float>(i)
                                    / static_cast<float>(kFftSize - 1)));
    }
    preMagDb.fill(-90.0f);
    postMagDb.fill(-90.0f);

    auto setupToggle = [this](juce::TextButton& btn, juce::Colour col, bool defaultOn)
    {
        btn.setClickingTogglesState(true);
        btn.setToggleState(defaultOn, juce::dontSendNotification);
        btn.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff181c23));
        btn.setColour(juce::TextButton::buttonOnColourId, col.withAlpha(0.24f));
        btn.setColour(juce::TextButton::textColourOffId, juce::Colour(0xff7b8798));
        btn.setColour(juce::TextButton::textColourOnId, col);
        btn.onClick = [this]() { repaint(); };
        addAndMakeVisible(btn);
    };

    setupToggle(btnRaw, kRawColor, true);
    setupToggle(btnCal, kCalColor, true);
    setupToggle(btnTrans, kTransColor, true);
    setupToggle(btnNet, kNetColor, true);
    setupToggle(btnPreFft, kRawColor, false);
    setupToggle(btnPostFft, kCalColor, true);

    snapshot = engine.getDisplayCurvesSnapshot();
    startTimerHz(60);
}

ResponseGraph::~ResponseGraph()
{
    stopTimer();
}

void ResponseGraph::updateSpectrum(bool isPre)
{
    auto& ring = isPre ? preRing : postRing;
    int& writePos = isPre ? preWritePos : postWritePos;
    auto& magDb = isPre ? preMagDb : postMagDb;

    const int popped = isPre
                           ? engine.popPreFftSamples(fifoPopTemp.data(), static_cast<int>(fifoPopTemp.size()))
                           : engine.popPostFftSamples(fifoPopTemp.data(), static_cast<int>(fifoPopTemp.size()));

    if (popped <= 0)
        return;

    for (int i = 0; i < popped; ++i)
    {
        ring[static_cast<size_t>(writePos)] = fifoPopTemp[static_cast<size_t>(i)];
        if (++writePos >= kFftSize)
            writePos = 0;
    }

    const bool wantDraw = isPre ? btnPreFft.getToggleState() : btnPostFft.getToggleState();
    if (!wantDraw)
        return;

    fftScratch.fill(0.0f);
    for (int i = 0; i < kFftSize; ++i)
    {
        const int idx = (writePos + i) % kFftSize;
        fftScratch[static_cast<size_t>(i)] = ring[static_cast<size_t>(idx)]
                                             * hannWindow[static_cast<size_t>(i)];
    }

    fft.performFrequencyOnlyForwardTransform(fftScratch.data(), true);

    // Coherent gain of Hann window is 0.5 * N
    const float invNorm = 2.0f / static_cast<float>(kFftSize);
    for (int b = 0; b <= kFftSize / 2; ++b)
    {
        const float mag = fftScratch[static_cast<size_t>(b)] * invNorm;
        const float db = std::clamp(20.0f * std::log10(std::max(mag, 1.0e-5f)), -96.0f, 12.0f);
        magDb[static_cast<size_t>(b)] = magDb[static_cast<size_t>(b)] * 0.72f + db * 0.28f;
    }
}

void ResponseGraph::timerCallback()
{
    snapshot = engine.getDisplayCurvesSnapshot();
    updateSpectrum(true);
    updateSpectrum(false);
    repaint();
}

juce::Rectangle<float> ResponseGraph::getPlotArea() const noexcept
{
    return getLocalBounds().toFloat().reduced(10.0f, 10.0f).withTrimmedLeft(36.0f).withTrimmedTop(28.0f).withTrimmedBottom(22.0f).withTrimmedRight(10.0f);
}

float ResponseGraph::freqToX(double freqHz, juce::Rectangle<float> plotArea) const noexcept
{
    const double clamped = std::clamp(freqHz, 20.0, 20000.0);
    const double norm = std::log10(clamped / 20.0) / std::log10(20000.0 / 20.0);
    return plotArea.getX() + static_cast<float>(norm) * plotArea.getWidth();
}

double ResponseGraph::xToFreq(float x, juce::Rectangle<float> plotArea) const noexcept
{
    const double norm = std::clamp(static_cast<double>(x - plotArea.getX()) / std::max(1.0, static_cast<double>(plotArea.getWidth())), 0.0, 1.0);
    return 20.0 * std::pow(1000.0, norm);
}

float ResponseGraph::dbToY(double db, juce::Rectangle<float> plotArea) const noexcept
{
    const double clamped = std::clamp(db, -24.0, 24.0);
    const double norm = (24.0 - clamped) / 48.0;
    return plotArea.getY() + static_cast<float>(norm) * plotArea.getHeight();
}

double ResponseGraph::yToDb(float y, juce::Rectangle<float> plotArea) const noexcept
{
    const double norm = std::clamp(static_cast<double>(y - plotArea.getY()) / std::max(1.0, static_cast<double>(plotArea.getHeight())), 0.0, 1.0);
    return 24.0 - norm * 48.0;
}

void ResponseGraph::resized()
{
    auto topBar = getLocalBounds().reduced(12, 8).removeFromTop(24);
    const int btnW = 66;
    const int gap = 6;
    auto rightStrip = topBar.removeFromRight(btnW * 6 + gap * 5);

    btnRaw.setBounds(rightStrip.removeFromLeft(btnW));
    rightStrip.removeFromLeft(gap);
    btnCal.setBounds(rightStrip.removeFromLeft(btnW));
    rightStrip.removeFromLeft(gap);
    btnTrans.setBounds(rightStrip.removeFromLeft(btnW));
    rightStrip.removeFromLeft(gap);
    btnNet.setBounds(rightStrip.removeFromLeft(btnW));
    rightStrip.removeFromLeft(gap);
    btnPreFft.setBounds(rightStrip.removeFromLeft(btnW));
    rightStrip.removeFromLeft(gap);
    btnPostFft.setBounds(rightStrip.removeFromLeft(btnW));
}

void ResponseGraph::mouseMove(const juce::MouseEvent& event)
{
    mouseInside = true;
    mousePos = event.position;
    repaint();
}

void ResponseGraph::mouseExit(const juce::MouseEvent&)
{
    mouseInside = false;
    repaint();
}

void ResponseGraph::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour(kBgColor);
    g.fillRoundedRectangle(bounds, 8.0f);
    g.setColour(kPanelBorder);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 8.0f, 1.0f);

    const auto plot = getPlotArea();
    if (plot.getWidth() <= 10.0f || plot.getHeight() <= 10.0f)
        return;

    const auto fontSmall = juce::Font(juce::FontOptions(11.0f));
    g.setFont(fontSmall);

    // Legend / title
    g.setColour(juce::Colour(0xff94a3b8));
    g.drawText("FREQUENCY RESPONSE (20 Hz - 20 kHz, +/-24 dB)",
               14, 10, 320, 20, juce::Justification::centredLeft);

    // Horizontal dB grid lines
    for (int db = -24; db <= 24; db += 6)
    {
        const float y = dbToY(static_cast<double>(db), plot);
        g.setColour(db == 0 ? kZeroLine : kGridMajor);
        g.drawHorizontalLine(static_cast<int>(std::round(y)), plot.getX(), plot.getRight());

        g.setColour(juce::Colour(0xff64748b));
        const auto label = (db > 0 ? "+" : "") + juce::String(db);
        g.drawText(label, 6, static_cast<int>(y) - 7, 34, 14, juce::Justification::centredRight);
    }

    // Vertical log frequency grid lines
    const std::array<double, 28> minorFreqs = {
        20, 30, 40, 50, 60, 70, 80, 90,
        100, 200, 300, 400, 500, 600, 700, 800, 900,
        1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 20000
    };
    const std::array<double, 10> labeledFreqs = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };

    for (double f : minorFreqs)
    {
        const float x = freqToX(f, plot);
        const bool isDecade = (f == 20 || f == 100 || f == 1000 || f == 10000 || f == 20000);
        g.setColour(isDecade ? kGridMajor : kGridMinor);
        g.drawVerticalLine(static_cast<int>(std::round(x)), plot.getY(), plot.getBottom());
    }

    for (double f : labeledFreqs)
    {
        const float x = freqToX(f, plot);
        const auto txt = f >= 1000.0 ? juce::String(static_cast<int>(f / 1000.0)) + "k"
                                     : juce::String(static_cast<int>(f));
        g.setColour(juce::Colour(0xff64748b));
        g.drawText(txt, static_cast<int>(x) - 18, static_cast<int>(plot.getBottom()) + 4, 36, 14,
                   juce::Justification::centred);
    }

    // Clip curves to plot bounds
    g.saveState();
    g.reduceClipRegion(plot.toNearestInt());

    // Optional live FFT spectrum overlays (mapped -72..0 dBFS -> bottom..top of plot)
    auto drawSpectrum = [&](const std::array<float, kFftSize / 2 + 1>& magDb,
                            juce::Colour strokeCol,
                            bool fillUnder)
    {
        juce::Path p;
        const double binHz = sampleRate / static_cast<double>(kFftSize);
        const int numPx = static_cast<int>(plot.getWidth());
        for (int px = 0; px <= numPx; px += 2)
        {
            const float x = plot.getX() + static_cast<float>(px);
            const double f = xToFreq(x, plot);
            const double fBin = std::clamp(f / binHz, 1.0, static_cast<double>(kFftSize / 2 - 1));
            const int b0 = static_cast<int>(std::floor(fBin));
            const int b1 = b0 + 1;
            const double alpha = fBin - static_cast<double>(b0);
            const float db = magDb[static_cast<size_t>(b0)]
                             + static_cast<float>(alpha) * (magDb[static_cast<size_t>(b1)] - magDb[static_cast<size_t>(b0)]);

            const float normY = std::clamp((0.0f - db) / 72.0f, 0.0f, 1.0f);
            const float y = plot.getY() + normY * plot.getHeight();
            if (px == 0)
                p.startNewSubPath(x, y);
            else
                p.lineTo(x, y);
        }

        if (fillUnder)
        {
            juce::Path fillPath(p);
            fillPath.lineTo(plot.getRight(), plot.getBottom());
            fillPath.lineTo(plot.getX(), plot.getBottom());
            fillPath.closeSubPath();
            g.setColour(strokeCol.withAlpha(0.10f));
            g.fillPath(fillPath);
        }

        g.setColour(strokeCol);
        g.strokePath(p, juce::PathStrokeType(1.25f));
    };

    if (btnPreFft.getToggleState())
        drawSpectrum(preMagDb, kPreFftColor, false);
    if (btnPostFft.getToggleState())
        drawSpectrum(postMagDb, kPostFftColor, true);

    auto drawResponseCurve = [&](const std::array<float, kDisplayGridSize>& curveDb,
                                 juce::Colour color,
                                 float strokeWidth,
                                 bool fillToZero)
    {
        juce::Path path;
        for (int i = 0; i < kDisplayGridSize; ++i)
        {
            const float x = freqToX(snapshot.freqs[static_cast<size_t>(i)], plot);
            const float y = dbToY(curveDb[static_cast<size_t>(i)], plot);
            if (i == 0)
                path.startNewSubPath(x, y);
            else
                path.lineTo(x, y);
        }

        if (fillToZero)
        {
            const float zeroY = dbToY(0.0, plot);
            juce::Path area(path);
            area.lineTo(plot.getRight(), zeroY);
            area.lineTo(plot.getX(), zeroY);
            area.closeSubPath();
            g.setColour(color.withAlpha(0.11f));
            g.fillPath(area);
        }

        g.setColour(color);
        g.strokePath(path, juce::PathStrokeType(strokeWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };

    if (btnRaw.getToggleState() && snapshot.hasRawCurve)
        drawResponseCurve(snapshot.rawDb, kRawColor.withAlpha(0.75f), 1.4f, false);

    if (btnCal.getToggleState())
        drawResponseCurve(snapshot.calEqDb, kCalColor, 1.8f, false);

    if (btnTrans.getToggleState())
        drawResponseCurve(snapshot.transDb, kTransColor, 1.8f, false);

    if (btnNet.getToggleState())
        drawResponseCurve(snapshot.netDb, kNetColor, 2.4f, true);

    // Hover crosshair
    if (mouseInside && plot.contains(mousePos))
    {
        g.setColour(juce::Colours::white.withAlpha(0.18f));
        g.drawVerticalLine(static_cast<int>(mousePos.x), plot.getY(), plot.getBottom());
        g.drawHorizontalLine(static_cast<int>(mousePos.y), plot.getX(), plot.getRight());
    }

    g.restoreState();

    // Hover readout pill
    if (mouseInside && plot.contains(mousePos))
    {
        const double f = xToFreq(mousePos.x, plot);
        const double db = yToDb(mousePos.y, plot);
        const auto fStr = f >= 1000.0 ? (juce::String(f / 1000.0, 2) + " kHz")
                                      : (juce::String(f, 0) + " Hz");
        const auto dbStr = (db >= 0.0 ? "+" : "") + juce::String(db, 1) + " dB";

        const auto pill = juce::Rectangle<float>(plot.getX() + 8.0f, plot.getY() + 8.0f, 152.0f, 22.0f);
        g.setColour(juce::Colour(0xd9181c23));
        g.fillRoundedRectangle(pill, 5.0f);
        g.setColour(juce::Colour(0xff334155));
        g.drawRoundedRectangle(pill, 5.0f, 1.0f);
        g.setColour(juce::Colour(0xffe2e8f0));
        g.drawText(fStr + "  |  " + dbStr, pill.toNearestInt(), juce::Justification::centred);
    }
}

} // namespace openref
