// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/StageView.h"

namespace tide::stage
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
class TideStageEditor::Content final : public juce::Component
{
public:
    explicit Content (TideStageProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          view (p.state),
          headerGlass (backdrop, {}, style (18.0f)),
          stageGlass (backdrop, "Stage", style (18.0f)),
          roomGlass (backdrop, "Room", style (18.0f)),
          placeGlass (backdrop, "Heard from", style (18.0f)),
          place (param (state, ids::place), placeNames),
          angle (param (state, ids::angle), "Angle"),
          distance (param (state, ids::distance), "Distance"),
          width (param (state, ids::width), "Width"),
          air (param (state, ids::air), "Air"),
          keepLevel (param (state, ids::keepLevel), "Keep level"),
          room (param (state, ids::room), roomNames),
          reflections (param (state, ids::reflections), "Reflections"),
          reverb (param (state, ids::reverb), "Reverb"),
          output (param (state, ids::output), "Output"),
          howFarIn (param (state, ids::howFarIn), "How far in"),
          wall (param (state, ids::wall), wallNames),
          speaker (param (state, ids::speaker), speakerNames),
          thickness (param (state, ids::thickness), "Thickness"),
          door (param (state, ids::door), "Door"),
          rattle (param (state, ids::rattle), "Rattle"),
          slap (param (state, ids::slap), "Slap")
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &stageGlass, &roomGlass, &placeGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &place, &angle, &distance, &width, &air, &keepLevel, &room, &reflections,
                                                                 &reverb, &output, &howFarIn, &wall, &speaker, &thickness, &door, &rattle, &slap };
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            c->setBufferedToImage (true);
        }

        place.setTooltip ("Where you hear it from. Right Here: in the room. Next Room: through a wall. Outside: outside the club, "
                          "only the bass getting through. Underwater. Far Away: outdoors, with the buildings answering. Speaker: "
                          "played on a small speaker where the sound stands.");
        angle.getSlider().setTooltip ("Where the sound is around you: ahead, to a side, or behind, where it loses some top. "
                                      "Drag the light in the display to move it.");
        distance.getSlider().setTooltip ("How far away the sound is: quieter (unless Keep level is on), duller, narrower, with "
                                         "the room's reflections closer behind it and more of its tail.");
        width.getSlider().setTooltip ("How wide the sound is up close. Further back it narrows on its own.");
        air.getSlider().setTooltip ("How much the air takes the highs as the sound moves back.");
        keepLevel.setTooltip ("Holds the sound's level as it moves back, so only its colour and the room tell the distance.");
        room.setTooltip ("The room's shape and size, which set when its reflections come back, how bright they are, and how long "
                         "its tail rings.");
        reflections.getSlider().setTooltip ("How loud the room's early reflections are.");
        reverb.getSlider().setTooltip ("How loud the room's tail is. It stays as loud as the sound moves away, so further off "
                                       "there is more room and less of the sound.");
        output.getSlider().setTooltip ("The level going out.");
        howFarIn.getSlider().setTooltip ("From right there to fully in the place: automate it to go through the wall into the room, or "
                                         "to come up out of the water, into a drop.");
        wall.setTooltip ("What the wall is made of. Heavier walls let less through, and less of the top.");
        speaker.setTooltip ("The speaker the sound plays on.");
        thickness.getSlider().setTooltip ("How thick the wall is.");
        door.getSlider().setTooltip ("How far the door in the wall is open: more gets through, and more of the top.");
        rattle.getSlider().setTooltip ("How much the wall buzzes on the bass hits.");
        slap.getSlider().setTooltip ("How loud the late echo off the buildings far behind is.");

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
        showPlace (reader.read().place);
    }

    void syncPresetMenu() { presets.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification); }

    void frameUpdate (float out, float direct, float roomPeak, float dt)
    {
        const auto params = reader.read();
        showPlace (params.place);
        view.setFrame (params, dt, direct, roomPeak, out);
        updateLightLevels (params, out, direct, roomPeak, dt);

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
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Stage");
        if (shownPlace == dsp::Place::here)
        {
            g.setFont (Fonts::get (12.0f));
            g.setColour (colours::textDim);
            g.drawText ("Pick a place above to hear the stage from somewhere else.", placeHint.toFloat(), juce::Justification::centred, false);
        }
    }

    void resized() override
    {
        // Full-bleed display; glass floats over it with a 10 px gutter.
        view.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            presets.setBounds (h.withTrimmedLeft (150).withWidth (240).withSizeKeepingCentre (240, 28));
            place.setBounds (h.removeFromRight (560).withSizeKeepingCentre (560, 24));
        }

        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 362.0f });

        stageGlass.setGlassBounds ({ 10, 424, 340, 206 });
        roomGlass.setGlassBounds ({ 358, 424, 250, 206 });
        placeGlass.setGlassBounds ({ 616, 424, 374, 206 });

        auto row = [] (juce::Rectangle<int> area, std::initializer_list<juce::Component*> knobs)
        {
            const int w = area.getWidth() / (int) knobs.size();
            for (auto* k : knobs)
                k->setBounds (area.removeFromLeft (w).reduced (6, 4));
        };
        keepLevel.setBounds (stageGlass.getCaptionBounds().removeFromRight (112).withSizeKeepingCentre (112, 22));
        row (stageGlass.getContentBounds(), { &angle, &distance, &width, &air });
        room.setBounds (roomGlass.getCaptionBounds().removeFromRight (176).withSizeKeepingCentre (176, 22));
        row (roomGlass.getContentBounds(), { &reflections, &reverb, &output });

        wall.setBounds (placeGlass.getCaptionBounds().removeFromRight (236).withSizeKeepingCentre (236, 22));
        speaker.setBounds (placeGlass.getCaptionBounds().removeFromRight (180).withSizeKeepingCentre (180, 22));
        const auto placeArea = placeGlass.getContentBounds();
        placeHint = placeArea;
        switch (shownPlace)
        {
            case dsp::Place::nextRoom: row (placeArea, { &howFarIn, &thickness, &door }); break;
            case dsp::Place::outside: row (placeArea, { &howFarIn, &rattle }); break;
            case dsp::Place::farAway: row (placeArea, { &howFarIn, &slap }); break;
            case dsp::Place::underwater:
            case dsp::Place::speaker: row (placeArea.withSizeKeepingCentre (placeArea.getWidth() / 2, placeArea.getHeight()), { &howFarIn }); break;
            case dsp::Place::here: break;
        }
    }

