// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/CarveView.h"

namespace tide::carve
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
class TideCarveEditor::Content final : public juce::Component
{
public:
    explicit Content (TideCarveProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          view (p.state),
          headerGlass (backdrop, {}, style (18.0f)),
          keyGlass (backdrop, "Key", style (18.0f)),
          cutGlass (backdrop, "Cut", style (18.0f)),
          outputGlass (backdrop, "Output", style (18.0f)),
          meterGlass (backdrop, "Carved", style (18.0f)),
          threshold (param (state, ids::threshold), "Threshold", colours::sidechain),
          attack (param (state, ids::attack), "Attack", colours::sidechain),
          release (param (state, ids::release), "Release", colours::sidechain),
          depth (param (state, ids::depth), "Depth", colours::reduction),
          margin (param (state, ids::margin), "Margin", colours::reduction),
          mode (param (state, ids::mode), modeNames, colours::reduction),
          low (param (state, ids::low), "Low"),
          high (param (state, ids::high), "High"),
          output (param (state, ids::output), "Output")
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &keyGlass, &cutGlass, &outputGlass, &meterGlass })
            addAndMakeVisible (glass);
        addAndMakeVisible (meter);
        meter.setTitle ("Carved");
        meter.setTooltip ("How much of the track's energy Carve takes away now.");

        const std::initializer_list<juce::Component*> controls { &presets, &threshold, &attack, &release, &depth, &margin, &mode, &low, &high, &output };
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            c->setBufferedToImage (true);
        }
        output.setArcOrigin (0.0f);
        output.setCaptionVisible (false);

        threshold.getSlider().setTooltip ("How loud the key must be in a band, in dB RMS, before that band of this track is cut. "
                                          "Each dB over it cuts one more, down to the depth.");
        attack.getSlider().setTooltip ("How fast a cut follows the key.");
        release.getSlider().setTooltip ("How fast the track comes back when the key goes quiet.");
        depth.getSlider().setTooltip ("The deepest cut in any band.");
        mode.setTooltip ("Key: cut each band by how far the key is over the threshold. "
                         "Unmask: cut only as much as the track covers the key there, plus the margin.");
        margin.getSlider().setTooltip ("Unmask only: how far the key should end up over the track in each band. "
                                       "Below 0 dB the track may stay a little louder.");
        low.getSlider().setTooltip ("Nothing below this frequency is cut.");
        high.getSlider().setTooltip ("Nothing above this frequency is cut.");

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

    void frame (const std::array<float, dsp::kNumBands>& keyDb, const std::array<float, dsp::kNumBands>& trackDb,
                float keyPeakDb, float dt)
    {
        const auto params = reader.read();
        // Margin does nothing in Key mode: it steps back, but stays reachable to set up a switch.
        const float marginAlpha = params.mode == dsp::Mode::unmask ? 1.0f : 0.35f;
        if (! juce::approximatelyEqual (margin.getAlpha(), marginAlpha))
            margin.setAlpha (marginAlpha);
        auto& ui = processor.ui;
        std::array<float, dsp::kNumBands> bells {}, cuts {};
        for (int k = 0; k < dsp::kNumBands; ++k)
        {
            bells[(size_t) k] = ui.bellDb[(size_t) k].load (std::memory_order_relaxed);
            cuts[(size_t) k] = ui.cutDb[(size_t) k].load (std::memory_order_relaxed);
        }
        const int active = ui.activeBands.load();
        view.setFrame (params, keyDb, trackDb, bells, active, ui.sampleRate.load());

        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = view.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (view);
            repaint();
        }
        updateLights (params, keyDb, cuts, active, dt);
        updateMeter (trackDb, cuts, active, dt);

        const auto status = ! ui.sideChainAvailable.load() ? Status::none : (keyPeakDb > -70.0f ? Status::listening : Status::silent);
        if (status != keyStatus)
        {
            keyStatus = status;
            repaint (statusArea.toNearestInt());
        }
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // Header text sits directly on the header glass.
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Carve");

        const auto led = statusArea.withSizeKeepingCentre (7.0f, 7.0f).withX (statusArea.getX());
        const auto [ledColour, label] = [&]() -> std::pair<juce::Colour, const char*> {
            switch (keyStatus)
            {
                case Status::listening: return { colours::sidechain, "Listening to the key" };
                case Status::silent:    return { colours::sidechain.withAlpha (0.4f), "The key is silent: route a track to the side chain" };
                case Status::none:      break;
            }
            // Carve does nothing without a key: a problem, in red, as in Press and Echo.
            return { colours::warning, "Pick a side chain in the host" };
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

        // What is left between the header and the lower glass is the clear view of the spectrum.
        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 362.0f });
        {
            // The Carved meter's glass stands beside the spectrum.
            const auto strip = view.meterArea().getSmallestIntegerContainer();
            meterGlass.setGlassBounds (juce::Rectangle<int>::leftTopRightBottom (strip.getX(), 62, 990, 416));
            meter.setBounds (meterGlass.getGlassBoundsInParent());
        }

        keyGlass.setGlassBounds ({ 10, 424, 330, 206 });
        cutGlass.setGlassBounds ({ 348, 424, 450, 206 });
        outputGlass.setGlassBounds ({ 806, 424, 184, 206 });
        row (keyGlass.getContentBounds(), { &threshold, &attack, &release });
        auto cutArea = cutGlass.getContentBounds();
        mode.setBounds (cutArea.removeFromTop (26).reduced (110, 0));
        row (cutArea, { &depth, &margin, &low, &high });
        output.setBounds (outputGlass.getContentBounds().reduced (24, 4));
    }

