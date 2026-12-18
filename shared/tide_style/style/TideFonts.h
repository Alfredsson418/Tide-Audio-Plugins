// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace tide
{
/** The suite's type. SF Pro is used when it is installed (Apple's developer download);
    otherwise the macOS system UI font, which is San Francisco itself. Fonts are never
    bundled: Apple's licence does not allow redistributing SF Pro. */
struct Fonts
{
    enum class Weight { regular, medium, semibold };

    static juce::Font get (float height, Weight weight = Weight::regular);

    /** Small-caps style labels (panel titles, section headers). */
    static juce::Font caption (float height = 10.5f) { return get (height, Weight::semibold).withExtraKerningFactor (0.08f); }
};
} // namespace tide
