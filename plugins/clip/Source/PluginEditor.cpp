// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/ClipView.h"

namespace tide::clip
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
} // namespace

//==============================================================================
class TideClipEditor::Content final : public juce::Component
{
public:
    explicit Content (TideClipProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          view (p.state),
          headerGlass (backdrop, {}, style (18.0f)),
          driveGlass (backdrop, "Drive", style (18.0f)),
          clipGlass (backdrop, "Clip", style (18.0f)),
          outputGlass (backdrop, "Output", style (18.0f)),
          drive (param (state, ids::drive), "Drive"),
          ceiling (param (state, ids::ceiling), "Ceiling", colours::reduction),
          softness (param (state, ids::softness), "Softness", colours::reduction),
          oversampling (param (state, ids::oversampling), oversamplingNames),
          hardCeiling (param (state, ids::hardCeiling), "Hard ceiling", colours::reduction),
          output (param (state, ids::output), "Output"),
          mix (param (state, ids::mix), "Mix"),
          match (param (state, ids::match), "Match"),
          listen (param (state, ids::listen), "Clipped", colours::reduction)
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &driveGlass, &clipGlass, &outputGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &drive, &ceiling, &softness, &oversampling, &hardCeiling,
                                                                  &output, &mix, &match, &listen };
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            c->setBufferedToImage (true);
        }
        output.setArcOrigin (0.0f);

        drive.getSlider().setTooltip ("How far the track is pushed into the ceiling. Every dB of drive over it is a dB of peaks clipped off.");
        ceiling.getSlider().setTooltip ("The highest the output can go. Peaks over it are clipped off.");
        softness.getSlider().setTooltip ("0 %: a hard clip, flat at the ceiling, the most edge. Higher: the curve bends gradually into the "
                                         "ceiling, which sounds rounder and adds fewer high harmonics.");
        oversampling.setTooltip ("Clips at a higher rate, so the harmonics clipping makes above the audible range do not fold "
                                 "back down as harsh aliasing. Off sounds grittier; 4x is clean for most material.");
        hardCeiling.setTooltip ("With oversampling, the filters on the way back down can ring a little past the ceiling (up to about "
                                "2 dB when driven hard). On, a last clip catches that, at the cost of some aliasing.");
        output.getSlider().setTooltip ("Level after the clipper.");
        mix.getSlider().setTooltip ("Blends the clipped signal with the dry one, for parallel clipping.");
        match.setTooltip ("Turns the output down by the drive, so you hear what the clipping does at the same level.");
        listen.setTooltip ("Hear only what is clipped off, at the input's level.");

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

    void frame (float clipDb, float outPeak, float dt)
    {
        const auto params = reader.read();

        float in[TideClipProcessor::UiFeed::kChunks], out[TideClipProcessor::UiFeed::kChunks];
        const int n = processor.ui.pullChunks (in, out, TideClipProcessor::UiFeed::kChunks);
        view.pushChunks (in, out, n);
        float drivenPeak = 0.0f;
        for (int i = 0; i < n; ++i)
            drivenPeak = juce::jmax (drivenPeak, in[i]);
        updateLightLevels (drivenPeak, clipDb, outPeak, dt);
        view.setFrame (params, clipDb, clipLight.value, outLight.value);

        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = view.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (view);
            repaint();
        }
        updateLights();
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Clip");
    }

    void resized() override
    {
        // Full-bleed display; glass floats over it with a 10 px gutter.
        view.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            presets.setBounds (h.withTrimmedLeft (170).withWidth (250).withSizeKeepingCentre (250, 28));
        }

        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 362.0f });

        driveGlass.setGlassBounds ({ 10, 424, 200, 206 });
        clipGlass.setGlassBounds ({ 218, 424, 420, 206 });
        outputGlass.setGlassBounds ({ 646, 424, 344, 206 });

        drive.setBounds (driveGlass.getContentBounds().reduced (24, 4));

        oversampling.setBounds (clipGlass.getCaptionBounds().removeFromRight (230).withSizeKeepingCentre (230, 22));
        {
            auto c = clipGlass.getContentBounds();
            auto side = c.removeFromRight (124);
            hardCeiling.setBounds (side.withSizeKeepingCentre (side.getWidth(), 22));
            const int w = c.getWidth() / 2;
            ceiling.setBounds (c.removeFromLeft (w).reduced (8, 4));
            softness.setBounds (c.reduced (8, 4));
        }
        {
            auto o = outputGlass.getContentBounds();
            auto side = o.removeFromRight (100).withSizeKeepingCentre (100, 60);
            match.setBounds (side.removeFromTop (22));
            side.removeFromTop (16);
            listen.setBounds (side.removeFromTop (22));
            const int w = o.getWidth() / 2;
            output.setBounds (o.removeFromLeft (w).reduced (8, 4));
            mix.setBounds (o.reduced (8, 4));
        }
    }

