// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/AlignView.h"
#include "ui/Controls.h"

namespace tide::align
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

    glass::SurfaceStyle style (float cornerRadius)
    {
        glass::SurfaceStyle s;
        s.cornerRadius = cornerRadius;
        return s;
    }

    float peakDb (float peak) { return 20.0f * std::log10 (peak + 1.0e-6f); }
} // namespace

//==============================================================================
class TideAlignEditor::Content final : public juce::Component
{
public:
    explicit Content (TideAlignProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          view (p.state),
          headerGlass (backdrop, {}, style (18.0f)),
          analyseGlass (backdrop, "Analyse", style (18.0f)),
          timeGlass (backdrop, "Time", style (18.0f)),
          phaseGlass (backdrop, "Phase", style (18.0f)),
          matchGlass (backdrop, "Match", style (18.0f)),
          delay (param (state, ids::delay), "Delay"),
          invert (param (state, ids::invert), { "Normal", "Inverted" }),
          phaseOn (param (state, ids::phase), {}),
          phaseFreq (param (state, ids::phaseFreq), "Frequency")
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &analyseGlass, &timeGlass, &phaseGlass, &matchGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &analyse, &result, &delay, &invert, &detail,
                                                                  &phaseOn, &phaseFreq, &match };
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            c->setBufferedToImage (true);
        }
        delay.setArcOrigin (0.0f);

        analyse.onClick = [this] { processor.startAnalysis(); };
        delay.getSlider().setTooltip ("Moves this track later (+) or earlier (" + juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"))
                                      + "), by up to 20 ms later or 10 ms earlier. Analyse sets it; drag the line on the offset strip to fine-tune.");
        invert.setTooltip ("Turns this track over (polarity). Analyse sets it.");
        phaseOn.setTooltip ("An allpass: turns the phase of the low end against the top, without changing the level, for a pair "
                            "that no delay lines up everywhere (a DI and an amp, a kick in and out).");
        phaseFreq.getSlider().setTooltip ("Where the allpass turns the phase by half a turn. Below it the track is turned less, above it more.");
        detail.setJustificationType (juce::Justification::centred);
        detail.setColour (juce::Label::textColourId, colours::textDim);
        detail.setFont (Fonts::get (11.5f));
        detail.setInterceptsMouseClicks (false, false);

        const auto& factory = getFactoryPresets();
        for (int i = 0; i < (int) factory.size(); ++i)
            presets.addItem (factory[(size_t) i].name, i + 1);
        presets.setTitle ("Factory presets");
        presets.setTooltip ("Factory presets. Save your own with the host's preset menu.");
        presets.onChange = [this] {
            const int index = presets.getSelectedId() - 1;
            if (index >= 0 && index != processor.getCurrentProgram())
                processor.setCurrentProgram (index);
        };
        syncPresetMenu();
    }

    void syncPresetMenu() { presets.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification); }

    void frame (float trackPeak, float keyPeak, float dt)
    {
        const auto params = reader.read();
        auto& ui = processor.ui;
        const double sr = ui.sampleRate.load();
        const bool hasKey = ui.sideChainAvailable.load();
        view.setFrame (params, sr, hasKey);

        if (const auto serial = processor.getScopeSerial(); serial != scopeSerial && processor.readScope (scopeTrack, scopeKey))
        {
            scopeSerial = serial;
            view.setScope (scopeTrack, scopeKey, processor.getScopePreMs(), sr);
        }
        if (const auto serial = processor.getResultSerial(); serial != resultSerial)
        {
            resultSerial = serial;
            view.setResult (processor.getLastResult());
            shownKey = ! hasKey; // force the text below to refresh
        }
        if (hasKey != shownKey || ! juce::approximatelyEqual (sr, shownRate))
        {
            shownKey = hasKey;
            shownRate = sr;
            result.setResult (resultSerial > 0 ? &processor.getLastResult() : nullptr, sr, hasKey);
        }
        analyse.setFill (processor.getCaptureFill(), hasKey);
        analyse.setBusy (processor.isAnalysing());
        analyse.setEnabled (hasKey);

        if (const auto text = formatDelayDetail (params.delayMs, sr); text != detail.getText())
            detail.setText (text, juce::dontSendNotification);
        const float phaseAlpha = params.phase ? 1.0f : 0.4f;
        if (! juce::approximatelyEqual (phaseFreq.getAlpha(), phaseAlpha))
            phaseFreq.setAlpha (phaseAlpha);

        const bool matchValid = ui.matchValid.load (std::memory_order_relaxed);
        const float matchNow = ui.match.load (std::memory_order_relaxed);
        shownMatch += (matchNow - shownMatch) * (1.0f - std::exp (-dt / 0.12f));
        match.setMatch (shownMatch, matchValid && hasKey);

        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = view.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (view);
            repaint();
        }
        updateLights (trackPeak, keyPeak, matchValid && hasKey ? matchNow : 0.0f, dt);

        const auto status = ! hasKey ? Status::none : (peakDb (keyPeak) > -60.0f ? Status::listening : Status::silent);
        if (status != keyStatus)
        {
            keyStatus = status;
            repaint (statusArea.toNearestInt());
        }
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Align");

        const auto led = statusArea.withSizeKeepingCentre (7.0f, 7.0f).withX (statusArea.getX());
        const auto [ledColour, label] = [&]() -> std::pair<juce::Colour, const char*> {
            switch (keyStatus)
            {
                case Status::listening: return { colours::sidechain, "Listening to the key" };
                case Status::silent:    return { colours::sidechain.withAlpha (0.4f), "The key is silent: play the track it is lined up to" };
                case Status::none:      break;
            }
            // Without a key Align still delays and turns the track, but cannot measure: a problem, in red.
            return { colours::warning, "Pick a side chain in the host: the mic to line up to" };
        }();
        g.setColour (ledColour.withAlpha (0.35f));
        g.fillEllipse (led.expanded (2.5f));
        g.setColour (ledColour);
        g.fillEllipse (led);
        g.setColour (colours::textDim);
        g.setFont (Fonts::get (11.0f));
        g.drawText (label, statusArea.withTrimmedLeft (13.0f), juce::Justification::centredLeft, false);
    }

    void resized() override
    {
        // Full-bleed display; glass floats over it with a 10 px gutter.
        view.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            presets.setBounds (h.withTrimmedLeft (170).withWidth (250).withSizeKeepingCentre (250, 28));
            statusArea = juce::Rectangle<float> ((float) presets.getRight() + 24.0f, (float) h.getY(),
                                                 (float) (h.getRight() - presets.getRight() - 24), (float) h.getHeight());
        }

        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 362.0f });

        analyseGlass.setGlassBounds ({ 10, 424, 300, 206 });
        timeGlass.setGlassBounds ({ 318, 424, 330, 206 });
        phaseGlass.setGlassBounds ({ 656, 424, 180, 206 });
        matchGlass.setGlassBounds ({ 844, 424, 146, 206 });

        auto a = analyseGlass.getContentBounds();
        analyse.setBounds (a.removeFromTop (44).reduced (4, 0));
        a.removeFromTop (12);
        result.setBounds (a.reduced (6, 0));

        auto t = timeGlass.getContentBounds();
        delay.setBounds (t.removeFromLeft (140).reduced (10, 4));
        t.removeFromLeft (8);
        auto side = t.withSizeKeepingCentre (t.getWidth(), 60);
        invert.setBounds (side.removeFromTop (26));
        side.removeFromTop (12);
        detail.setBounds (side);

        phaseOn.setBounds (phaseGlass.getCaptionBounds().removeFromRight (40).withSizeKeepingCentre (40, 20));
        phaseFreq.setBounds (phaseGlass.getContentBounds().reduced (24, 4));

        match.setBounds (matchGlass.getContentBounds().reduced (6, 8));
    }