private:
    /** Shows the place's own controls; How far in is shared by every place but Right Here. */
    void showPlace (dsp::Place p)
    {
        if (p == shownPlace && placeShown)
            return;
        shownPlace = p;
        placeShown = true;
        howFarIn.setVisible (p != dsp::Place::here);
        wall.setVisible (p == dsp::Place::nextRoom);
        thickness.setVisible (p == dsp::Place::nextRoom);
        door.setVisible (p == dsp::Place::nextRoom);
        speaker.setVisible (p == dsp::Place::speaker);
        rattle.setVisible (p == dsp::Place::outside);
        slap.setVisible (p == dsp::Place::farAway);
        resized();
        repaint();
    }

    //==============================================================================
    // Light follows where the sound is: behind Stage, the direct sound, brighter up front; behind
    // Room, the reflections; behind Heard from, what gets through to the place. Drawn into the small
    // blurred backdrop, so it costs a few gradients on a quarter-size image, not a recapture.
    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt, float up = 0.02f, float down = 0.25f)
        {
            const float tau = target > value ? up : down;
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };

    static float level (float peak) { return juce::jlimit (0.0f, 1.0f, (20.0f * std::log10 (peak + 1.0e-6f) + 40.0f) / 40.0f); }

    void updateLightLevels (const dsp::EngineParams& p, float out, float direct, float roomPeak, float dt)
    {
        const float near = 1.0f - 0.6f * std::log (p.distanceM) / std::log (dsp::kMaxDistanceM);
        directLight.follow (level (direct) * near, dt);
        roomLight.follow (level (roomPeak), dt);
        placeLight.follow (p.place == dsp::Place::here ? 0.0f : level (out) * p.howFarIn, dt);
    }

    void updateLights()
    {
        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const float top = (float) stageGlass.getGlassBoundsInParent().getY() + 16.0f;
        backdrop.relight ([&] (juce::Graphics& g)
        {
            auto light = [&] (juce::Point<float> c, float radius, float amount)
            {
                if (amount < 0.004f)
                    return;
                const auto colour = colours::accent;
                juce::ColourGradient grad (colour.withAlpha (amount), c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true);
                grad.addColour (0.45, colour.withAlpha (amount * 0.45f)); // soft shoulder, no hard core
                g.setGradientFill (grad);
                g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c));
            };
            light ({ (float) stageGlass.getGlassBoundsInParent().getCentreX(), top }, 200.0f, 0.5f * directLight.value);
            light ({ (float) roomGlass.getGlassBoundsInParent().getCentreX(), top }, 170.0f, 0.5f * roomLight.value);
            light ({ (float) placeGlass.getGlassBoundsInParent().getCentreX(), top }, 210.0f, 0.55f * placeLight.value);
        });

        for (auto* glass : { &stageGlass, &roomGlass, &placeGlass })
            glass->repaint();
    }

    TideStageProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    StageView view;
    tide::GlassPanel headerGlass, stageGlass, roomGlass, placeGlass;

    juce::ComboBox presets;
    tide::Segmented place;
    tide::Knob angle, distance, width, air;
    tide::PowerButton keepLevel;
    tide::Segmented room;
    tide::Knob reflections, reverb, output, howFarIn;
    tide::Segmented wall, speaker;
    tide::Knob thickness, door, rattle, slap;
    juce::Rectangle<int> placeHint;
    dsp::Place shownPlace = dsp::Place::here;
    bool placeShown = false;

    Light directLight, roomLight, placeLight;
};

//==============================================================================
TideStageEditor::TideStageEditor (TideStageProcessor& p)
    : juce::AudioProcessorEditor (p),
      stageProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) stageProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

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

TideStageEditor::~TideStageEditor() { setLookAndFeel (nullptr); }

void TideStageEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideStageEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    stageProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideStageEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    // The meters since the last frame. If no block has been processed since then they are just
    // the reset values, not real silence, so keep showing the previous frame's for a moment.
    auto& ui = stageProcessor.ui;
    const auto blocks = ui.blocksProcessed.load (std::memory_order_acquire);
    const bool fresh = blocks != lastBlockCount;
    lastBlockCount = blocks;
    const float out = ui.outPeak.exchange (0.0f), direct = ui.directPeak.exchange (0.0f), reflections = ui.reflectionsPeak.exchange (0.0f);
    if (fresh)
    {
        heldOut = out;
        heldDirect = direct;
        heldReflections = reflections;
        secondsWithoutAudio = 0.0f;
    }
    else if ((secondsWithoutAudio += dt) > 0.25f)
    {
        heldOut = heldDirect = heldReflections = 0.0f; // the host has stopped calling us (e.g. transport stopped)
    }

    content->frameUpdate (heldOut, heldDirect, heldReflections, dt);
}
} // namespace tide::stage
