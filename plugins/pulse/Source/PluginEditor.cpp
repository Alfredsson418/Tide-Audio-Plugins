// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/BandDisplay.h"
#include "ui/PulseView.h"

namespace tide::pulse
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
class TidePulseEditor::Content final : public juce::Component
{
public:
    explicit Content (TidePulseProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          headerGlass (backdrop, {}, style (18.0f)),
          rateGlass (backdrop, "Rate", style (18.0f)),
          shapeGlass (backdrop, "Shape", style (18.0f)),
          bandGlass (backdrop, "Band", style (18.0f)),
          mode (param (state, ids::mode), modeNames()),
          sync (param (state, ids::sync), "Sync"),
          rate (param (state, ids::rate), "Rate"),
          note (param (state, ids::note), "Note"),
          phase (param (state, ids::phase), "Phase"),
          stereo (param (state, ids::stereo), "Stereo"),
          shape (param (state, ids::shape), { "Sine", "Tri", "Square", "Up", "Down" }),
          depth (param (state, ids::depth), "Depth"),
          smooth (param (state, ids::smooth), "Smooth"),
          lowOn (param (state, ids::lowOn), "Low Edge"),
          lowFreq (param (state, ids::lowFreq), "Low Edge"),
          highOn (param (state, ids::highOn), "High Edge"),
          highFreq (param (state, ids::highFreq), "High Edge"),
          split (param (state, ids::split), "Split")
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &rateGlass, &shapeGlass, &bandGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &mode, &sync, &rate, &note, &phase, &stereo,
                                                                 &shape, &depth, &smooth, &band, &lowOn, &lowFreq, &highOn, &highFreq, &split };
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            c->setBufferedToImage (true);
        }

        for (auto* k : { &lowFreq, &highFreq })
            k->setCaptionVisible (false);

        mode.setTooltip ("Tremolo moves the level. Pan moves the sound between left and right at equal power, so it keeps its "
                         "loudness in the middle (Tremolo with Stereo at 180° dips there instead). Harmonic moves the lows and "
                         "highs in turn, like a vintage amp.");
        sync.setTooltip ("Follow the song's tempo with a note value; while the song plays, the cycle locks to it. Off: set the rate in Hz.");
        phase.getSlider().setTooltip ("Where in the beat the cycle starts.");
        stereo.getSlider().setTooltip ("Runs the right channel ahead of the left. 180° alternates them. Not in Pan, which already moves them apart.");
        shape.setTooltip ("The wave: sine, triangle, square, ramp up (a pump on the beat) or ramp down.");
        smooth.getSlider().setTooltip ("Rounds the square's and ramps' edges and bends the triangle toward a sine.");
        lowOn.setTooltip ("Only modulate above this frequency.");
        highOn.setTooltip ("Only modulate below this frequency.");
        split.getSlider().setTooltip ("Harmonic mode: where the lows end and the highs begin.");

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

    /** playheadCycles: 0..PulseView::kCycles; gains[channel][A, B]. */
    void frame (float playheadCycles, const std::array<std::array<float, 2>, 2>& gains, float inputDb, float dt)
    {
        const auto params = reader.read();
        const float bpm = processor.ui.bpm.load();
        const bool locked = params.sync && processor.ui.playing.load();
        rate.setVisible (! params.sync);
        note.setVisible (params.sync);
        stereo.setAlpha (params.mode == dsp::Mode::pan ? 0.4f : 1.0f); // pan moves the channels in opposite directions on its own
        split.setAlpha (params.mode == dsp::Mode::harmonic ? 1.0f : 0.4f);
        // Controls that do nothing now step back, but stay reachable to set up a change.
        smooth.setAlpha (params.shape == dsp::Shape::sine ? 0.4f : 1.0f); // a sine has no edges to round
        lowFreq.setAlpha (params.lowEdgeOn ? 1.0f : 0.4f);
        highFreq.setAlpha (params.highEdgeOn ? 1.0f : 0.4f);

        // What the two curves show: left and right, or the lows and highs (of the left channel).
        const bool harmonic = params.mode == dsp::Mode::harmonic;
        const std::array<float, 2> shown { gains[0][0], harmonic ? gains[0][1] : gains[1][0] };
        view.setFrame (params, bpm, playheadCycles, locked, shown);
        band.setParams (params);

        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = view.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (view);
            repaint();
        }
        updateLights (params, shown, inputDb, dt);

        const auto status = ! params.sync ? Status::free : (locked ? Status::locked : Status::waiting);
        if (status != syncStatus)
        {
            syncStatus = status;
            repaint (statusArea.toNearestInt());
        }
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // Header text sits directly on the header glass.
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Pulse");

        g.setFont (Fonts::caption (9.5f));
        g.setColour (colours::textDim);
        g.drawText ("MODE", modeCaption, juce::Justification::centredRight, false);

        const auto led = statusArea.withSizeKeepingCentre (7.0f, 7.0f).withX (statusArea.getX());
        const auto [ledColour, label] = [&]() -> std::pair<juce::Colour, const char*> {
            switch (syncStatus)
            {
                case Status::locked:  return { colours::accent, "Locked to the song" };
                case Status::waiting: return { colours::accentSoft, "Synced, runs free until the song plays" };
                case Status::free:    break;
            }
            return { colours::textFaint, "Free running" };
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
            // Presets sit next to the wordmark, leaving the status line room for its longest message.
            presets.setBounds (h.withTrimmedLeft (170).withWidth (250).withSizeKeepingCentre (250, 28));
            mode.setBounds (h.removeFromRight (264).withSizeKeepingCentre (264, 26));
            modeCaption = h.removeFromRight (56).toFloat().withTrimmedRight (10.0f);
            statusArea = juce::Rectangle<float> ((float) presets.getRight() + 24.0f, (float) h.getY(), modeCaption.getX() - (float) presets.getRight() - 24.0f, (float) h.getHeight());
        }

        // What is left between the header and the lower glass is the clear view of the wave.
        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 360.0f });

        rateGlass.setGlassBounds ({ 10, 424, 280, 206 });
        shapeGlass.setGlassBounds ({ 298, 424, 300, 206 });
        bandGlass.setGlassBounds ({ 606, 424, 384, 206 });
        layoutRate (rateGlass.getContentBounds());
        layoutShape (shapeGlass.getContentBounds());
        layoutBand (bandGlass.getContentBounds());
    }

