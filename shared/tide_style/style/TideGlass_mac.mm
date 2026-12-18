// SPDX-License-Identifier: GPL-3.0-or-later

namespace tide::glass::detail
{
bool systemReducesTransparency()
{
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency];
}
} // namespace tide::glass::detail
