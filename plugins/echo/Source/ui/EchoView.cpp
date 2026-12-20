// SPDX-License-Identifier: GPL-3.0-or-later
#include "EchoView.h"

namespace tide::echo
{
namespace
{
    constexpr float kReadoutRow = 30.0f; // room above the plot for the time readout
    constexpr float kLabelRow = 20.0f;   // room below the plot for the time labels
    constexpr float kFloorDb = -60.0f;   // a tap this quiet has no height
    constexpr float kGrab = 8.0f;
    constexpr float kFlashSeconds = 0.6f;    // how long a head's flash takes to fade
    constexpr float kFlashJump = 0.12f;      // how far a tap's light must jump in a frame to flash its head
    constexpr float kFlashFullRiseDb = 12.0f;   // an output rise this sharp gives a full flash
    constexpr float kFlashMinStrength = 0.15f;  // weaker than this, none
    constexpr float kRiseFallDbPerSecond = 200.0f; // the prediction and the output may be a frame or two apart
    constexpr float kMaxSpanSeconds = 12.0f;

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }
} // namespace

EchoView::EchoView (juce::AudioProcessorValueTreeState& s)
    : time (param (s, ids::time)),
      note (param (s, ids::note)),
      offset (param (s, ids::offset)),
      timeAttachment (time, [] (float) {}),
      noteAttachment (note, [] (float) {}),
      offsetAttachment (offset, [] (float) {})
{
    setOpaque (true);
    setTitle ("Repeats");
    setTooltip ("Each repeat, left channel above and right below. Drag the first left repeat to set the time, the first right one to set the offset.");
    taps.reserve ((size_t) kMaxTaps);
}

void EchoView::setFrame (const dsp::EngineParams& p, const std::vector<float>& tapLights, float wetRiseDb, float dt)
{
    params = p;
    dsp::Engine::Tap buffer[kMaxTaps];
    const int count = dsp::Engine::taps (params, kMaxSpanSeconds, buffer, kMaxTaps);
    taps.assign (buffer, buffer + count);
    lights = tapLights;

    for (auto& f : flashes)
        f = juce::jmax (0.0f, f - dt / kFlashSeconds);
    tapeSeconds = std::fmod (tapeSeconds + dt, 3600.0f);
    // The prediction says which repeat starts; the output says whether it did, and how sharply.
    recentRiseDb = std::max (wetRiseDb, recentRiseDb - kRiseFallDbPerSecond * dt);
    const float strength = juce::jlimit (0.0f, 1.0f, recentRiseDb / kFlashFullRiseDb);
    for (int i = 0; i < (int) taps.size() && i < (int) lights.size() && i < kMaxTaps; ++i)
    {
        const float lit = lights[(size_t) i];
        if (lit - previousLights[(size_t) i] > kFlashJump && strength >= kFlashMinStrength)
            flashes[(size_t) i] = juce::jmax (flashes[(size_t) i], strength);
        previousLights[(size_t) i] = lit;
    }
    if (dragging == Target::none)
        chooseSpan(); // keep the scale still under the mouse while dragging
    // Only the clear area moves; repainting all of it would redraw every glass panel too.
    repaint (clear.getSmallestIntegerContainer());
}

void EchoView::chooseSpan()
{
    // Long enough to show the repeats until they fade (60 dB down), at least two full cycles,
    // rounded up to a readable length.
    const auto t = dsp::Engine::delayTimes (params);
    const float cycle = (params.mode == dsp::Mode::pingPong ? t.leftMs + t.rightMs : std::max (t.leftMs, t.rightMs)) * 0.001f;
    float last = 0.0f;
    for (const auto& tap : taps)
        last = std::max (last, tap.seconds);
    const float wanted = juce::jlimit (cycle * 2.2f, kMaxSpanSeconds, last * 1.06f);
    for (float nice : { 0.05f, 0.1f, 0.2f, 0.25f, 0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f })
        if (nice >= wanted)
        {
            spanSeconds = nice;
            return;
        }
    spanSeconds = kMaxSpanSeconds;
}

void EchoView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

void EchoView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    plot = clear.withTrimmedTop (kReadoutRow).withTrimmedBottom (kLabelRow).reduced (40.0f, 0.0f);
    centreY = plot.getCentreY();
}