private:
    enum class Status { none, silent, listening };

    static void row (juce::Rectangle<int> area, std::initializer_list<tide::Knob*> knobs)
    {
        const int w = area.getWidth() / (int) knobs.size();
        for (auto* k : knobs)
            k->setBounds (area.removeFromLeft (w).reduced (4, 0));
    }

    //==============================================================================
    // Light behind the glass follows what Carve does, at each band's place on the spectrum:
    // violet along the bottom where the key is loud, amber along the top of the panels where the
    // track is cut. Drawn into the small blurred backdrop, so it costs a few dozen gradients on a
    // quarter-size image, not a recapture.
    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt)
        {
            const float tau = target > value ? 0.02f : 0.18f; // quick to light, slower to fade
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };

    void updateMeter (const std::array<float, dsp::kNumBands>& trackDb, const std::array<float, dsp::kNumBands>& cuts,
                      int active, float dt)
    {
        // The share of the track's energy the cut takes away: each band's power coming in, against
        // the same less its cut (the overlap compensation makes the cut at a band's centre the one it
        // asked for). Smoothed a little, so the tubes can be read.
        double in = 0.0, out = 0.0;
        for (int k = 0; k < active; ++k)
        {
            const double power = std::pow (10.0, (double) trackDb[(size_t) k] / 10.0);
            in += power;
            out += power * std::pow (10.0, (double) juce::jmin (0.0f, cuts[(size_t) k]) / 10.0);
        }
        const float target = in > 1.0e-9 ? (float) (100.0 * (1.0 - out / in)) : 0.0f;
        carvedPercent += (target - carvedPercent) * (1.0f - std::exp (-dt / 0.12f));
        meter.update (juce::jlimit (0.0f, 100.0f, carvedPercent), dt);
    }

    void updateLights (const dsp::EngineParams& params, const std::array<float, dsp::kNumBands>& keyDb,
                       const std::array<float, dsp::kNumBands>& cuts, int active, float dt)
    {
        for (int k = 0; k < dsp::kNumBands; ++k)
        {
            const bool in = k < active;
            // The key lights from 24 dB under the threshold; the cut from nothing to 12 dB.
            const float over = (keyDb[(size_t) k] - (params.thresholdDb - 24.0f)) / 30.0f;
            keyLights[(size_t) k].follow (in ? juce::jlimit (0.0f, 1.0f, over) : 0.0f, dt);
            cutLights[(size_t) k].follow (in ? juce::jlimit (0.0f, 1.0f, -cuts[(size_t) k] / 12.0f) : 0.0f, dt);
        }

        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const float top = (float) keyGlass.getGlassBoundsInParent().getY() + 18.0f;
        const float bottom = (float) keyGlass.getGlassBoundsInParent().getBottom() - 16.0f;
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
            meter.paintLight (g); // from the top of its glass down to the needle
            for (int k = 0; k < active; ++k)
            {
                const float x = view.xForFreq ((float) dsp::Engine::bandHz (k));
                light ({ x, bottom }, 70.0f, colours::sidechain, 0.42f * keyLights[(size_t) k].value);
                light ({ x, top }, 70.0f, colours::reduction, 0.55f * cutLights[(size_t) k].value);
            }
        });

        for (auto* glass : { &keyGlass, &cutGlass, &outputGlass, &meterGlass })
            glass->repaint();
    }

    TideCarveProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    CarveView view;
    tide::GlassPanel headerGlass, keyGlass, cutGlass, outputGlass, meterGlass;
    // How much of the track's energy Carve takes away now, as a meter beside the spectrum.
    tide::NeedleMeter meter { { 100.0f,
                                { 0.0f, 5.0f, 10.0f, 15.0f, 20.0f, 25.0f, 30.0f, 35.0f, 40.0f, 45.0f, 50.0f,
                                  55.0f, 60.0f, 65.0f, 70.0f, 75.0f, 80.0f, 85.0f, 90.0f, 95.0f, 100.0f },
                                { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f },
                                "%", 3, 0, false, colours::reduction } };
    float carvedPercent = 0.0f;

    juce::ComboBox presets;
    tide::Knob threshold, attack, release, depth, margin;
    tide::Segmented mode;
    tide::Knob low, high, output;

    std::array<Light, dsp::kNumBands> keyLights, cutLights;
    juce::Rectangle<float> statusArea;
    Status keyStatus = Status::none;
};

