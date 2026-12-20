// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/DigitalView.h"

namespace tide::digital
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
class TideDigitalEditor::Content final : public juce::Component
{
public:
    explicit Content (TideDigitalProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          view (p.state),
          headerGlass (backdrop, {}, style (18.0f)),
          codecGlass (backdrop, "Codec", style (18.0f)),
          damageGlass (backdrop, "Damage", style (18.0f)),
          outputGlass (backdrop, "Output", style (18.0f)),
          samplerGlass (backdrop, "Sampler", style (18.0f)),
          gritGlass (backdrop, "Grit", style (18.0f)),
          glitchGlass (backdrop, "Glitch", style (18.0f)),
          bitrate (param (state, ids::bitrate), "Bitrate"),
          lowCut (param (state, ids::lowCut), "Low cut"),
          frame (param (state, ids::frame), frameNames),
          swirl (param (state, ids::swirl), "Swirl"),
          collapse (param (state, ids::collapse), "Collapse"),
          loss (param (state, ids::loss), "Loss"),
          mix (param (state, ids::mix), "Mix"),
          listen (param (state, ids::listen), "Lost"),
          type (param (state, ids::type), typeNames),
          bits (param (state, ids::bits), "Bits"),
          rate (param (state, ids::rate), "Rate"),
          drive (param (state, ids::drive), "Drive"),
          aliasing (param (state, ids::aliasing), "Aliasing"),
          glitchLength (param (state, ids::glitchLength), "Length"),
          skips (param (state, ids::skips), "Skips"),
          stutter (param (state, ids::stutter), "Stutter")
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &codecGlass, &damageGlass, &outputGlass, &samplerGlass, &gritGlass, &glitchGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &type, &bitrate, &lowCut, &frame, &swirl, &collapse, &loss, &mix, &listen,
                                                                 &bits, &rate, &drive, &aliasing, &glitchLength, &skips, &stutter };
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            c->setBufferedToImage (true);
        }

        bitrate.getSlider().setTooltip ("How many bits the codec may spend each second, for both channels together. Fewer bits: a lower "
                                        "lowpass, coarser detail, and more of the quiet parts thrown away.");
        lowCut.getSlider().setTooltip ("Takes the lows off before the codec, as a phone line does (from about 300 Hz). "
                                       "Off leaves the input whole.");
        frame.setTooltip ("How long each frame is. Long frames smear the noise of the coding over time, so it is heard just "
                          "before a hit (pre-echo); short ones keep hits sharp but sound grainier. Changing it crossfades.");
        swirl.getSlider().setTooltip ("Throws away more of the quiet detail, and lets bands come and go from frame to frame: the "
                                      "watery, swirly sound of a starved stream.");
        collapse.getSlider().setTooltip ("Drops the stereo width, from the top down, as a codec does when it runs short: at 100 % the "
                                         "output is mono.");
        loss.getSlider().setTooltip ("The share of frames lost on the way, in bursts. A lost frame is replaced by a repeat of the last "
                                     "one, and after a few, by silence: the stutter of a bad connection.");
        mix.getSlider().setTooltip ("Blends the coded signal with the dry one, which is delayed to line up.");
        listen.setTooltip ("Hear only what is thrown away or changed.");
        type.setTooltip ("What the sound goes through. Codec: a lossy stream (MP3, a voice memo, a video call). Sampler: an old "
                         "sampler's few bits and low rate, with the aliasing left in. Glitch: a skipping CD, a starved buffer, dropped packets.");
        bits.getSlider().setTooltip ("How many bits each sample keeps. Fewer bits: more grain and noise, most in the quiet parts.");
        rate.getSlider().setTooltip ("The sampler's own sample rate. Lower rates lose the top, and fold what lies above half the rate back "
                                     "down as aliasing. Drag the edge in the display to set it.");
        drive.getSlider().setTooltip ("How hard the sound hits the converter: up to 24 dB into its ceiling, which clips.");
        aliasing.getSlider().setTooltip ("How much of the sampler's filters is left out. At 0 % they hide the aliasing; at 100 % it is all "
                                         "there, with the steps of the held samples: the gritty, metallic top of an old sampler.");
        glitchLength.getSlider().setTooltip ("How long each slice is. Each slice plays on, skips, stutters or drops out.");
        skips.getSlider().setTooltip ("How often a slice jumps back one to three slices, as a scratched CD skips.");
        stutter.getSlider().setTooltip ("How often a slice loops a short grain of itself, as a starved buffer does.");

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
        showType (reader.read().type);
    }

    void syncPresetMenu() { presets.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification); }

    void frameUpdate (float outPeak, float dt, bool audio)
    {
        const auto params = reader.read();

        dsp::FrameView frames[TideDigitalProcessor::UiFeed::kFrames];
        const int n = processor.ui.pullFrames (frames, TideDigitalProcessor::UiFeed::kFrames);
        view.pushFrames (frames, n);
        updateLightLevels (outPeak, dt, audio);
        view.setFrame (params, dt, lostLight.value);
        showType (params.type);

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
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Digital");
    }

    void resized() override
    {
        // Full-bleed display; glass floats over it with a 10 px gutter.
        view.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            presets.setBounds (h.withTrimmedLeft (170).withWidth (250).withSizeKeepingCentre (250, 28));
            type.setBounds (h.removeFromRight (300).withSizeKeepingCentre (300, 24));
        }

        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 362.0f });

        // Each type has its own first and second panel, in the same places.
        for (auto* glass : { &codecGlass, &samplerGlass, &glitchGlass })
            glass->setGlassBounds ({ 10, 424, 300, 206 });
        for (auto* glass : { &damageGlass, &gritGlass })
            glass->setGlassBounds ({ 318, 424, 420, 206 });
        outputGlass.setGlassBounds ({ 746, 424, 244, 206 });

        frame.setBounds (codecGlass.getCaptionBounds().removeFromRight (200).withSizeKeepingCentre (200, 22));
        auto row = [] (juce::Rectangle<int> area, std::initializer_list<juce::Component*> knobs)
        {
            const int w = area.getWidth() / (int) knobs.size();
            for (auto* k : knobs)
                k->setBounds (area.removeFromLeft (w).reduced (8, 4));
        };
        const auto first = codecGlass.getContentBounds(), second = damageGlass.getContentBounds();
        switch (shownType)
        {
            case dsp::Type::sampler:
                row (first, { &bits, &rate });
                row (second, { &drive, &aliasing, &lowCut });
                break;
            case dsp::Type::glitch:
                row (first, { &glitchLength, &lowCut });
                row (second, { &skips, &stutter, &loss });
                break;
            case dsp::Type::codec:
                row (first, { &bitrate, &lowCut });
                row (second, { &swirl, &collapse, &loss });
                break;
        }
        {
            auto o = outputGlass.getContentBounds();
            auto side = o.removeFromRight (86);
            listen.setBounds (side.withSizeKeepingCentre (side.getWidth(), 22));
            mix.setBounds (o.reduced (8, 4));
        }
    }

