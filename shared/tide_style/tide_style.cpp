// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef TIDE_STYLE_H_INCLUDED
 /* When you add this cpp file to your project, you mustn't include it in a file where you've
    already included any other headers - just put it inside a file on its own, possibly with your config
    flags preceding it, but don't include anything else. That also includes avoiding any automatic prefix
    header files that the compiler may be using.
 */
 #error "Incorrect use of JUCE cpp file"
#endif

#include "tide_style.h"

#include "style/TideFonts.cpp"
#include "style/TideGlass.cpp"
#include "style/TideLookAndFeel.cpp"
#include "style/TideControls.cpp"
#include "style/TideMeter.cpp"
