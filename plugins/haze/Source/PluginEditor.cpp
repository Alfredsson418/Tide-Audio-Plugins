// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/HazeView.h"

namespace tide::haze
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
class TideHazeEditor::Content final : public juce::Component
{
public:
    explicit Content (TideHazeProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          view (p.state),
          headerGlass (backdrop, {}, style (18.0f)),
          ageGlass (backdrop, "Age", style (18.0f)),
          motionGlass (backdrop, "Motion", style (18.0f)),
          toneGlass (backdrop, "Tone", style (18.0f)),
          outputGlass (backdrop, "Output", style (18.0f)),
          memory (param (state, ids::memory), "Memory"),
          wow (param (state, ids::wow), "Wow"),
          flutter (param (state, ids::flutter), "Flutter"),
          dropouts (param (state, ids::dropouts), "Dropouts"),
          saturation (param (state, ids::saturation), "Saturation"),
          wear (param (state, ids::wear), "Wear"),
          hiss (param (state, ids::hiss), "Hiss"),
          output (param (state, ids::output), "Output"),
          mix (param (state, ids::mix), "Mix")
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &ageGlass, &motionGlass, &toneGlass, &outputGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &memory, &wow, &flutter, &dropouts, &saturation, &wear, &hiss, &output, &mix };
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            c->setBufferedToImage (true);
        }
        output.setArcOrigin (0.0f);

        // What each control does, shown in the header while the mouse is over it: the tooltips
        // say the same at more length, but only after a wait.
        hints = {
            { &memory, "Memory", "Ages the whole tape: turns every control up together. The faint arcs show where it takes each." },
            { &wow, "Wow", "A slow drift in pitch, as a tape running unevenly. Seen as the long waves in the trace." },
            { &flutter, "Flutter", "A fast wobble in pitch, as a capstan not quite round. Seen as the ripples in the trace." },
            { &dropouts, "Dropouts", "Moments where the level dips and the top goes dull. The lamp above lights at each one; Memory adds them too." },
            { &saturation, "Saturation", "Warms and rounds off the loud parts, adding harmonics. Quiet parts keep their level." },
            { &wear, "Wear", "Dulls the high end, as a worn copy does. Drag the knee of the Tone curve to set it too." },
            { &hiss, "Hiss", "Tape hiss under the music: the grey floor in the Tone plot." },
            { &output, "Output", "The level coming out, after the tape." },
            { &mix, "Mix", "Blends the tape with the dry signal, lined up." },
        };
        for (auto& h : hints)
            h.knob->addMouseListener (this, true);

        memory.getSlider().setTooltip ("Ages the tape: turns every control below up together, each by its own share, so one knob takes "
                                       "a clean copy to a worn one. The controls keep their own settings; Memory adds to them.");
        wow.getSlider().setTooltip ("A slow drift in speed, and so in pitch: up to 1.2 % either way, half a cycle a second with a "
                                    "slower wander on top.");
        flutter.getSlider().setTooltip ("A fast wobble in speed, from a capstan that is not quite round: up to 0.3 %, at 7 and 11 Hz.");
        dropouts.getSlider().setTooltip ("Moments where the oxide has worn thin: the level dips and the top goes dull for up to a fifth "
                                         "of a second. More of them, and deeper, as it goes up. The same each time the song plays.");
        saturation.getSlider().setTooltip ("Tape's soft saturation, slightly off centre so it adds even harmonics too. Quiet parts keep "
                                           "their level; loud ones are rounded off.");
        wear.getSlider().setTooltip ("Dulls the high end, from open down to about 2.5 kHz, as a worn copy does.");
        hiss.getSlider().setTooltip ("Tape hiss, bright and under the same wear as the music.");
        output.getSlider().setTooltip ("The level coming out, after the tape.");
        mix.getSlider().setTooltip ("Blends the tape with the dry signal, which is delayed to line up.");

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

    void mouseEnter (const juce::MouseEvent& e) override { setHint (hintFor (e.eventComponent)); }
    void mouseExit (const juce::MouseEvent& e) override
    {
        // Moving between a knob's own parts exits one and enters the next; keep the hint while
        // the mouse is still over the same knob, or still dragging it.
        if (e.mods.isAnyMouseButtonDown())
            return;
        const auto* under = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
        setHint (hintFor (under));
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const auto* under = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
        setHint (under != nullptr ? hintFor (under) : hintFor (e.eventComponent));
    }

    void syncPresetMenu() { presets.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification); }

    void frameUpdate (float outPeak, float dt, bool audio)
    {
        const auto params = reader.read();

        TideHazeProcessor::UiFeed::Chunk chunks[TideHazeProcessor::UiFeed::kChunks];
        const int n = processor.ui.pullChunks (chunks, TideHazeProcessor::UiFeed::kChunks);
        view.pushChunks (chunks, n);
        view.setLabel (processor.getProgramName (processor.getCurrentProgram()));
        view.setFrame (params, dt, audio);
        updateLightLevels (params, outPeak, dt);

        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = view.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (view);
            repaint();
        }
        updateLights();
        const auto e = dsp::Effective::of (params);
        updateLamp (e.dropouts > 0.0f);
        // Memory turns the controls up without moving them: show how far, as a faint arc on each.
        const std::pair<tide::Knob*, float> aged[] = { { &wow, e.wow }, { &flutter, e.flutter }, { &dropouts, e.dropouts },
                                                       { &saturation, e.saturation }, { &wear, e.wear }, { &hiss, e.hiss } };
        for (const auto& [knob, value] : aged)
            knob->setReach (params.memory > 0.0f ? std::optional<float> (100.0f * value) : std::nullopt);
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Haze");

        // The hint: the control's name, then what it does.
        const auto hintArea = hintBounds().toFloat();
        if (hint != nullptr)
        {
            juce::AttributedString text;
            text.append (juce::String (hint->name) + "  ", Fonts::get (12.5f, Fonts::Weight::semibold), colours::accent);
            text.append (hint->text, Fonts::get (12.5f), colours::text);
            text.setJustification (juce::Justification::centredLeft);
            text.setWordWrap (juce::AttributedString::none);
            text.draw (g, hintArea);
        }

        // The dropout lamp, on the Motion panel's caption row: lit while the tape is in one.
        const auto lamp = lampBounds().toFloat();
        const auto dot = juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ lamp.getX() + 6.0f, lamp.getCentreY() });
        const float lit = lampEnabled ? juce::jlimit (0.0f, 1.0f, 2.5f * lampLevel) : 0.0f;
        if (lit > 0.01f)
        {
            g.setColour (colours::accent.withAlpha (0.25f * lit));
            g.fillEllipse (dot.expanded (5.0f * lit));
        }
        if (lampEnabled)
        {
            g.setColour (juce::Colour (0xff141412).interpolatedWith (colours::accent, 0.15f + 0.85f * lit));
            g.fillEllipse (dot);
        }
        g.setColour (lampEnabled ? colours::accent.withAlpha (0.6f) : colours::textFaint);
        g.drawEllipse (dot, 1.0f);
        g.setFont (Fonts::caption());
        g.setColour (lampEnabled ? (lit > 0.3f ? colours::text : colours::textDim) : colours::textFaint);
        g.drawText (lampEnabled ? "DROPOUT" : "NO DROPOUTS", lamp.withTrimmedLeft (16.0f), juce::Justification::centredLeft, false);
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

        ageGlass.setGlassBounds ({ 10, 424, 150, 206 });
        motionGlass.setGlassBounds ({ 168, 424, 300, 206 });
        toneGlass.setGlassBounds ({ 476, 424, 300, 206 });
        outputGlass.setGlassBounds ({ 784, 424, 206, 206 });

        memory.setBounds (ageGlass.getContentBounds().reduced (8, 4));
        auto row = [] (juce::Rectangle<int> area, std::initializer_list<juce::Component*> knobs)
        {
            const int w = area.getWidth() / (int) knobs.size();
            for (auto* k : knobs)
                k->setBounds (area.removeFromLeft (w).reduced (8, 4));
        };
        row (motionGlass.getContentBounds(), { &wow, &flutter, &dropouts });
        row (toneGlass.getContentBounds(), { &saturation, &wear, &hiss });
        row (outputGlass.getContentBounds(), { &output, &mix });
    }

