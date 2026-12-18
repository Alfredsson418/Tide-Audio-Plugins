// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::press
{
namespace
{
    const juce::Identifier uiWidthProperty { "uiWidth" };

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }
} // namespace

//==============================================================================
class TidePressEditor::Content final : public juce::Component
{
public:
    explicit Content (TidePressProcessor& p)
        : processor (p),
          state (p.state),
          spectrum (state),
          history (param (state, ids::threshold)),
          threshold (param (state, ids::threshold), "Threshold"),
          ratio (param (state, ids::ratio), "Ratio"),
          knee (param (state, ids::knee), "Knee"),
          makeup (param (state, ids::makeup), "Makeup"),
          attack (param (state, ids::attack), "Attack"),
          release (param (state, ids::release), "Release"),
          lookahead (param (state, ids::lookahead), "Lookahead"),
          mix (param (state, ids::mix), "Mix"),
          detection (param (state, ids::detection), { "Peak", "RMS" }),
          lowOn (param (state, ids::lowOn), "Low Edge"),
          lowFreq (param (state, ids::lowFreq), "Low Edge"),
          lowSlope (param (state, ids::lowSlope), { "12", "24", "48" }),
          highOn (param (state, ids::highOn), "High Edge"),
          highFreq (param (state, ids::highFreq), "High Edge"),
          highSlope (param (state, ids::highSlope), { "12", "24", "48" }),
          source (param (state, ids::scSource), { "Internal", "External" }, colours::sidechain),
          hpfOn (param (state, ids::scHpfOn), "High-Pass", colours::sidechain),
          hpfFreq (param (state, ids::scHpfFreq), "High-Pass", colours::sidechain),
          lpfOn (param (state, ids::scLpfOn), "Low-Pass", colours::sidechain),
          lpfFreq (param (state, ids::scLpfFreq), "Low-Pass", colours::sidechain),
          link (param (state, ids::link), "Stereo Link", colours::sidechain),
          listen (param (state, ids::listen), "Listen", colours::sidechain)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &spectrum, &history, &meter, &presets,
                                                                 &threshold, &ratio, &knee, &makeup, &attack, &release, &lookahead, &mix, &detection,
                                                                 &lowOn, &lowFreq, &lowSlope, &highOn, &highFreq, &highSlope,
                                                                 &source, &hpfOn, &hpfFreq, &lpfOn, &lpfFreq, &link, &listen })
            addAndMakeVisible (c);

        makeup.setArcOrigin (0.0f);
        for (auto* k : { &lowFreq, &highFreq, &hpfFreq, &lpfFreq })
            k->setCaptionVisible (false);

        detection.setTooltip ("Peak follows every transient; RMS follows loudness over about 10 ms.");
        source.setTooltip ("External listens to the track chosen in Logic's Side Chain menu (top of the plug-in window).");
        listen.setTooltip ("Hear what the detector hears: the side-chain signal after its filters.");
        link.getSlider().setTooltip ("How much the two channels share one gain reduction. 100% keeps the stereo image steady.");
        lookahead.getSlider().setTooltip ("Lets the compressor react before a transient arrives. The plug-in always reports 10 ms latency so this can be automated.");

        const auto& factory = getFactoryPresets();
        for (int i = 0; i < (int) factory.size(); ++i)
            presets.addItem (factory[(size_t) i].name, i + 1);
        presets.setTitle ("Factory presets");
        presets.setTooltip ("Factory presets. Save your own with Logic's plug-in settings menu.");
        presets.onChange = [this] {
            const int index = presets.getSelectedId() - 1;
            if (index >= 0 && index != processor.getCurrentProgram())
                processor.setCurrentProgram (index);
        };
        syncPresetMenu();
    }

    void syncPresetMenu() { presets.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification); }

    void frame (const std::vector<float>& out, const std::vector<float>& sc, float grDb, float curveGrDb, float scDb, float dt)
    {
        const bool external = param (state, ids::scSource).getValue() >= 0.5f;
        const bool listening = param (state, ids::listen).getValue() >= 0.5f;
        spectrum.setFrame (out, sc, curveGrDb, external || listening || hpfOn.getToggleState() || lpfOn.getToggleState());
        meter.update (grDb, dt);
        history.update (grDb, scDb, dt);

        const bool keyPresent = scDb > -60.0f;
        const auto status = external ? (! processor.ui.externalAvailable.load() ? Status::noBus : (keyPresent ? Status::keyOk : Status::keySilent))
                                     : Status::internal;
        if (status != keyStatus)
        {
            keyStatus = status;
            repaint (statusArea.toNearestInt());
        }
        syncPresetMenu();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::window);
        paint::header (g, header.toFloat());
        paint::wordmark (g, header.toFloat().withTrimmedLeft (18.0f).withWidth (200.0f).reduced (0.0f, 10.0f), "Press");

        paint::panel (g, bandPanel, "Band");
        paint::panel (g, dynamicsPanel, "Dynamics");
        paint::panel (g, sidechainPanel, "Side Chain Filter");

        // Side-chain status next to the source switch.
        g.setFont (Fonts::caption (9.5f));
        g.setColour (colours::textDim);
        g.drawText ("SIDE CHAIN", sourceCaption, juce::Justification::centredRight, false);

        const auto led = statusArea.withSizeKeepingCentre (7.0f, 7.0f).withX (statusArea.getX());
        const auto [ledColour, label] = [&]() -> std::pair<juce::Colour, const char*> {
            switch (keyStatus)
            {
                case Status::keyOk:     return { colours::sidechain, "Key signal" };
                case Status::keySilent: return { colours::textFaint, "No key signal" };
                case Status::noBus:     return { colours::warning, "Choose a Side Chain in Logic" };
                case Status::internal:  break;
            }
            return { colours::accentSoft, "Self-keyed" };
        }();
        g.setColour (ledColour);
        g.fillEllipse (led);
        g.setColour (colours::textDim);
        g.setFont (Fonts::get (11.0f));
        g.drawText (label, statusArea.withTrimmedLeft (13.0f), juce::Justification::centredLeft, false);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        header = r.removeFromTop (46);
        {
            auto h = header.reduced (12, 9);
            presets.setBounds (h.withSizeKeepingCentre (250, 28));
            source.setBounds (h.removeFromRight (176).withSizeKeepingCentre (176, 26));
            sourceCaption = h.removeFromRight (82).toFloat().withTrimmedRight (10.0f);
            statusArea = juce::Rectangle<float> ((float) presets.getRight() + 24.0f, (float) h.getY(), sourceCaption.getX() - (float) presets.getRight() - 24.0f, (float) h.getHeight());
        }

        r.reduce (12, 0);
        r.removeFromTop (10);
        auto display = r.removeFromTop (282);
        meter.setBounds (display.removeFromRight (56));
        display.removeFromRight (8);
        spectrum.setBounds (display);

        r.removeFromTop (8);
        history.setBounds (r.removeFromTop (64));
        r.removeFromTop (8);

        auto panels = r.removeFromTop (212);
        bandPanel = panels.removeFromLeft (288).toFloat();
        panels.removeFromLeft (8);
        sidechainPanel = panels.removeFromRight (288).toFloat();
        panels.removeFromRight (8);
        dynamicsPanel = panels.toFloat();

        layoutBand (contentOf (bandPanel));
        layoutDynamics (contentOf (dynamicsPanel));
        layoutSidechain (contentOf (sidechainPanel));
    }

