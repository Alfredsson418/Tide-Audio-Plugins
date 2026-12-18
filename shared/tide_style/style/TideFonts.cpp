// SPDX-License-Identifier: GPL-3.0-or-later

namespace tide
{
namespace
{
    // Typeface::findSystemTypeface() exists in JUCE 8. Detect it at compile time so the
    // module still builds against older JUCE versions.
    template <typename T>
    auto findSystemTypefaceIfAvailable (int) -> decltype (T::findSystemTypeface())
    {
        return T::findSystemTypeface();
    }

    template <typename T>
    juce::Typeface::Ptr findSystemTypefaceIfAvailable (long)
    {
        return {};
    }

    struct FontSource
    {
        juce::String family;           // installed family with real weights, or empty
        juce::Typeface::Ptr systemFace; // system UI typeface, when no family is installed

        FontSource()
        {
            const auto installed = juce::Font::findAllTypefaceNames();
            for (auto name : { "SF Pro Text", "SF Pro", "SF Pro Display" })
                if (installed.contains (name))
                {
                    family = name;
                    return;
                }

            systemFace = findSystemTypefaceIfAvailable<juce::Typeface> (0);
            if (systemFace == nullptr)
                family = "Helvetica Neue";
        }
    };

    const FontSource& source()
    {
        static const FontSource s;
        return s;
    }

    const char* styleName (Fonts::Weight w)
    {
        switch (w)
        {
            case Fonts::Weight::medium:   return "Medium";
            case Fonts::Weight::semibold: return "Semibold";
            case Fonts::Weight::regular:  break;
        }
        return "Regular";
    }
} // namespace

juce::Font Fonts::get (float height, Weight weight)
{
    const auto& s = source();

    if (s.family.isNotEmpty())
    {
        juce::Font f { juce::FontOptions (s.family, styleName (weight), height) };
        // Helvetica Neue names its heavier face "Bold" rather than "Semibold".
        if (weight == Weight::semibold && f.getTypefaceStyle() != "Semibold")
            f = juce::Font (juce::FontOptions (s.family, "Bold", height));
        return f;
    }

    juce::Font f { juce::FontOptions (s.systemFace).withHeight (height) };
    if (weight == Weight::semibold)
        f.setBold (true);
    return f;
}
} // namespace tide