private:
    struct Hint
    {
        juce::Component* knob;
        const char* name;
        const char* text;
    };

    const Hint* hintFor (const juce::Component* c) const
    {
        for (const auto& h : hints)
            if (c != nullptr && (c == h.knob || h.knob->isParentOf (c)))
                return &h;
        return nullptr;
    }

    void setHint (const Hint* h)
    {
        if (h != hint)
        {
            hint = h;
            repaint (hintBounds());
        }
    }

    juce::Rectangle<int> hintBounds() const
    {
        const auto h = headerGlass.getGlassBoundsInParent();
        return juce::Rectangle<int>::leftTopRightBottom (presets.getRight() + 24, h.getY(), h.getRight() - 20, h.getBottom());
    }

    juce::Rectangle<int> lampBounds() const
    {
        return motionGlass.getCaptionBounds().removeFromRight (120).withSizeKeepingCentre (120, 16);
    }

    void updateLamp (bool enabled)
    {
        const float level = view.dropout();
        if (enabled != lampEnabled || std::abs (level - lampLevel) > 0.004f)
        {
            lampEnabled = enabled;
            lampLevel = level;
            repaint (lampBounds().expanded (8));
        }
    }

    //==============================================================================
    // Light follows what Haze does: champagne behind each panel with the level going out,
    // wavering behind Motion with how far the tape is off speed, warmer behind Tone with the
    // saturation, glowing behind Age with Memory; all of it dims at each dropout. Drawn into the
    // small blurred backdrop, so it costs a few gradients on a quarter-size image, not a recapture.
    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt, float up = 0.02f, float down = 0.25f)
        {
            const float tau = target > value ? up : down;
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };

    void updateLightLevels (const dsp::EngineParams& params, float outPeak, float dt)
    {
        const auto e = dsp::Effective::of (params);
        const float outDb = 20.0f * std::log10 (outPeak + 1.0e-6f);
        const float level = juce::jlimit (0.0f, 1.0f, (outDb + 40.0f) / 40.0f) * (1.0f - 0.85f * view.dropout());
        outLight.follow (level, dt);
        ageLight.follow (level * (0.25f + 0.75f * params.memory), dt, 0.05f, 0.4f);
        motionLight.follow (level * (0.3f + 0.7f * view.wobble()), dt, 0.01f, 0.08f);
        toneLight.follow (level * (0.3f + 0.7f * e.saturation), dt);
    }

    void updateLights()
    {
        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const float top = (float) motionGlass.getGlassBoundsInParent().getY() + 16.0f;
        const float bottom = (float) motionGlass.getGlassBoundsInParent().getBottom() - 20.0f;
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
            auto centreX = [] (const tide::GlassPanel& p) { return (float) p.getGlassBoundsInParent().getCentreX(); };
            light ({ centreX (ageGlass), bottom }, 140.0f, colours::accent, 0.4f * ageLight.value);
            light ({ centreX (motionGlass), top }, 210.0f, colours::accent, 0.5f * motionLight.value);
            light ({ centreX (toneGlass), top }, 210.0f, colours::accent, 0.45f * toneLight.value);
            light ({ centreX (outputGlass), bottom }, 160.0f, colours::accent, 0.4f * outLight.value);
        });

        for (auto* glass : { &ageGlass, &motionGlass, &toneGlass, &outputGlass })
            glass->repaint();
    }

    TideHazeProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    HazeView view;
    tide::GlassPanel headerGlass, ageGlass, motionGlass, toneGlass, outputGlass;

    juce::ComboBox presets;
    tide::Knob memory, wow, flutter, dropouts, saturation, wear, hiss, output, mix;

    Light outLight, ageLight, motionLight, toneLight;
    std::vector<Hint> hints;
    const Hint* hint = nullptr;
    bool lampEnabled = false;
    float lampLevel = 0.0f;
};

//==============================================================================
TideHazeEditor::TideHazeEditor (TideHazeProcessor& p)
    : juce::AudioProcessorEditor (p),
      hazeProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) hazeProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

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

TideHazeEditor::~TideHazeEditor() { setLookAndFeel (nullptr); }

void TideHazeEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideHazeEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    hazeProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideHazeEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    // The meters since the last frame. If no block has been processed since then they are just
    // the reset values, not real silence, so keep showing the previous frame's for a moment.
    auto& ui = hazeProcessor.ui;
    const auto blocks = ui.blocksProcessed.load (std::memory_order_acquire);
    const bool fresh = blocks != lastBlockCount;
    lastBlockCount = blocks;
    const float outPeak = ui.outPeak.exchange (0.0f);
    if (fresh)
    {
        heldOutPeak = outPeak;
        secondsWithoutAudio = 0.0f;
    }
    else if ((secondsWithoutAudio += dt) > 0.25f)
    {
        heldOutPeak = 0.0f; // the host has stopped calling us (e.g. transport stopped)
    }

    content->frameUpdate (heldOutPeak, dt, secondsWithoutAudio <= 0.25f);
}
} // namespace tide::haze