float EchoView::xForSeconds (float s) const noexcept { return plot.getX() + plot.getWidth() * s / spanSeconds; }
float EchoView::secondsForX (float x) const noexcept { return (x - plot.getX()) / plot.getWidth() * spanSeconds; }

float EchoView::tapHeight (float gain) const noexcept
{
    const float db = juce::Decibels::gainToDecibels (gain, kFloorDb);
    return (plot.getHeight() * 0.5f - 6.0f) * juce::jlimit (0.0f, 1.0f, 1.0f - db / kFloorDb);
}

int EchoView::firstTap (int channel) const noexcept
{
    for (int i = 0; i < (int) taps.size(); ++i)
        if (taps[(size_t) i].channel == channel)
            return i;
    return -1;
}

juce::String EchoView::staticKey() const
{
    // The background follows the size, the clear area and the grid (span, and the beat when synced).
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "|" + clear.toString() + "|" + juce::String (spanSeconds)
         + "|" + (params.sync ? juce::String (params.bpm, 2) : juce::String ("free"));
}

//==============================================================================
void EchoView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    if constexpr (! tide::kLiteBuild)
        paintTape (g); // a character touch: the lite build leaves it out
    paintTaps (g);
    paintReadout (g);
}

void EchoView::drawStaticLayer (juce::Graphics& g)
{
    // The background and its glows are the most expensive things on screen (large gradients) and
    // only change with the size and the grid. Cache them, once per render scale: the screen and the
    // quarter-size backdrop capture both paint this view.
    const float scale = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto key = staticKey();

    auto* layer = std::find_if (std::begin (staticLayers), std::end (staticLayers),
                                [&] (const StaticLayer& l) { return juce::approximatelyEqual (l.scale, scale); });
    if (layer == std::end (staticLayers))
    {
        layer = &staticLayers[nextStaticLayer];
        nextStaticLayer = (nextStaticLayer + 1) % (int) std::size (staticLayers);
        layer->key.clear();
    }

    if (layer->key != key || ! layer->image.isValid())
    {
        layer->image = juce::Image (juce::Image::RGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                                    juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), false);
        juce::Graphics lg (layer->image);
        lg.addTransform (juce::AffineTransform::scale (scale));
        paintBackground (lg);
        paintGrid (lg);
        layer->key = key;
        layer->scale = scale;
    }
    g.drawImage (layer->image, getLocalBounds().toFloat());
}

void EchoView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff08090a), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient light on black for the glass to pick up: the accent along the timeline, violet low on the right.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getWidth() * 0.3f, centreY }, b.getWidth() * 0.45f, colours::accent.withAlpha (0.10f));
    glow ({ b.getWidth() * 0.85f, b.getBottom() }, b.getWidth() * 0.4f, colours::sidechain.withAlpha (0.08f));
}

void EchoView::paintGrid (juce::Graphics& g)
{
    // Beats when synced (doubling until they are not too dense), round times otherwise.
    float step = 0.0f;
    if (params.sync)
    {
        step = 60.0f / juce::jlimit (20.0f, 999.0f, params.bpm);
        while (spanSeconds / step > 16.0f) step *= 2.0f;
        while (spanSeconds / step < 4.0f) step *= 0.5f;
    }
    else
    {
        for (float s : { 0.001f, 0.002f, 0.005f, 0.01f, 0.02f, 0.05f, 0.1f, 0.2f, 0.25f, 0.5f, 1.0f, 2.0f })
            if (spanSeconds / s <= 12.0f)
            {
                step = s;
                break;
            }
    }

    g.setColour (colours::gridStrong);
    g.fillRect (juce::Rectangle<float> (plot.getX(), std::round (centreY), plot.getWidth(), 1.0f));

    g.setFont (Fonts::get (10.5f));
    const float beat = 60.0f / juce::jlimit (20.0f, 999.0f, params.bpm);
    for (int i = 0;; ++i)
    {
        const float s = step * (float) i;
        if (s > spanSeconds + 1.0e-4f)
            break;
        const float x = std::round (xForSeconds (s));
        g.setColour (i == 0 ? colours::gridStrong : colours::grid);
        g.fillRect (juce::Rectangle<float> (x, plot.getY(), 1.0f, plot.getHeight()));

        juce::String label;
        if (i == 0)
            label = "0";
        else if (params.sync)
            label = juce::String (s / beat, s / beat < 1.0f ? 2 : (std::abs (s / beat - std::round (s / beat)) < 1.0e-3f ? 0 : 1));
        else
            label = formatTime (s * 1000.0f);
        g.setColour (colours::textFaint);
        g.drawText (label, juce::Rectangle<float> (x - 30.0f, plot.getBottom() + 3.0f, 60.0f, 14.0f), juce::Justification::centred, false);
    }

    g.setFont (Fonts::caption (9.5f));
    g.drawText ("L", juce::Rectangle<float> (plot.getX() - 30.0f, plot.getY(), 20.0f, 14.0f), juce::Justification::centredRight, false);
    g.drawText ("R", juce::Rectangle<float> (plot.getX() - 30.0f, plot.getBottom() - 14.0f, 20.0f, 14.0f), juce::Justification::centredRight, false);
}