private:
    //==============================================================================
    // Light follows what Clip does: Clip's green behind Drive with how hard the track is pushed
    // into the clipper, amber behind Clip with how much is clipped off, and green behind Output
    // with what comes out. The view lights the display the same way
    // (ClipView::paintGlow). Drawn into the small blurred
    // backdrop, so it costs a few gradients on a quarter-size image, not a recapture.
    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt)
        {
            const float tau = target > value ? 0.02f : 0.25f;
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };

    static float levelLight (float peak) { return juce::jlimit (0.0f, 1.0f, (20.0f * std::log10 (peak + 1.0e-6f) + 40.0f) / 40.0f); }

    void updateLightLevels (float drivenPeak, float clipDb, float outPeak, float dt)
    {
        // No chunk this frame (closed transport, a short frame) keeps the light falling.
        driveLight.follow (levelLight (drivenPeak), dt);
        clipLight.follow (juce::jlimit (0.0f, 1.0f, clipDb / 6.0f), dt);
        outLight.follow (levelLight (outPeak), dt);
    }

    void updateLights()
    {
        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const float top = (float) clipGlass.getGlassBoundsInParent().getY() + 16.0f;
        const float bottom = (float) clipGlass.getGlassBoundsInParent().getBottom() - 20.0f;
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
            light ({ (float) driveGlass.getGlassBoundsInParent().getCentreX(), top }, 150.0f, colours::accent, 0.4f * driveLight.value);
            light ({ (float) clipGlass.getGlassBoundsInParent().getCentreX(), top }, 230.0f, colours::reduction, 0.55f * clipLight.value);
            light ({ (float) outputGlass.getGlassBoundsInParent().getCentreX(), bottom }, 200.0f, colours::accent, 0.45f * outLight.value);
        });

        for (auto* glass : { &driveGlass, &clipGlass, &outputGlass })
            glass->repaint();
    }

    TideClipProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    ClipView view;
    tide::GlassPanel headerGlass, driveGlass, clipGlass, outputGlass;

    juce::ComboBox presets;
    tide::Knob drive, ceiling, softness;
    tide::Segmented oversampling;
    tide::PowerButton hardCeiling;
    tide::Knob output, mix;
    tide::PowerButton match, listen;

    Light driveLight, clipLight, outLight;
};

//==============================================================================
TideClipEditor::TideClipEditor (TideClipProcessor& p)
    : juce::AudioProcessorEditor (p),
      clipProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) clipProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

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

TideClipEditor::~TideClipEditor() { setLookAndFeel (nullptr); }

void TideClipEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideClipEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    clipProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideClipEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    // The meters since the last frame. If no block has been processed since then they are just
    // the reset values, not real silence, so keep showing the previous frame's for a moment.
    auto& ui = clipProcessor.ui;
    const auto blocks = ui.blocksProcessed.load (std::memory_order_acquire);
    const bool fresh = blocks != lastBlockCount;
    lastBlockCount = blocks;
    const float clipDb = ui.clipDb.exchange (0.0f), outPeak = ui.outPeak.exchange (0.0f);
    if (fresh)
    {
        // The readout holds the most clipping for a moment, so a number can be read off it, then falls.
        if (clipDb >= heldClipDb)
        {
            heldClipDb = clipDb;
            clipHoldSeconds = 0.0f;
        }
        else if ((clipHoldSeconds += dt) > 0.4f)
            heldClipDb += (clipDb - heldClipDb) * (1.0f - std::exp (-dt / 0.15f));
        heldOutPeak = outPeak;
        secondsWithoutAudio = 0.0f;
    }
    else if ((secondsWithoutAudio += dt) > 0.25f)
    {
        heldClipDb = heldOutPeak = 0.0f; // the host has stopped calling us (e.g. transport stopped)
    }

    content->frame (heldClipDb, heldOutPeak, dt);
}
} // namespace tide::clip