private:
    enum class Status { free, waiting, locked };

    static glass::SurfaceStyle style (float cornerRadius)
    {
        glass::SurfaceStyle s;
        s.cornerRadius = cornerRadius;
        return s;
    }

    void layoutRate (juce::Rectangle<int> area)
    {
        sync.setBounds (rateGlass.getCaptionBounds().removeFromRight (64).withSizeKeepingCentre (64, 20));
        const int w = area.getWidth() / 3;
        const auto first = area.removeFromLeft (w).reduced (2, 0);
        rate.setBounds (first);
        note.setBounds (first);
        phase.setBounds (area.removeFromLeft (w).reduced (2, 0));
        stereo.setBounds (area.reduced (2, 0));
    }

    void layoutShape (juce::Rectangle<int> area)
    {
        shape.setBounds (area.removeFromTop (26).reduced (4, 0));
        area.removeFromTop (8);
        const int w = area.getWidth() / 2;
        depth.setBounds (area.removeFromLeft (w).reduced (4, 0));
        smooth.setBounds (area.reduced (4, 0));
    }

    void layoutBand (juce::Rectangle<int> area)
    {
        band.setBounds (area.removeFromTop (54).reduced (4, 0));
        area.removeFromTop (6);
        const int w = area.getWidth() / 3;
        auto column = [] (juce::Rectangle<int> col, tide::PowerButton& on, tide::Knob& knob)
        {
            on.setBounds (col.removeFromTop (22).reduced (6, 0));
            knob.setBounds (col);
        };
        column (area.removeFromLeft (w), lowOn, lowFreq);
        column (area.removeFromLeft (w), highOn, highFreq);
        // Line the Split dial up with the edge dials: their 22 px switch row vs. its 15 px caption.
        split.setBounds (area.withTrimmedTop (22 - 15));
    }

    //==============================================================================
    // Light behind the glass follows the pulse: in the accent, on the left with the left channel's
    // gain and on the right with the right's, so pan sweeps it across the window and a stereo
    // offset makes it alternate. In harmonic mode the lows light the left and the highs the right.
    // Scaled by the input, so silence stays dark. Drawn into the small blurred backdrop, so it
    // costs a few gradients on a quarter-size image, not a recapture.
    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt)
        {
            // Quick both ways: the light has to keep up with a 20 Hz chop, not breathe.
            const float tau = target > value ? 0.010f : 0.025f;
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };

    void updateLights (const dsp::EngineParams& params, std::array<float, 2> shown, float inputDb, float dt)
    {
        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const float presence = juce::jmap (juce::jlimit (-60.0f, -18.0f, inputDb), -60.0f, -18.0f, 0.0f, 1.0f);
        const float full = params.mode == dsp::Mode::pan ? 1.41421356f : 1.0f;
        leftLight.follow (presence * juce::jlimit (0.0f, 1.0f, shown[0] / full), dt);
        rightLight.follow (presence * juce::jlimit (0.0f, 1.0f, shown[1] / full), dt);

        const float y = (float) rateGlass.getGlassBoundsInParent().getY() + 70.0f;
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
            light ({ 230.0f, y }, 300.0f, colours::accent, 0.55f * leftLight.value);
            light ({ 770.0f, y }, 300.0f, colours::accent, 0.55f * rightLight.value);
        });

        for (auto* glass : { &rateGlass, &shapeGlass, &bandGlass })
            glass->repaint();
    }

    TidePulseProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    PulseView view;
    tide::GlassPanel headerGlass, rateGlass, shapeGlass, bandGlass;

    juce::ComboBox presets;
    tide::Segmented mode;
    tide::PowerButton sync;
    tide::Knob rate, note, phase, stereo;
    tide::Segmented shape;
    tide::Knob depth, smooth;
    BandDisplay band;
    tide::PowerButton lowOn;
    tide::Knob lowFreq;
    tide::PowerButton highOn;
    tide::Knob highFreq, split;

    Light leftLight, rightLight;

    juce::Rectangle<float> modeCaption, statusArea;
    Status syncStatus = Status::free;
};

