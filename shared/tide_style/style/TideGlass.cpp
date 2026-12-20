// SPDX-License-Identifier: GPL-3.0-or-later

namespace tide::glass
{
#if JUCE_MAC
namespace detail
{
    bool systemReducesTransparency(); // TideGlass_mac.mm
}
#endif

namespace
{
    /** One box-blur pass along a line of `count` pixels, `step` bytes apart, clamped at the ends. */
    void boxBlurLine (juce::uint8* line, int count, int step, int channels, int radius, int* sums, juce::uint8* copy)
    {
        for (int i = 0; i < count; ++i)
            for (int c = 0; c < channels; ++c)
                copy[i * channels + c] = line[i * step + c];

        const int window = radius * 2 + 1;
        for (int c = 0; c < channels; ++c)
        {
            int sum = 0;
            for (int k = -radius; k <= radius; ++k)
                sum += copy[juce::jlimit (0, count - 1, k) * channels + c];
            sums[c] = sum;
        }

        for (int i = 0; i < count; ++i)
        {
            for (int c = 0; c < channels; ++c)
            {
                line[i * step + c] = (juce::uint8) (sums[c] / window);
                const int add = juce::jmin (count - 1, i + radius + 1);
                const int remove = juce::jmax (0, i - radius);
                sums[c] += copy[add * channels + c] - copy[remove * channels + c];
            }
        }
    }

    juce::Path roundedPath (juce::Rectangle<float> r, float radius)
    {
        juce::Path p;
        p.addRoundedRectangle (r, juce::jmin (radius, r.getHeight() * 0.5f, r.getWidth() * 0.5f));
        return p;
    }
} // namespace

void blur (juce::Image& image, int radius)
{
    if (! image.isValid() || radius <= 0)
        return;

    juce::Image::BitmapData data (image, juce::Image::BitmapData::readWrite);
    const int channels = data.pixelStride; // ARGB: 4, RGB: 3 (premultiplied, so blurring all channels is correct)
    const int w = data.width, h = data.height;
    std::vector<juce::uint8> copy ((size_t) (juce::jmax (w, h) * channels));
    int sums[4] = {};

    for (int pass = 0; pass < 3; ++pass)
    {
        for (int y = 0; y < h; ++y)
            boxBlurLine (data.getLinePointer (y), w, data.pixelStride, channels, radius, sums, copy.data());
        for (int x = 0; x < w; ++x)
            boxBlurLine (data.getPixelPointer (x, 0), h, data.lineStride, channels, radius, sums, copy.data());
    }
}

//==============================================================================
void Backdrop::capture (juce::Component& sourceComponent)
{
    source = &sourceComponent;
    if (kLiteBuild || sourceComponent.getWidth() <= 0 || sourceComponent.getHeight() <= 0)
        return; // a lite build draws no glass: skip the snapshot and the blur

    // A software image: the blur needs direct pixel access, and the image is tiny.
    const auto snapshot = sourceComponent.createComponentSnapshot (sourceComponent.getLocalBounds(), true, downscale);
    base = juce::SoftwareImageType().convert (snapshot.convertedToFormat (juce::Image::ARGB));
    blur (base, blurRadius);
    image = base.createCopy();
}

void Backdrop::relight (const std::function<void (juce::Graphics&)>& paintLights)
{
    if (! base.isValid() || source == nullptr || source->getWidth() <= 0)
        return;

    if (image.getBounds() != base.getBounds() || image == base)
        image = base.createCopy();

    // Copying the capture back is cheap: at the default downscale it is a sixteenth of the window.
    juce::Image::BitmapData from (base, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData to (image, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < from.height; ++y)
        std::memcpy (to.getLinePointer (y), from.getLinePointer (y), (size_t) (from.width * from.pixelStride));

    juce::Graphics g (image);
    g.addTransform (juce::AffineTransform::scale ((float) image.getWidth() / (float) source->getWidth(),
                                                  (float) image.getHeight() / (float) source->getHeight()));
    paintLights (g);
}

void Backdrop::draw (juce::Graphics& g, const juce::Component& surface, juce::Rectangle<float> area, float magnify) const
{
    if (! isValid())
        return;

    // Where the area lies on the backdrop source, then in captured pixels.
    const auto onSource = source->getLocalArea (&surface, area);
    const float sx = (float) image.getWidth() / (float) source->getWidth();
    const float sy = (float) image.getHeight() / (float) source->getHeight();
    auto sample = juce::Rectangle<float> (onSource.getX() * sx, onSource.getY() * sy, onSource.getWidth() * sx, onSource.getHeight() * sy);
    sample = sample.withSizeKeepingCentre (sample.getWidth() / magnify, sample.getHeight() / magnify);

    const auto transform = juce::AffineTransform::translation (-sample.getX(), -sample.getY())
                               .scaled (area.getWidth() / sample.getWidth(), area.getHeight() / sample.getHeight())
                               .translated (area.getX(), area.getY());

    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (area.toNearestIntEdges());
    g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality); // bilinear: the image is already blurred
    g.drawImageTransformed (image, transform);
}

//==============================================================================
namespace
{
    std::optional<bool> reducedTransparencyOverride;
}

void overrideReducedTransparency (std::optional<bool> value) { reducedTransparencyOverride = value; }

bool prefersReducedTransparency()
{
    if constexpr (kLiteBuild)
        return true; // solid panels, and the editors skip their lights

    if (reducedTransparencyOverride.has_value())
        return *reducedTransparencyOverride;

   #if JUCE_MAC
    static bool cached = false;
    static double checkedAt = -10.0;
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (now - checkedAt > 1.0)
    {
        checkedAt = now;
        cached = detail::systemReducesTransparency();
    }
    return cached;
   #else
    return false;
   #endif
}

void paintSurfaceLighting (juce::Graphics& g, juce::Rectangle<float> area, const SurfaceStyle& style)
{
    const auto path = roundedPath (area, style.cornerRadius);

    // Tint and frost in one fill: darken for legibility, plus a whisper of white so it reads as a material.
    g.setColour (juce::Colour (0xff14151a).withAlpha (style.tint).overlaidWith (juce::Colours::white.withAlpha (style.frost)));
    g.fillPath (path);

    // Sheen across the top third, as if lit from above.
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.10f), 0.0f, area.getY(),
                                             juce::Colours::white.withAlpha (0.0f), 0.0f, area.getY() + area.getHeight() * 0.38f, false));
    g.fillPath (path);

    // Lit rim: bright where the light (top left) hits, fading round the sides, a weaker
    // counter-reflection bottom right. A second, inner hairline gives the edge thickness.
    juce::ColourGradient rim (juce::Colours::white.withAlpha (0.62f), area.getX(), area.getY(),
                              juce::Colours::white.withAlpha (0.28f), area.getRight(), area.getBottom(), false);
    rim.addColour (0.3, juce::Colours::white.withAlpha (0.10f));
    rim.addColour (0.7, juce::Colours::white.withAlpha (0.05f));
    g.setGradientFill (rim);
    g.strokePath (roundedPath (area.reduced (0.5f), style.cornerRadius - 0.5f), juce::PathStrokeType (1.0f));

    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.12f), 0.0f, area.getY(),
                                             juce::Colours::black.withAlpha (0.25f), 0.0f, area.getBottom(), false));
    g.strokePath (roundedPath (area.reduced (1.5f), style.cornerRadius - 1.5f), juce::PathStrokeType (1.0f));
}

