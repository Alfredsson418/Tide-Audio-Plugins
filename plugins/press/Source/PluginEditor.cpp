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
          headerGlass (backdrop, {}, style (18.0f)),
          historyGlass (backdrop, {}, style (16.0f)),
          meterGlass (backdrop, "Gain Reduction", style (18.0f)),
          bandGlass (backdrop, "Band", style (18.0f)),
          dynamicsGlass (backdrop, "Dynamics", style (18.0f)),
          sidechainGlass (backdrop, "Side Chain Filter", style (18.0f)),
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
        // Z-order: the spectrum at the back, glass over it, controls on the glass.
        addAndMakeVisible (spectrum);
        for (auto* glass : { &headerGlass, &historyGlass, &meterGlass, &bandGlass, &dynamicsGlass, &sidechainGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &history, &meter, &presets,
                                                                 &threshold, &ratio, &knee, &makeup, &attack, &release, &lookahead, &mix, &detection,
                                                                 &lowOn, &lowFreq, &lowSlope, &highOn, &highFreq, &highSlope,
                                                                 &source, &hpfOn, &hpfFreq, &lpfOn, &lpfFreq, &link, &listen };
        for (auto* c : controls)
            addAndMakeVisible (c);

        // The glass under the controls redraws every frame; cache the controls themselves so only
        // the ones that changed are re-rendered.
        for (auto* c : controls)
            if (c != &history && c != &meter)
                c->setBufferedToImage (true);

        makeup.setArcOrigin (0.0f);
        for (auto* k : { &lowFreq, &highFreq, &hpfFreq, &lpfFreq })
            k->setCaptionVisible (false);

        detection.setTooltip ("Peak follows every transient; RMS follows loudness over about 10 ms.");
        source.setTooltip ("External listens to the track routed to the side chain.");
        listen.setTooltip ("Hear what the detector hears: the side-chain signal after its filters.");
        link.getSlider().setTooltip ("How much the two channels share one gain reduction. 100% keeps the stereo image steady.");
        lookahead.getSlider().setTooltip ("Lets the compressor react before a transient arrives. The plug-in always reports 10 ms latency so this can be automated.");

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

    void frame (const std::vector<float>& out, const std::vector<float>& sc, const std::vector<float>& scUnfiltered,
                float grDb, float curveGrDb, float scDb, float dt)
    {
        const bool external = param (state, ids::scSource).getValue() >= 0.5f;
        const bool listening = param (state, ids::listen).getValue() >= 0.5f;
        spectrum.setFrame (out, sc, scUnfiltered, curveGrDb, external || listening || hpfOn.getToggleState() || lpfOn.getToggleState());
        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = spectrum.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (spectrum);
            repaint();
        }
        updateLights (out, grDb, scDb, dt);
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

    void paintOverChildren (juce::Graphics& g) override
    {
        // Header text sits directly on the header glass.
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Press");

        g.setFont (Fonts::caption (9.5f));
        g.setColour (colours::textDim);
        g.drawText ("SIDE CHAIN", sourceCaption, juce::Justification::centredRight, false);

        const auto led = statusArea.withSizeKeepingCentre (7.0f, 7.0f).withX (statusArea.getX());
        const auto [ledColour, label] = [&]() -> std::pair<juce::Colour, const char*> {
            switch (keyStatus)
            {
                case Status::keyOk:     return { colours::sidechain, "Key signal" };
                case Status::keySilent: return { colours::textFaint, "No key signal" };
                case Status::noBus:     return { colours::warning, "Pick a side chain in the host" };
                case Status::internal:  break;
            }
            return { colours::accentSoft, "Self-keyed" };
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
        // Full-bleed spectrum; glass floats over it with a 10 px gutter.
        spectrum.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            presets.setBounds (h.withTrimmedLeft (170).withWidth (250).withSizeKeepingCentre (250, 28));
            source.setBounds (h.removeFromRight (176).withSizeKeepingCentre (176, 26));
            sourceCaption = h.removeFromRight (82).toFloat().withTrimmedRight (10.0f);
            statusArea = juce::Rectangle<float> ((float) presets.getRight() + 24.0f, (float) h.getY(), sourceCaption.getX() - (float) presets.getRight() - 24.0f, (float) h.getHeight());
        }

        // What is left between the header and the lower glass is the clear view of the spectrum.
        spectrum.setClearArea ({ 0.0f, 56.0f, 1000.0f, 290.0f });
        {
            // The meter's glass stands beside the spectrum, and the meter reads on the response curve's scale.
            const auto strip = spectrum.meterArea().getSmallestIntegerContainer();
            meterGlass.setGlassBounds (juce::Rectangle<int>::leftTopRightBottom (strip.getX() + 10, 62, 990, 344));
            const auto area = meterGlass.getGlassBoundsInParent();
            meter.setBounds (area);
            const float zeroY = spectrum.yForReduction (0.0f);
            meter.setScale (zeroY - (float) area.getY(), spectrum.yForReduction (1.0f) - zeroY);
        }

        historyGlass.setGlassBounds ({ 10, 352, 980, 64 });
        history.setBounds (historyGlass.getGlassBoundsInParent().reduced (14, 8));

        bandGlass.setGlassBounds ({ 10, 424, 296, 206 });
        dynamicsGlass.setGlassBounds ({ 314, 424, 372, 206 });
        sidechainGlass.setGlassBounds ({ 694, 424, 296, 206 });
        layoutBand (bandGlass.getContentBounds());
        layoutDynamics (dynamicsGlass.getContentBounds());
        layoutSidechain (sidechainGlass.getContentBounds());
    }

private:
    enum class Status { internal, keyOk, keySilent, noBus };

    static glass::SurfaceStyle style (float cornerRadius)
    {
        glass::SurfaceStyle s;
        s.cornerRadius = cornerRadius;
        return s;
    }

    void layoutBand (juce::Rectangle<int> area)
    {
        auto column = [] (juce::Rectangle<int> col, tide::PowerButton& on, tide::Knob& knob, tide::Segmented& slope)
        {
            on.setBounds (col.removeFromTop (22).reduced (6, 0));
            slope.setBounds (col.removeFromBottom (24).reduced (8, 0));
            knob.setBounds (col.reduced (0, 4));
        };
        const int w = area.getWidth() / 2;
        column (area.removeFromLeft (w), lowOn, lowFreq, lowSlope);
        column (area, highOn, highFreq, highSlope);
    }

    void layoutDynamics (juce::Rectangle<int> area)
    {
        detection.setBounds (dynamicsGlass.getCaptionBounds().removeFromRight (108).withSizeKeepingCentre (108, 22));
        constexpr int rowGap = 10;
        auto top = area.removeFromTop ((area.getHeight() - rowGap) / 2);
        area.removeFromTop (rowGap);
        auto row = [] (juce::Rectangle<int> rowArea, std::initializer_list<tide::Knob*> knobs)
        {
            const int w = rowArea.getWidth() / (int) knobs.size();
            for (auto* k : knobs)
                k->setBounds (rowArea.removeFromLeft (w).reduced (2, 0));
        };
        row (top, { &threshold, &ratio, &knee, &makeup });
        row (area, { &attack, &release, &lookahead, &mix });
    }

    //==============================================================================
    // Light behind the glass: amber swells with gain reduction under the dynamics and fills the
    // meter's glass from the top down to the reduction, as a meter would,
    // violet follows the key under the side chain panel, and the accent follows the level in the
    // band, sitting under the band's own frequencies. Drawn into the small blurred backdrop,
    // so it costs a few gradients on a quarter-size image, not a recapture.
    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt)
        {
            const float tau = target > value ? 0.035f : 0.40f; // swell quickly, fade like a breath
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };

    std::pair<float, float> bandEdges() const
    {
        auto edge = [&] (const char* onId, const char* freqId, float off)
        {
            auto& f = param (state, freqId);
            return param (state, onId).getValue() >= 0.5f ? f.convertFrom0to1 (f.getValue()) : off;
        };
        return { edge (ids::lowOn, ids::lowFreq, SpectrumAnalyser::kMinHz), edge (ids::highOn, ids::highFreq, SpectrumAnalyser::kMaxHz) };
    }

    float bandLevelDb (const std::vector<float>& levels, float lo, float hi) const
    {
        float sum = 0.0f;
        int count = 0;
        for (int i = 0; i < (int) levels.size(); ++i)
            if (const float hz = SpectrumAnalyser::frequencyAt (i); hz >= lo && hz <= hi)
            {
                sum += levels[(size_t) i];
                ++count;
            }
        return count > 0 ? sum / (float) count : -120.0f;
    }

    void updateLights (const std::vector<float>& out, float grDb, float scDb, float dt)
    {
        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const auto [lo, hi] = bandEdges();
        reductionLight.follow (std::pow (juce::jlimit (0.0f, 1.0f, grDb / 18.0f), 0.7f), dt);
        // The meter's light reads the needle, so the two always agree.
        const float meterLightDb = juce::jmax (0.0f, meter.needleDb());
        const float meterLightY = spectrum.yForReduction (meterLightDb);
        keyLight.follow (juce::jmap (juce::jlimit (-54.0f, -6.0f, scDb), -54.0f, -6.0f, 0.0f, 1.0f), dt);
        bandLight.follow (juce::jmap (juce::jlimit (-72.0f, -24.0f, bandLevelDb (out, lo, hi)), -72.0f, -24.0f, 0.0f, 1.0f), dt);

        const float bandX = (float) spectrum.getX() + spectrum.xForFreq (std::sqrt (lo * hi));

        const auto dyn = dynamicsGlass.getGlassBoundsInParent().toFloat();
        const auto sc = sidechainGlass.getGlassBoundsInParent().toFloat();
        const auto hist = historyGlass.getGlassBoundsInParent().toFloat();
        const auto mtr = meterGlass.getGlassBoundsInParent().toFloat();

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
            light ({ juce::jlimit (60.0f, 940.0f, bandX), hist.getBottom() + 40.0f }, 230.0f, colours::accent, 0.25f * bandLight.value);
            light ({ sc.getCentreX(), sc.getCentreY() + 30.0f }, 220.0f, colours::sidechain, 0.55f * keyLight.value);
            light ({ dyn.getCentreX(), dyn.getCentreY() + 20.0f }, 250.0f, colours::reduction, 0.60f * reductionLight.value);
            // The meter's light hangs from the top of its glass down to the reduction, on the needle's
            // scale: brightest in the middle and fading to the sides, an oval reaching down to the
            // level with a soft edge there, rather than a pulse.
            if (meterLightDb > 0.05f)
            {
                const float edge = 26.0f, amount = 0.5f;
                const float top = mtr.getY() - 10.0f, depth = meterLightY + edge - top;
                const float halfWidth = mtr.getWidth() * 0.62f;
                juce::Graphics::ScopedSaveState save (g);
                g.addTransform (juce::AffineTransform::scale (halfWidth / depth, 1.0f, mtr.getCentreX(), top));
                juce::ColourGradient grad (colours::reduction.withAlpha (amount), mtr.getCentreX(), top,
                                           colours::reduction.withAlpha (0.0f), mtr.getCentreX() + depth, top, true);
                grad.addColour (juce::jlimit (0.0, 1.0, (double) ((depth - edge * 1.5f) / depth)), colours::reduction.withAlpha (amount * 0.7f));
                g.setGradientFill (grad);
                g.fillRect (juce::Rectangle<float> (mtr.getCentreX() - depth, top, depth * 2.0f, depth));
            }
        });

        for (auto* glass : { &historyGlass, &meterGlass, &bandGlass, &dynamicsGlass, &sidechainGlass })
            glass->repaint();
    }

    Light reductionLight, keyLight, bandLight;

    void layoutSidechain (juce::Rectangle<int> area)
    {
        listen.setBounds (sidechainGlass.getCaptionBounds().removeFromRight (74).withSizeKeepingCentre (74, 20));
        const int w = area.getWidth() / 3;
        auto hpf = area.removeFromLeft (w), lpf = area.removeFromLeft (w), lnk = area;
        hpfOn.setBounds (hpf.removeFromTop (22).reduced (2, 0));
        lpfOn.setBounds (lpf.removeFromTop (22).reduced (2, 0));
        hpfFreq.setBounds (hpf.reduced (0, 4));
        lpfFreq.setBounds (lpf.reduced (0, 4));
        // Line the Link dial up with the filter dials: their 22 px switch row vs. its 15 px caption.
        link.setBounds (lnk.withTrimmedTop (22 - 15).reduced (0, 4));
    }

    TidePressProcessor& processor;
    juce::AudioProcessorValueTreeState& state;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    SpectrumView spectrum;
    tide::GlassPanel headerGlass, historyGlass, meterGlass, bandGlass, dynamicsGlass, sidechainGlass;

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

    juce::Rectangle<float> sourceCaption, statusArea;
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

void TidePressEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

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
    sidechainUnfilteredAnalyser.update (pressProcessor.ui.sidechainUnfiltered, sr, dt);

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

    content->frame (outputAnalyser.getLevels(), sidechainAnalyser.getLevels(), sidechainUnfilteredAnalyser.getLevels(), heldGainReduction, curveGainReduction, heldSidechain, dt);
}
} // namespace tide::press