private:
    enum class Status { internal, keyOk, keySilent, noBus };

    /** Same insets as paint::panel(): 10/8 px padding and a 16 px caption row. */
    static juce::Rectangle<int> contentOf (juce::Rectangle<float> panel) { return panel.reduced (10.0f, 8.0f).withTrimmedTop (16.0f).toNearestInt(); }
    static juce::Rectangle<int> captionRowOf (juce::Rectangle<float> panel) { return panel.reduced (10.0f, 8.0f).withHeight (16.0f).toNearestInt(); }

    void layoutBand (juce::Rectangle<int> area)
    {
        auto column = [] (juce::Rectangle<int> col, tide::PowerButton& on, tide::Knob& knob, tide::Segmented& slope)
        {
            on.setBounds (col.removeFromTop (22).reduced (6, 0));
            slope.setBounds (col.removeFromBottom (22).reduced (6, 0));
            col.reduce (0, 4);
            knob.setBounds (col);
        };
        const int w = area.getWidth() / 2;
        column (area.removeFromLeft (w), lowOn, lowFreq, lowSlope);
        column (area, highOn, highFreq, highSlope);
    }

    void layoutDynamics (juce::Rectangle<int> area)
    {
        detection.setBounds (captionRowOf (dynamicsPanel).removeFromRight (104).withTrimmedTop (-2).withHeight (18));
        auto top = area.removeFromTop (area.getHeight() / 2);
        auto row = [] (juce::Rectangle<int> rowArea, std::initializer_list<tide::Knob*> knobs)
        {
            const int w = rowArea.getWidth() / (int) knobs.size();
            for (auto* k : knobs)
                k->setBounds (rowArea.removeFromLeft (w).reduced (2, 0));
        };
        row (top, { &threshold, &ratio, &knee, &makeup });
        row (area, { &attack, &release, &lookahead, &mix });
    }

    void layoutSidechain (juce::Rectangle<int> area)
    {
        listen.setBounds (captionRowOf (sidechainPanel).removeFromRight (74).withTrimmedTop (-3).withHeight (20));
        const int w = area.getWidth() / 3;
        auto hpf = area.removeFromLeft (w), lpf = area.removeFromLeft (w), lnk = area;
        hpfOn.setBounds (hpf.removeFromTop (22).reduced (4, 0));
        lpfOn.setBounds (lpf.removeFromTop (22).reduced (4, 0));
        hpfFreq.setBounds (hpf.reduced (0, 4));
        lpfFreq.setBounds (lpf.reduced (0, 4));
        link.setBounds (lnk.withTrimmedTop (4).reduced (0, 4));
    }

    TidePressProcessor& processor;
    juce::AudioProcessorValueTreeState& state;

    SpectrumView spectrum;
    HistoryView history;
    GainReductionMeter meter;
    juce::ComboBox presets;

    tide::Knob threshold, ratio, knee, makeup, attack, release, lookahead, mix;
    tide::Segmented detection;
    tide::PowerButton lowOn;
    tide::Knob lowFreq;
    tide::Segmented lowSlope;
    tide::PowerButton highOn;
    tide::Knob highFreq;
    tide::Segmented highSlope;
    tide::Segmented source;
    tide::PowerButton hpfOn;
    tide::Knob hpfFreq;
    tide::PowerButton lpfOn;
    tide::Knob lpfFreq;
    tide::Knob link;
    tide::PowerButton listen;

    juce::Rectangle<int> header;
    juce::Rectangle<float> bandPanel, dynamicsPanel, sidechainPanel, sourceCaption, statusArea;
    Status keyStatus = Status::internal;
};