void EchoView::paintTaps (juce::Graphics& g)
{
    // The dry signal at 0, then each repeat as a bar from the centre line, lit while it sounds.
    g.setColour (colours::textDim.withAlpha (0.7f));
    g.fillRoundedRectangle (juce::Rectangle<float> (3.0f, plot.getHeight() - 12.0f).withCentre ({ xForSeconds (0.0f), centreY }), 1.5f);

    for (int i = (int) taps.size(); --i >= 0;)
    {
        const auto& tap = taps[(size_t) i];
        if (tap.seconds > spanSeconds)
            continue;
        const float lit = i < (int) lights.size() ? lights[(size_t) i] : 0.0f;
        const float x = xForSeconds (tap.seconds);
        const float h = juce::jmax (2.0f, tapHeight (tap.gain));
        const auto bar = tap.channel == 0 ? juce::Rectangle<float> (x - 1.5f, centreY - h, 3.0f, h)
                                          : juce::Rectangle<float> (x - 1.5f, centreY + 1.0f, 3.0f, h);
        const bool hot = (hover == Target::time || dragging == Target::time) ? i == firstTap (0)
                       : (hover == Target::offset || dragging == Target::offset) && i == firstTap (1);

        if (lit > 0.01f)
        {
            g.setColour (colours::accent.withAlpha (0.28f * lit));
            g.fillRoundedRectangle (bar.expanded (4.0f, 2.0f), 4.0f);
        }
        g.setColour (colours::accent.withAlpha (juce::jmin (1.0f, 0.45f + 0.55f * lit + (hot ? 0.3f : 0.0f))));
        g.fillRoundedRectangle (bar, 1.5f);
        // A cap at the tip, so the loudness reads at a glance.
        const float tipY = tap.channel == 0 ? bar.getY() : bar.getBottom();
        g.fillEllipse (juce::Rectangle<float> (hot ? 9.0f : 6.0f, hot ? 9.0f : 6.0f).withCentre ({ x, tipY }));
    }
}