void paintSurface (juce::Graphics& g, const juce::Component& surface, juce::Rectangle<float> area,
                   const Backdrop* backdrop, const SurfaceStyle& style)
{
    const auto path = roundedPath (area, style.cornerRadius);

    if (backdrop == nullptr || ! backdrop->isValid() || prefersReducedTransparency())
    {
        // Solid fallback: the classic Tide panel.
        g.setGradientFill (juce::ColourGradient (colours::panelTop, 0.0f, area.getY(), colours::panelBottom, 0.0f, area.getBottom(), false));
        g.fillPath (path);
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.strokePath (roundedPath (area.reduced (0.5f), style.cornerRadius), juce::PathStrokeType (1.0f));
        return;
    }

    if (style.shadow > 0.0f)
        juce::DropShadow (juce::Colours::black.withAlpha (style.shadow), 22, { 0, 8 }).drawForPath (g, path);

    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (path);
        backdrop->draw (g, surface, area, style.magnify);
    }
    paintSurfaceLighting (g, area, style);
}

void paintBead (juce::Graphics& g, juce::Rectangle<float> c, bool hot, float alpha)
{
    const float d = c.getWidth();

    // Contact shadow.
    g.setColour (juce::Colours::black.withAlpha (0.40f * alpha));
    g.fillEllipse (c.translated (0.0f, d * 0.05f).expanded (d * 0.03f));

    // Body: smoked glass, lighter toward the light source.
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff5a5d66).withAlpha ((hot ? 0.80f : 0.68f) * alpha), c.getX() + d * 0.3f, c.getY() + d * 0.2f,
                                             juce::Colour (0xff17181c).withAlpha (0.85f * alpha), c.getRight(), c.getBottom(), true));
    g.fillEllipse (c);

    // Specular highlight: a soft crescent across the top.
    const auto spec = c.reduced (d * 0.16f, d * 0.08f).withHeight (d * 0.42f);
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.32f * alpha), 0.0f, spec.getY(),
                                             juce::Colours::white.withAlpha (0.0f), 0.0f, spec.getBottom(), false));
    g.fillEllipse (spec);

    // Rim, lit from the top left.
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.65f * alpha), c.getX(), c.getY(),
                                             juce::Colours::white.withAlpha (0.08f * alpha), c.getRight(), c.getBottom(), false));
    g.drawEllipse (c.reduced (0.5f), 1.0f);
}

void paintCapsule (juce::Graphics& g, juce::Rectangle<float> r, float radius, bool raised, bool hot)
{
    const auto path = roundedPath (r, radius);
    if (raised)
    {
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillPath (roundedPath (r.translated (0.0f, 1.0f), radius));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff60636c).withAlpha (hot ? 0.75f : 0.62f), 0.0f, r.getY(),
                                                 juce::Colour (0xff2a2c31).withAlpha (0.75f), 0.0f, r.getBottom(), false));
        g.fillPath (path);
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.55f), r.getX(), r.getY(),
                                                 juce::Colours::white.withAlpha (0.10f), r.getRight(), r.getBottom(), false));
        g.strokePath (roundedPath (r.reduced (0.5f), radius - 0.5f), juce::PathStrokeType (1.0f));
    }
    else
    {
        g.setColour (juce::Colours::black.withAlpha (0.38f));
        g.fillPath (path);
        // Inner shadow at the top, a lip of light at the bottom: a groove cut into the glass.
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.35f), 0.0f, r.getY(),
                                                 juce::Colours::white.withAlpha (0.10f), 0.0f, r.getBottom(), false));
        g.strokePath (roundedPath (r.reduced (0.5f), radius - 0.5f), juce::PathStrokeType (1.0f));
    }
}
} // namespace tide::glass
