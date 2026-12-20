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
          bitrate (param (state, ids::bitrate), "Bitrate"),
          lowCut (param (state, ids::lowCut), "Low cut"),
          frame (param (state, ids::frame), frameNames),
          swirl (param (state, ids::swirl), "Swirl"),
          collapse (param (state, ids::collapse), "Collapse"),
          loss (param (state, ids::loss), "Loss"),
          mix (param (state, ids::mix), "Mix"),
          listen (param (state, ids::listen), "Lost"),
          codecType (param (state, ids::codecType), codecNames),
          speaker (param (state, ids::speaker), speakerNames)
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &codecGlass, &damageGlass, &outputGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &codecType, &speaker, &bitrate, &lowCut, &frame, &swirl,
                                                                 &collapse, &loss, &mix, &listen };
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
        listen.setTooltip ("Hear only what the codec throws away.");
        codecType.setTooltip ("Music: a codec for any sound, as in MP3s and streams. Voice: a speech codec, as phones and calls use: "
                              "it rebuilds the sound from a model of a voice, so it turns buzzy and robotic on anything, and below "
                              "14 kbps it is a phone line.");
        speaker.setTooltip ("The small speaker the coded sound plays on: a phone's, a laptop's, or a car's.");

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
        // Voice keeps its own 20 ms frames, and one channel.
        const bool music = params.codec == dsp::CodecType::music;
        if (frame.isVisible() != music)
        {
            frame.setVisible (music);
            collapse.setEnabled (music);
            repaint (codecGlass.getCaptionBounds());
        }

        dsp::FrameView frames[TideDigitalProcessor::UiFeed::kFrames];
        const int n = processor.ui.pullFrames (frames, TideDigitalProcessor::UiFeed::kFrames);
        view.pushFrames (frames, n);
        updateLightLevels (outPeak, dt, audio);
        view.setFrame (params, dt, lostLight.value);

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
        g.setFont (Fonts::caption());
        g.setColour (colours::textDim);
        g.drawText ("PLAYED ON", playedOnLabel.toFloat().withTrimmedRight (8.0f), juce::Justification::centredRight, false);
        if (! frame.isVisible())
            g.drawText ("20 MS FRAMES", frame.getBounds().toFloat().withTrimmedRight (10.0f), juce::Justification::centredRight, false);
    }

    void resized() override
    {
        // Full-bleed display; glass floats over it with a 10 px gutter.
        view.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            presets.setBounds (h.withTrimmedLeft (170).withWidth (250).withSizeKeepingCentre (250, 28));
            speaker.setBounds (h.removeFromRight (256).withSizeKeepingCentre (256, 24));
            playedOnLabel = h.removeFromRight (80);
            h.removeFromRight (12);
            codecType.setBounds (h.removeFromRight (140).withSizeKeepingCentre (140, 24));
        }

        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 362.0f });

        codecGlass.setGlassBounds ({ 10, 424, 300, 206 });
        damageGlass.setGlassBounds ({ 318, 424, 420, 206 });
        outputGlass.setGlassBounds ({ 746, 424, 244, 206 });

        frame.setBounds (codecGlass.getCaptionBounds().removeFromRight (200).withSizeKeepingCentre (200, 22));
        {
            auto c = codecGlass.getContentBounds();
            const int w = c.getWidth() / 2;
            bitrate.setBounds (c.removeFromLeft (w).reduced (8, 4));
            lowCut.setBounds (c.reduced (8, 4));
        }
        {
            auto d = damageGlass.getContentBounds();
            const int w = d.getWidth() / 3;
            swirl.setBounds (d.removeFromLeft (w).reduced (8, 4));
            collapse.setBounds (d.removeFromLeft (w).reduced (8, 4));
            loss.setBounds (d.reduced (8, 4));
        }
        {
            auto o = outputGlass.getContentBounds();
            auto side = o.removeFromRight (86);
            listen.setBounds (side.withSizeKeepingCentre (side.getWidth(), 22));
            mix.setBounds (o.reduced (8, 4));
        }
    }

private:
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
            light ({ (float) codecGlass.getGlassBoundsInParent().getCentreX(), top }, 190.0f, colours::accent, 0.45f * keptLight.value);
            light ({ (float) damageGlass.getGlassBoundsInParent().getCentreX(), top }, 230.0f, colours::accent, 0.6f * lostLight.value);
            light ({ (float) outputGlass.getGlassBoundsInParent().getCentreX(), bottom }, 170.0f, colours::accent, 0.45f * outLight.value);
        });

        for (auto* glass : { &codecGlass, &damageGlass, &outputGlass })
            glass->repaint();
    }

    TideDigitalProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    DigitalView view;
    tide::GlassPanel headerGlass, codecGlass, damageGlass, outputGlass;

    juce::ComboBox presets;
    tide::Knob bitrate, lowCut;
    tide::Segmented frame;
    tide::Knob swirl, collapse, loss, mix;
    tide::PowerButton listen;
    tide::Segmented codecType, speaker;
    juce::Rectangle<int> playedOnLabel;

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