void EchoView::paintTape (juce::Graphics& g)
{
    // Character: a tape echo along the centre line. The tape runs from the record head at the dry
    // hit past a playback head at each repeat, at the display's own time scale, so a point on it
    // reaches each head exactly when that repeat sounds. Each head glows with its repeat's light,
    // dims with the loop, and flashes as the repeat starts. Inside the plot, under the repeats.
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (plot.getSmallestIntegerContainer());

    const float tapeHalf = 16.0f, headHalfWidth = 13.0f, headHalfHeight = 26.0f, rollerRadius = 20.0f;
    // In from the left edge, over the record head at the dry hit, to a guide roller at the right end.
    const float rightRoller = plot.getRight() - rollerRadius - 2.0f;
    const auto tape = juce::Rectangle<float>::leftTopRightBottom (plot.getX(), centreY - tapeHalf, rightRoller, centreY + tapeHalf);

    // One head per moment: in stereo the two channels repeat together and share it.
    auto head = [&] (float x, float light, float loud, bool record)
    {
        const auto body = juce::Rectangle<float> (headHalfWidth * 2.0f, headHalfHeight * 2.0f).withCentre ({ x, centreY });
        if (light > 0.01f)
        {
            g.setColour (colours::accent.withAlpha (0.16f * light));
            g.fillRoundedRectangle (body.expanded (7.0f), headHalfWidth + 7.0f);
        }
        g.setColour (juce::Colour (0xff1a1c20).withAlpha (0.9f));
        g.fillRoundedRectangle (body, headHalfWidth);
        g.setColour ((record ? colours::text : colours::accent.interpolatedWith (colours::text, 0.5f))
                         .withAlpha (0.10f + 0.10f * loud + 0.45f * light));
        g.drawRoundedRectangle (body.reduced (0.5f), headHalfWidth, 1.2f);
        // The head's face: the polished strip the tape runs over.
        g.setColour (colours::text.withAlpha (0.05f + 0.10f * light));
        g.fillRoundedRectangle (body.reduced (headHalfWidth * 0.45f, headHalfHeight * 0.25f), 2.0f);
    };

    struct Head { float seconds, light, loud; };
    std::array<Head, kMaxTaps> heads {};
    int count = 0;
    for (int i = 0; i < (int) taps.size() && i < kMaxTaps; ++i)
    {
        const auto& tap = taps[(size_t) i];
        if (tap.seconds > spanSeconds)
            continue;
        const float lit = i < (int) lights.size() ? lights[(size_t) i] : 0.0f;
        const float flash = flashes[(size_t) i] * flashes[(size_t) i]; // lights at once, settles slowly
        const float light = juce::jmin (1.0f, lit + 0.6f * flash);
        const float loud = tapHeight (tap.gain) / (plot.getHeight() * 0.5f - 6.0f);
        auto* same = std::find_if (heads.begin(), heads.begin() + count,
                                   [&] (const Head& h) { return std::abs (h.seconds - tap.seconds) < 1.0e-4f; });
        if (same != heads.begin() + count)
        {
            same->light = juce::jmax (same->light, light);
            same->loud = juce::jmax (same->loud, loud);
        }
        else
            heads[(size_t) count++] = { tap.seconds, light, loud };
    }

    head (xForSeconds (0.0f), 0.0f, 0.5f, true); // record: the time to each playback head is its repeat's
    for (int i = 0; i < count; ++i)
        head (xForSeconds (heads[(size_t) i].seconds), heads[(size_t) i].light, heads[(size_t) i].loud, false);

    // The tape over the heads: faint, with its edges and oxide streaks running to the right.
    g.setColour (juce::Colour (0xff2a2622).withAlpha (0.55f));
    g.fillRect (tape);
    g.setColour (colours::text.withAlpha (0.09f));
    g.fillRect (tape.withHeight (1.0f));
    g.fillRect (tape.withY (tape.getBottom() - 1.0f).withHeight (1.0f));
    const float pxPerSecond = plot.getWidth() / spanSeconds;
    const float shift = std::fmod (tapeSeconds * pxPerSecond, 97.0f);
    {
        juce::Graphics::ScopedSaveState onTape (g);
        g.reduceClipRegion (tape.getSmallestIntegerContainer());
        for (float x = tape.getX() - 97.0f + shift; x < tape.getRight(); x += 97.0f)
            for (int k = 0; k < 6; ++k)
            {
                // A fixed scatter inside each 97 px stretch, so the streaks read as texture, not a grid.
                const float dx = (float) ((k * 37) % 97), dy = -11.0f + (float) ((k * 9) % 22);
                g.setColour (colours::text.withAlpha (0.035f + 0.01f * (float) (k % 3)));
                g.fillRect (juce::Rectangle<float> (x + dx, centreY + dy, 10.0f + (float) ((k * 7) % 12), 1.0f));
            }
    }

    // Each head's gap shows through the tape: a thin line, lit like the head.
    auto gap = [&] (float x, float light)
    {
        g.setColour (colours::accent.withAlpha (0.12f + 0.6f * light));
        g.fillRect (juce::Rectangle<float> (x - 0.5f, centreY - tapeHalf + 2.0f, 1.0f, tapeHalf * 2.0f - 4.0f));
    };
    for (int i = 0; i < count; ++i)
        gap (xForSeconds (heads[(size_t) i].seconds), heads[(size_t) i].light);

    // The guide roller at the end of the loop.
    for (float x : { rightRoller })
    {
        const auto roller = juce::Rectangle<float> (rollerRadius * 2.0f, rollerRadius * 2.0f).withCentre ({ x, centreY });
        g.setColour (juce::Colour (0xff1a1c20).withAlpha (0.9f));
        g.fillEllipse (roller);
        g.setColour (colours::text.withAlpha (0.14f));
        g.drawEllipse (roller.reduced (0.5f), 1.0f);
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ x, centreY }));
    }
}