//==============================================================================
TideCarveEditor::TideCarveEditor (TideCarveProcessor& p)
    : juce::AudioProcessorEditor (p),
      carveProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    heldKey.fill (-120.0f);
    heldTrack.fill (-120.0f);
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) carveProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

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

TideCarveEditor::~TideCarveEditor() { setLookAndFeel (nullptr); }

void TideCarveEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideCarveEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    carveProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideCarveEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    // The key levels since the last frame. If no block has been processed since then they are just
    // the reset values, not real silence, so keep showing the previous frame's for a moment.
    auto& ui = carveProcessor.ui;
    const auto blocks = ui.blocksProcessed.load (std::memory_order_acquire);
    const bool fresh = blocks != lastBlockCount;
    lastBlockCount = blocks;
    std::array<float, dsp::kNumBands> key {}, track {};
    for (int k = 0; k < dsp::kNumBands; ++k)
    {
        key[(size_t) k] = ui.keyDb[(size_t) k].exchange (-120.0f);
        track[(size_t) k] = ui.trackDb[(size_t) k].exchange (-120.0f);
    }
    const float keyPeak = ui.keyPeakDb.exchange (-120.0f);
    if (fresh)
    {
        heldKey = key;
        heldTrack = track;
        heldKeyPeak = keyPeak;
        secondsWithoutAudio = 0.0f;
    }
    else if ((secondsWithoutAudio += dt) > 0.25f)
    {
        heldKey.fill (-120.0f); // the host has stopped calling us (e.g. transport stopped)
        heldTrack.fill (-120.0f);
        heldKeyPeak = -120.0f;
    }

    content->frame (heldKey, heldTrack, heldKeyPeak, dt);
}
} // namespace tide::carve