private:
    enum class Status { none, silent, listening };

    //==============================================================================
    // Light behind the glass follows what Align does: violet under Analyse with the key, which it
    // measures against, and Align's magenta under Time and Match as the track lines up with the
    // key, brightest when they are in phase. Drawn into the small blurred backdrop, so it costs a
    // few gradients on a quarter-size image, not a recapture.
    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt)
        {
            const float tau = target > value ? 0.03f : 0.25f;
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };

    void updateLights (float trackPeak, float keyPeak, float matchNow, float dt)
    {
        auto level = [] (float peak) { return juce::jlimit (0.0f, 1.0f, (peakDb (peak) + 50.0f) / 44.0f); };
        keyLight.follow (level (keyPeak), dt);
        // In phase and sounding: the light the track gives off is how alike it is to the key.
        const float inPhase = juce::jlimit (0.0f, 1.0f, matchNow);
        lineLight.follow (inPhase * inPhase * level (std::max (trackPeak, keyPeak)), dt);

        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const float bottom = (float) analyseGlass.getGlassBoundsInParent().getBottom() - 20.0f;
        backdrop.relight ([&] (juce::Graphics& g)
        {
            auto light = [&] (juce::Point<float> c, float radius, juce::Colour colour, float amount)
            {
                if (amount < 0.004f)
                    return;
                juce::ColourGradient grad (colour.withAlpha (amount), c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true);
                grad.addColour (0.45, colour.withAlpha (amount * 0.45f)); // soft shoulder, no hard core
                g.setGradientFill (grad);
                g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c));
            };
            light ({ (float) analyseGlass.getGlassBoundsInParent().getCentreX(), bottom }, 170.0f, colours::sidechain, 0.45f * keyLight.value);
            light ({ (float) timeGlass.getGlassBoundsInParent().getCentreX(), bottom }, 190.0f, colours::accent, 0.5f * lineLight.value);
            light ({ (float) matchGlass.getGlassBoundsInParent().getCentreX(), bottom - 30.0f }, 130.0f, colours::accent, 0.55f * lineLight.value);
        });

        for (auto* glass : { &analyseGlass, &timeGlass, &phaseGlass, &matchGlass })
            glass->repaint();
    }

    TideAlignProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    AlignView view;
    tide::GlassPanel headerGlass, analyseGlass, timeGlass, phaseGlass, matchGlass;

    juce::ComboBox presets;
    AnalyseButton analyse;
    ResultView result;
    tide::Knob delay;
    tide::Segmented invert;
    juce::Label detail;
    tide::PowerButton phaseOn;
    tide::Knob phaseFreq;
    MatchMeter match;

    std::vector<float> scopeTrack, scopeKey;
    std::uint32_t scopeSerial = 0, resultSerial = 0;
    bool shownKey = false;
    double shownRate = 0.0;
    float shownMatch = 0.0f;
    Light keyLight, lineLight;
    juce::Rectangle<float> statusArea;
    Status keyStatus = Status::none;
};