//==============================================================================
TidePressEditor::TidePressEditor (TidePressProcessor& p)
    : juce::AudioProcessorEditor (p),
      pressProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) pressProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

    setLookAndFeel (&lookAndFeel);
    content = std::make_unique<Content> (p);
    addAndMakeVisible (*content);

    constexpr double aspect = (double) kBaseWidth / (double) kBaseHeight;
    setResizable (true, true);
    setResizeLimits (kBaseWidth * 3 / 4, kBaseHeight * 3 / 4, kBaseWidth * 2, kBaseHeight * 2);
    if (auto* constrainer = getConstrainer())
        constrainer->setFixedAspectRatio (aspect);

    const int width = juce::jlimit (kBaseWidth * 3 / 4, kBaseWidth * 2, savedWidth);
    setSize (width, juce::roundToInt (width / aspect));

    pressProcessor.ui.enabled = true;
    lastFrameTime = juce::Time::getMillisecondCounterHiRes() * 0.001;
}

TidePressEditor::~TidePressEditor()
{
    pressProcessor.ui.enabled = false;
    setLookAndFeel (nullptr);
}

void TidePressEditor::paint (juce::Graphics& g) { g.fillAll (colours::window); }

void TidePressEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    pressProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TidePressEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    const double sr = pressProcessor.ui.sampleRate.load();
    outputAnalyser.update (pressProcessor.ui.output, sr, dt);
    sidechainAnalyser.update (pressProcessor.ui.sidechain, sr, dt);

    // Read the maxima since the last frame. If no block has been processed since then they are
    // just the reset values, not a real 0 dB, so keep showing the previous frame's values.
    // (Reading them as 0 made the display flicker whenever frames outpaced the host's blocks.)
    auto& ui = pressProcessor.ui;
    const auto blocks = ui.blocksProcessed.load (std::memory_order_acquire);
    const float gr = ui.gainReductionDb.exchange (0.0f);
    const float sc = ui.sidechainDb.exchange (-120.0f);
    const bool fresh = blocks != lastBlockCount || gr > 0.0f || sc > -120.0f; // the latter two: a block landed after the count was read
    lastBlockCount = blocks;

    if (fresh)
    {
        heldGainReduction = gr;
        heldSidechain = sc;
        secondsWithoutAudio = 0.0f;
    }
    else if ((secondsWithoutAudio += dt) > 0.25f)
    {
        // The host has stopped calling us (e.g. transport stopped): let the displays fall.
        heldGainReduction = 0.0f;
        heldSidechain = -120.0f;
    }

    // Instant attack, ~50 ms release, like a meter: follows the compressor without jitter.
    curveGainReduction = heldGainReduction >= curveGainReduction
                             ? heldGainReduction
                             : curveGainReduction + (heldGainReduction - curveGainReduction) * (1.0f - std::exp (-dt / 0.05f));

    content->frame (outputAnalyser.getLevels(), sidechainAnalyser.getLevels(), heldGainReduction, curveGainReduction, heldSidechain, dt);
}
} // namespace tide::press
