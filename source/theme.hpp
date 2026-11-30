#pragma once
#include <SDL.h>

namespace Theme {

// -----------------------------------------------------------------------------
// SwitchAI Palette: "Espresso & Alabaster" (Warm Brown & Cream)
// -----------------------------------------------------------------------------

// Screen dimensions (native Nintendo Switch 720p canvas)
constexpr int SCREEN_W = 1280;
constexpr int SCREEN_H = 720;
constexpr int SIDEBAR_W = 286;
constexpr int HEADER_H  = 64;
constexpr int FOOTER_HINT_H = 28;
constexpr int COMPOSER_H = 104;

// Warm Cream / Alabaster Canvas (Main Workspace)
constexpr SDL_Color BG_CREAM_TOP    = {248, 243, 234, 255}; // #F8F3EA Warm Ivory
constexpr SDL_Color BG_CREAM_BOT    = {238, 229, 214, 255}; // #EEE5D6 Soft Champagne Linen
constexpr SDL_Color SURFACE_IVORY   = {255, 253, 249, 255}; // #FFFDF9 Pure Alabaster Card
constexpr SDL_Color SURFACE_LATTE   = {242, 232, 217, 255}; // #F2E8D9 Warm Latte Tint
constexpr SDL_Color SURFACE_SAND    = {232, 219, 200, 255}; // #E8DBC8 Sand Hover / Pill
constexpr SDL_Color SURFACE_CODE    = {46,  33,  25,  255}; // #2E2119 Dark Cocoa Code Block

// Espresso Velvet Sidebar (Left Panel)
constexpr SDL_Color SIDEBAR_TOP     = {43,  29,  21,  255}; // #2B1D15 Deep Roasted Espresso
constexpr SDL_Color SIDEBAR_BOT     = {30,  20,  14,  255}; // #1E140E Velvet Dark Mocha
constexpr SDL_Color SIDEBAR_ITEM    = {56,  39,  29,  255}; // #38271D Mocha Card
constexpr SDL_Color SIDEBAR_ACTIVE  = {76,  53,  38,  255}; // #4C3526 Warm Roast Active
constexpr SDL_Color SIDEBAR_BORDER  = {94,  68,  49,  255}; // #5E4431 Subtle Bronze Hairline

// Luxury Caramel & Burnished Gold Accents
constexpr SDL_Color ACCENT_GOLD     = {194, 149, 92,  255}; // #C2955C Burnished Gold
constexpr SDL_Color ACCENT_CHAMPAGNE= {220, 184, 132, 255}; // #DCB884 Champagne Highlight
constexpr SDL_Color ACCENT_CARAMEL  = {118, 79,  52,  255}; // #764F34 Rich Caramel User Bubble
constexpr SDL_Color ACCENT_MOCHA    = {92,  60,  39,  255}; // #5C3C27 Deep Mocha Pressed
constexpr SDL_Color ACCENT_BRONZE   = {166, 124, 78,  255}; // #A67C4E Antique Bronze

// Borders & Shadows
constexpr SDL_Color BORDER_WARM     = {221, 206, 185, 255}; // #DDCEB9 Crisp Warm Border
constexpr SDL_Color BORDER_GOLD     = {201, 158, 102, 255}; // #C99E66 Gold Focus Ring
constexpr SDL_Color SHADOW_SOFT     = {54,  36,  24,  26};  // Warm Espresso Drop Shadow
constexpr SDL_Color BACKDROP_DIM    = {22,  14,  10,  175}; // Modal Dimmed Overlay

// Typography Colors
constexpr SDL_Color TEXT_DARK       = {42,  28,  20,  255}; // #2A1C14 Deep Espresso Ink
constexpr SDL_Color TEXT_MEDIUM     = {104, 80,  64,  255}; // #685040 Roasted Umber
constexpr SDL_Color TEXT_MUTED      = {150, 126, 107, 255}; // #967E6B Warm Taupe
constexpr SDL_Color TEXT_CREAM      = {250, 245, 237, 255}; // #FAF5ED Cream on Dark
constexpr SDL_Color TEXT_CREAM_DIM  = {196, 179, 160, 255}; // #C4B3A0 Muted Cream on Dark

// Semantic Status Colors (Harmonized with Brown & Cream)
constexpr SDL_Color STATUS_ONLINE   = {96,  136, 86,  255}; // #608856 Sage Olive
constexpr SDL_Color STATUS_WARN     = {196, 138, 62,  255}; // #C48A3E Warm Amber
constexpr SDL_Color STATUS_ERROR    = {181, 78,  62,  255}; // #B54E3E Terracotta Red
constexpr SDL_Color STATUS_TOOL     = {148, 102, 58,  255}; // #94663A Tool Bronze

} // namespace Theme