private:
    /** Shows the type's panels and controls; Low cut, Loss, Mix and Lost are shared. */
    void showType (dsp::Type t)
    {
        if (t == shownType && typeShown)
            return;
        shownType = t;
        typeShown = true;
        const bool codec = t == dsp::Type::codec, sampler = t == dsp::Type::sampler, glitch = t == dsp::Type::glitch;
        for (auto* c : std::initializer_list<juce::Component*> { &codecGlass, &bitrate, &frame, &swirl, &collapse })
            c->setVisible (codec);
        for (auto* c : std::initializer_list<juce::Component*> { &samplerGlass, &gritGlass, &bits, &rate, &drive, &aliasing })
            c->setVisible (sampler);
        for (auto* c : std::initializer_list<juce::Component*> { &glitchGlass, &glitchLength, &skips, &stutter })
            c->setVisible (glitch);
        damageGlass.setVisible (! sampler);
        loss.setVisible (! sampler);
        loss.getSlider().setTooltip (glitch ? "The share of slices dropped, as packets lost on the way: silence, faded in and out."
                                            : "The share of frames lost on the way, in bursts. A lost frame is replaced by a repeat of the last "
                                              "one, and after a few, by silence: the stutter of a bad connection.");
        resized();
    }

    tide::GlassPanel& firstGlass() { return shownType == dsp::Type::sampler ? samplerGlass : shownType == dsp::Type::glitch ? glitchGlass : codecGlass; }
    tide::GlassPanel& secondGlass() { return shownType == dsp::Type::sampler ? gritGlass : damageGlass; }

    //==============================================================================
    // Light follows what Digital does: behind Codec, rust with what comes through; behind Damage,
    // a flicker with what is thrown away and a flash for each lost frame; behind Output, the
    // level going out. The view lights the lowpass edge with the same loss. Drawn into the small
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

    void updateLightLevels (float outPeak, float dt, bool audio)
    {
        const float outDb = 20.0f * std::log10 (outPeak + 1.0e-6f);
        const float level = juce::jlimit (0.0f, 1.0f, (outDb + 40.0f) / 40.0f);
        outLight.follow (level, dt);
        keptLight.follow (level * view.keptShare(), dt);
        // What is thrown away, on a dB scale: 1 % of the energy already sounds lossy.
        const float lostShare = 1.0f - view.keptShare();
        const float thrown = audio ? juce::jlimit (0.0f, 1.0f, (10.0f * std::log10 (lostShare + 1.0e-6f) + 40.0f) / 35.0f) : 0.0f;
        // The flicker is only for looks, and lostLight also drives the lowpass edge, which a lite
        // build keeps: there the edge follows the loss without it.
        if constexpr (! tide::kLiteBuild)
            flicker = flicker * 0.7f + 0.3f * random.nextFloat();
        else
            flicker = 1.0f;
        lostLight.follow (juce::jlimit (0.0f, 1.0f, thrown * (0.75f + 0.25f * flicker) + 0.6f * view.recentLoss()), dt, 0.02f, 0.18f);
    }

    void updateLights()
    {
        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const float top = (float) damageGlass.getGlassBoundsInParent().getY() + 16.0f;
        const float bottom = (float) damageGlass.getGlassBoundsInParent().getBottom() - 20.0f;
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
            light ({ (float) firstGlass().getGlassBoundsInParent().getCentreX(), top }, 190.0f, colours::accent, 0.45f * keptLight.value);
            light ({ (float) secondGlass().getGlassBoundsInParent().getCentreX(), top }, 230.0f, colours::accent, 0.6f * lostLight.value);
            light ({ (float) outputGlass.getGlassBoundsInParent().getCentreX(), bottom }, 170.0f, colours::accent, 0.45f * outLight.value);
        });

        for (auto* glass : { &firstGlass(), &secondGlass(), &outputGlass })
            glass->repaint();
    }

    TideDigitalProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    DigitalView view;
    tide::GlassPanel headerGlass, codecGlass, damageGlass, outputGlass, samplerGlass, gritGlass, glitchGlass;

    juce::ComboBox presets;
    tide::Knob bitrate, lowCut;
    tide::Segmented frame;
    tide::Knob swirl, collapse, loss, mix;
    tide::PowerButton listen;
    tide::Segmented type;
    tide::Knob bits, rate, drive, aliasing, glitchLength, skips, stutter;
    dsp::Type shownType = dsp::Type::codec;
    bool typeShown = false;

    Light outLight, keptLight, lostLight;
    float flicker = 0.0f;
    juce::Random random { 11 }; // seeded: the flicker is decoration, and snapshots stay the same
};

//==============================================================================
TideDigitalEditor::TideDigitalEditor (TideDigitalProcessor& p)
    : juce::AudioProcessorEditor (p),
      erodeProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) erodeProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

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

TideDigitalEditor::~TideDigitalEditor() { setLookAndFeel (nullptr); }

void TideDigitalEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideDigitalEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    erodeProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideDigitalEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    // The meters since the last frame. If no block has been processed since then they are just
    // the reset values, not real silence, so keep showing the previous frame's for a moment.
    auto& ui = erodeProcessor.ui;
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
} // namespace tide::digital