//==============================================================================
TideAlignEditor::TideAlignEditor (TideAlignProcessor& p)
    : juce::AudioProcessorEditor (p),
      alignProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) alignProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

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

    lastFrameTime = juce::Time::getMillisecondCounterHiRes() * 0.001;
}

TideAlignEditor::~TideAlignEditor() { setLookAndFeel (nullptr); }

void TideAlignEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideAlignEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    alignProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideAlignEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    // The peaks since the last frame. If no block has been processed since then they are just the
    // reset values, not real silence, so keep showing the previous frame's for a moment.
    auto& ui = alignProcessor.ui;
    const auto blocks = ui.blocksProcessed.load (std::memory_order_acquire);
    const bool fresh = blocks != lastBlockCount;
    lastBlockCount = blocks;
    const float track = ui.trackPeak.exchange (0.0f), key = ui.keyPeak.exchange (0.0f);
    if (fresh)
    {
        heldTrackPeak = track;
        heldKeyPeak = key;
        secondsWithoutAudio = 0.0f;
    }
    else if ((secondsWithoutAudio += dt) > 0.25f)
    {
        heldTrackPeak = heldKeyPeak = 0.0f; // the host has stopped calling us (e.g. transport stopped)
        ui.matchValid.store (false);
    }

    content->frame (heldTrackPeak, heldKeyPeak, dt);
}
} // namespace tide::align