//==============================================================================
TidePulseEditor::TidePulseEditor (TidePulseProcessor& p)
    : juce::AudioProcessorEditor (p),
      pulseProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) pulseProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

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

TidePulseEditor::~TidePulseEditor() { setLookAndFeel (nullptr); }

void TidePulseEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TidePulseEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    pulseProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TidePulseEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    // The input maximum since the last frame. If no block has been processed since then it is
    // just the reset value, not real silence, so keep showing the previous frame's.
    auto& ui = pulseProcessor.ui;
    const auto blocks = ui.blocksProcessed.load (std::memory_order_acquire);
    const float input = ui.inputDb.exchange (-120.0f);
    const bool fresh = blocks != lastBlockCount || input > -120.0f;
    lastBlockCount = blocks;
    if (fresh)
    {
        heldInput = input;
        secondsWithoutAudio = 0.0f;
    }
    else if ((secondsWithoutAudio += dt) > 0.25f)
        heldInput = -120.0f; // the host has stopped calling us (e.g. transport stopped)

    // Count whole cycles so the playhead runs across both cycles the display shows.
    const float phase = ui.phase.load();
    if (phase < lastPhase - 0.5f)
        ++cycleCount;
    else if (phase > lastPhase + 0.5f)
        --cycleCount; // the playhead moved back
    lastPhase = phase;
    const int shownCycle = ((cycleCount % PulseView::kCycles) + PulseView::kCycles) % PulseView::kCycles;

    const std::array<std::array<float, 2>, 2> gains { { { ui.gainLA.load(), ui.gainLB.load() }, { ui.gainRA.load(), ui.gainRB.load() } } };
    content->frame ((float) shownCycle + phase, gains, heldInput, dt);
}
} // namespace tide::pulse
