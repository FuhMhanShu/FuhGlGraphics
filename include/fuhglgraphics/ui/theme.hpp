#pragma once

/// @file theme.hpp
/// @brief G41 2D UI layer: Theme — the color/metric table every widget reads per state
/// (normal / hovered / pressed / disabled / focused). Pure data — no GL.

#include <fuhgl/math.hpp>

namespace fuhglgraphics::ui {

/// @brief Colors + metrics of the default dark theme; copy and adjust per app.
struct Theme {
    fuhgl::math::Vec4 windowBg{0.11f, 0.12f, 0.14f, 0.96f};
    fuhgl::math::Vec4 panelBg{0.16f, 0.17f, 0.20f, 0.98f};
    fuhgl::math::Vec4 controlBg{0.23f, 0.24f, 0.28f, 1.f};
    fuhgl::math::Vec4 controlHover{0.30f, 0.32f, 0.37f, 1.f};
    fuhgl::math::Vec4 controlPressed{0.18f, 0.20f, 0.26f, 1.f};
    fuhgl::math::Vec4 controlDisabled{0.18f, 0.18f, 0.20f, 0.6f};
    fuhgl::math::Vec4 accent{0.25f, 0.55f, 0.95f, 1.f};      ///< selection, slider fill, focus ring
    fuhgl::math::Vec4 text{0.92f, 0.93f, 0.95f, 1.f};
    fuhgl::math::Vec4 textDisabled{0.55f, 0.56f, 0.58f, 1.f};
    fuhgl::math::Vec4 border{0.05f, 0.06f, 0.08f, 1.f};
    fuhgl::math::Vec4 selection{0.25f, 0.45f, 0.80f, 0.85f}; ///< list selection / text selection
    fuhgl::math::Vec4 checkMark{1.f, 1.f, 1.f, 1.f};
    fuhgl::math::Vec4 error{0.90f, 0.30f, 0.25f, 1.f};       ///< invalid LineEdit input
    fuhgl::math::Vec4 itemHover{1.f, 1.f, 1.f, 0.06f};       ///< list/combo row under the cursor
    fuhgl::math::Vec4 placeholder{0.55f, 0.56f, 0.60f, 1.f}; ///< LineEdit placeholder text
    fuhgl::math::Vec4 scrollbar{1.f, 1.f, 1.f, 0.22f};       ///< scrollbar thumb
    fuhgl::math::Vec4 tooltipBg{0.05f, 0.05f, 0.07f, 0.94f};
    fuhgl::math::Vec4 tooltipText{0.95f, 0.95f, 0.97f, 1.f};
    fuhgl::math::Vec4 titleBarBg{0.f, 0.f, 0.f, 0.18f};      ///< Panel title bar tint (w == 0: none)

    float fontScale = 1.5f;   ///< default glyph scale (8 px * 1.5 = 12 px line height)
    float padding = 8.f;      ///< container inner padding
    float spacing = 6.f;      ///< between children in box layouts
    float cornerRadius = 4.f; ///< rounded rect radius of panels/controls
    float borderWidth = 1.f;
    float titleBarHeight = 18.f; ///< Panel title bar
    float scrollbarWidth = 6.f;  ///< ListBox / ScrollArea scrollbar
    float tooltipDelay = 0.6f;   ///< seconds of hover before a tooltip shows
};

/// @brief The default dark theme.
inline Theme defaultTheme() { return Theme{}; }

/// @brief A light theme (dark text on light controls), same metrics as the default.
inline Theme lightTheme() {
    Theme t;
    t.windowBg = {0.93f, 0.93f, 0.95f, 0.97f};
    t.panelBg = {0.96f, 0.96f, 0.97f, 0.98f};
    t.controlBg = {0.86f, 0.87f, 0.90f, 1.f};
    t.controlHover = {0.80f, 0.82f, 0.87f, 1.f};
    t.controlPressed = {0.72f, 0.75f, 0.82f, 1.f};
    t.controlDisabled = {0.88f, 0.88f, 0.89f, 0.7f};
    t.accent = {0.15f, 0.45f, 0.90f, 1.f};
    t.text = {0.10f, 0.11f, 0.13f, 1.f};
    t.textDisabled = {0.55f, 0.56f, 0.58f, 1.f};
    t.border = {0.62f, 0.64f, 0.68f, 1.f};
    t.selection = {0.35f, 0.58f, 0.95f, 0.55f};
    t.checkMark = {0.10f, 0.11f, 0.13f, 1.f};
    t.itemHover = {0.f, 0.f, 0.f, 0.06f};
    t.placeholder = {0.50f, 0.52f, 0.56f, 1.f};
    t.scrollbar = {0.f, 0.f, 0.f, 0.25f};
    t.tooltipBg = {0.20f, 0.21f, 0.24f, 0.95f};
    t.titleBarBg = {0.f, 0.f, 0.f, 0.06f};
    return t;
}

} // namespace fuhglgraphics::ui