void EchoView::paintReadout (juce::Graphics& g)
{
    const auto t = dsp::Engine::delayTimes (params);
    juce::String text = params.sync ? noteNames()[juce::jlimit (0, noteNames().size() - 1, params.note)] + "   " : juce::String();
    text << formatTime (t.leftMs);
    if (std::abs (t.rightMs - t.leftMs) > 0.05f)
        text << "   R " << formatTime (t.rightMs);
    text << "   " << (params.mode == dsp::Mode::pingPong ? "Ping-Pong" : "Stereo");

    const auto row = clear.withHeight (kReadoutRow).reduced (plot.getX() - clear.getX(), 6.0f);
    g.setFont (Fonts::get (12.0f, Fonts::Weight::medium));
    g.setColour (colours::text);
    g.drawText (text, row, juce::Justification::centredLeft, false);
    if (params.sync)
    {
        g.setColour (colours::textDim);
        g.drawText (juce::String (params.bpm, std::abs (params.bpm - std::round (params.bpm)) < 0.05f ? 0 : 1) + " BPM   ·   grid in beats",
                    row, juce::Justification::centredRight, false);
    }
}

//==============================================================================
EchoView::Target EchoView::targetAt (juce::Point<float> p) const
{
    if (! clear.contains (p))
        return Target::none; // under the glass
    const int ch = p.y < centreY ? 0 : 1;
    const int i = firstTap (ch);
    if (i < 0 || std::abs (p.x - xForSeconds (taps[(size_t) i].seconds)) > kGrab)
        return Target::none;
    return ch == 0 ? Target::time : Target::offset;
}

void EchoView::mouseMove (const juce::MouseEvent& e)
{
    const auto t = targetAt (e.position);
    if (t != hover)
    {
        hover = t;
        setMouseCursor (t == Target::none ? juce::MouseCursor::NormalCursor : juce::MouseCursor::LeftRightResizeCursor);
        repaint (clear.getSmallestIntegerContainer());
    }
}

void EchoView::mouseExit (const juce::MouseEvent&)
{
    hover = Target::none;
    repaint (clear.getSmallestIntegerContainer());
}

void EchoView::mouseDown (const juce::MouseEvent& e)
{
    dragging = targetAt (e.position);
    dragStartLeftMs = dsp::Engine::delayTimes (params).leftMs;
    dragStartX = e.position.x;
    if (dragging == Target::time)
        (params.sync ? noteAttachment : timeAttachment).beginGesture();
    if (dragging == Target::offset)
        offsetAttachment.beginGesture();
}

void EchoView::mouseDrag (const juce::MouseEvent& e)
{
    // Fine adjustment with Cmd/Ctrl/Alt, like the knobs.
    const float speed = e.mods.isCommandDown() || e.mods.isAltDown() ? 0.15f : 1.0f;
    const float x = dragStartX + (e.position.x - dragStartX) * speed;
    const float ms = juce::jmax (dsp::Engine::kMinTimeMs, secondsForX (x) * 1000.0f);

    if (dragging == Target::time)
    {
        if (params.sync)
        {
            // The note value nearest the mouse, measured in octaves.
            const float beats = ms / (60000.0f / juce::jlimit (20.0f, 999.0f, params.bpm));
            int best = 0;
            for (int i = 1; i < (int) dsp::kNoteBeats.size(); ++i)
                if (std::abs (std::log2 (dsp::kNoteBeats[(size_t) i] / beats)) < std::abs (std::log2 (dsp::kNoteBeats[(size_t) best] / beats)))
                    best = i;
            noteAttachment.setValueAsPartOfGesture ((float) best);
        }
        else
        {
            timeAttachment.setValueAsPartOfGesture (juce::jlimit (dsp::Engine::kMinTimeMs, dsp::Engine::kMaxTimeMs, ms));
        }
    }
    else if (dragging == Target::offset)
    {
        const float rightMs = params.mode == dsp::Mode::pingPong ? ms - dragStartLeftMs : ms;
        const float limit = 100.0f * dsp::Engine::kMaxOffset;
        offsetAttachment.setValueAsPartOfGesture (juce::jlimit (-limit, limit, (rightMs / dragStartLeftMs - 1.0f) * 100.0f));
    }
}

void EchoView::mouseUp (const juce::MouseEvent&)
{
    if (dragging == Target::time)
        (params.sync ? noteAttachment : timeAttachment).endGesture();
    if (dragging == Target::offset)
        offsetAttachment.endGesture();
    dragging = Target::none;
}
} // namespace tide::echo
