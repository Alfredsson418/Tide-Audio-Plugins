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
          mix (param (state, ids::mix), "Mix"),
          artefacts (param (state, ids::artefacts), "Artefacts"),
          dropoutsOn (param (state, ids::dropoutsOn), "Dropouts"),
          crinkles (param (state, ids::crinkles), "Crinkles"),
          azimuth (param (state, ids::azimuth), "Azimuth"),
          crackle (param (state, ids::crackle), "Crackle")
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &ageGlass, &motionGlass, &toneGlass, &outputGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &memory, &artefacts, &crinkles, &azimuth, &crackle, &wow, &flutter, &dropouts, &dropoutsOn,
                                                                  &saturation, &wear, &hiss, &output, &mix };
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            c->setBufferedToImage (true);
        }
        output.setArcOrigin (0.0f);

        memory.getSlider().setTooltip ("Ages the whole tape: turns every control below up together, each by its own share. The "
                                       "controls keep their own settings; the faint arcs on them show where Memory takes each.");
        wow.getSlider().setTooltip ("A slow drift in pitch, up to 1.2 % either way, as a tape running unevenly: the long waves in the trace.");
        flutter.getSlider().setTooltip ("A fast wobble in pitch, up to 0.3 %, as a capstan not quite round: the ripples in the trace.");
        dropouts.getSlider().setTooltip ("Moments where the level dips and the top goes dull, where the oxide has worn thin. The lamp above "
                                         "lights at each one; Memory adds some too. The same each time the song plays.");
        saturation.getSlider().setTooltip ("Warms and rounds off the loud parts, adding harmonics, even ones too. Quiet parts keep their level.");
        wear.getSlider().setTooltip ("Dulls the high end, down to about 2.5 kHz, as a worn copy does. Drag the knee of the Tone curve to set it too.");
        hiss.getSlider().setTooltip ("Tape hiss under the music, bright and under the same wear: the grey floor in the Tone plot.");
        artefacts.getSlider().setTooltip ("How often and how hard the switched-on artefacts happen. Memory turns it up too.");
        crinkles.setTooltip ("Creased tape passing the head: short chirps in pitch and stutters in level. The spikes in the trace.");
        azimuth.setTooltip ("A crooked head that wanders: the top end smears between left and right, and goes a little soft.");
        crackle.setTooltip ("Dirt and splices: crackle and the odd click. The specks on the trace.");
        dropoutsOn.setTooltip ("Turns dropouts on and off, whatever the Dropouts knob and Memory say. Can be automated; "
                               "a dip under way fades out.");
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
        updateLamp (params.dropoutsOn && e.dropouts > 0.0f);
        // Memory turns the controls up without moving them: show how far, as a faint arc on each.
        const std::pair<tide::Knob*, float> aged[] = { { &wow, e.wow }, { &flutter, e.flutter }, { &dropouts, e.dropouts },
                                                       { &saturation, e.saturation }, { &wear, e.wear }, { &hiss, e.hiss },
                                                       { &artefacts, e.artefacts } };
        for (const auto& [knob, value] : aged)
            knob->setReach (params.memory > 0.0f ? std::optional<float> (100.0f * value) : std::nullopt);
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Haze");

        // What the notes do: Haze takes MIDI, and nothing else would say so.
        const auto legend = headerArea.withTrimmedLeft ((float) presets.getRight() + 24.0f - headerArea.getX()).withTrimmedRight (22.0f);
        juce::AttributedString notes;
        notes.append ("MIDI   ", Fonts::caption(), colours::textFaint);
        for (const auto& [note, what] : { std::pair { "C ", "crinkle    " }, std::pair { "D ", "click    " }, std::pair { "E ", "dropout, held" } })
        {
            notes.append (note, Fonts::get (12.0f, Fonts::Weight::semibold), colours::accent);
            notes.append (what, Fonts::get (12.0f), colours::textDim);
        }
        notes.setJustification (juce::Justification::centredRight);
        notes.setWordWrap (juce::AttributedString::none);
        notes.draw (g, legend);

        // The dropout lamp, beside the switch on the Motion panel's caption row: lit while the tape is in one.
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

        ageGlass.setGlassBounds ({ 10, 424, 280, 206 });
        motionGlass.setGlassBounds ({ 298, 424, 260, 206 });
        toneGlass.setGlassBounds ({ 566, 424, 260, 206 });
        outputGlass.setGlassBounds ({ 834, 424, 156, 206 });

        {
            // Memory and Artefacts, then the artefacts' switches in a column.
            auto a = ageGlass.getContentBounds();
            auto switches = a.removeFromRight (96);
            const int w = a.getWidth() / 2;
            memory.setBounds (a.removeFromLeft (w).reduced (6, 4));
            artefacts.setBounds (a.reduced (6, 4));
            auto column = switches.withSizeKeepingCentre (switches.getWidth(), 3 * 30);
            for (auto* b : { &crinkles, &azimuth, &crackle })
                b->setBounds (column.removeFromTop (30).withSizeKeepingCentre (switches.getWidth(), 22));
        }
        dropoutsOn.setBounds (motionGlass.getCaptionBounds().removeFromRight (96).withSizeKeepingCentre (96, 22));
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
    juce::Rectangle<int> lampBounds() const
    {
        return motionGlass.getCaptionBounds().withTrimmedRight (96).removeFromRight (18).withSizeKeepingCentre (18, 16);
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
        ageLight.follow (juce::jmin (1.0f, level * (0.25f + 0.75f * params.memory) + 0.6f * view.pops()), dt, 0.01f, 0.3f);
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
    tide::Knob memory, wow, flutter, dropouts, saturation, wear, hiss, output, mix, artefacts;
    tide::PowerButton dropoutsOn, crinkles, azimuth, crackle;

    Light outLight, ageLight, motionLight, toneLight;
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
