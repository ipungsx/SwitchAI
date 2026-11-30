#include "ui_draw.hpp"
#include "theme.hpp"
#include <SDL2_gfxPrimitives.h>
#include <SDL_image.h>
#include <switch.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

UIDraw::UIDraw() = default;

UIDraw::~UIDraw() {
    shutdown();
}

static TTF_Font* openFontFromMemory(const char* romfsPath, int ptSize,
                                    std::vector<std::vector<uint8_t>>& buffers) {
    std::ifstream file(romfsPath, std::ios::binary | std::ios::ate);
    if (file.is_open()) {
        std::streamsize sz = file.tellg();
        if (sz > 0) {
            file.seekg(0, std::ios::beg);
            buffers.emplace_back(static_cast<size_t>(sz));
            auto& buf = buffers.back();
            if (file.read(reinterpret_cast<char*>(buf.data()), sz)) {
                SDL_RWops* rw = SDL_RWFromConstMem(buf.data(), static_cast<int>(buf.size()));
                if (rw) {
                    TTF_Font* f = TTF_OpenFontRW(rw, 1, ptSize);
                    if (f) return f;
                }
            }
        }
    }

    // Fallback to Nintendo Switch built-in shared standard font
    PlFontData fontData;
    if (R_SUCCEEDED(plGetSharedFontByType(&fontData, PlSharedFontType_Standard))) {
        SDL_RWops* rw = SDL_RWFromConstMem(fontData.address, static_cast<int>(fontData.size));
        if (rw) {
            return TTF_OpenFontRW(rw, 1, ptSize);
        }
    }
    return nullptr;
}

bool UIDraw::init(SDL_Renderer* renderer) {
    m_renderer = renderer;
    m_fontBuffers.clear();
    m_fontBuffers.reserve(8);

    m_fonts[static_cast<int>(FontRole::BrandSerif)]   = openFontFromMemory("romfs:/fonts/DejaVuSerif-Bold.ttf", 25, m_fontBuffers);
    m_fonts[static_cast<int>(FontRole::HeadingSerif)] = openFontFromMemory("romfs:/fonts/DejaVuSerif-Bold.ttf", 19, m_fontBuffers);
    m_fonts[static_cast<int>(FontRole::BodyBold)]     = openFontFromMemory("romfs:/fonts/DejaVuSans-Bold.ttf", 16, m_fontBuffers);
    m_fonts[static_cast<int>(FontRole::Body)]         = openFontFromMemory("romfs:/fonts/DejaVuSans.ttf", 15, m_fontBuffers);
    m_fonts[static_cast<int>(FontRole::SmallBold)]    = openFontFromMemory("romfs:/fonts/DejaVuSans-Bold.ttf", 13, m_fontBuffers);
    m_fonts[static_cast<int>(FontRole::Small)]        = openFontFromMemory("romfs:/fonts/DejaVuSans.ttf", 13, m_fontBuffers);
    m_fonts[static_cast<int>(FontRole::Caption)]      = openFontFromMemory("romfs:/fonts/DejaVuSans.ttf", 11, m_fontBuffers);
    m_fonts[static_cast<int>(FontRole::Mono)]         = openFontFromMemory("romfs:/fonts/DejaVuSansMono.ttf", 13, m_fontBuffers);

#ifdef __SWITCH__
    // Unmount RomFS immediately once fonts are cached in RAM so SwitchAI.nro is not locked on SD card
    romfsExit();
#endif

    for (auto* f : m_fonts) {
        if (!f) return false;
    }
    return true;
}

void UIDraw::shutdown() {
    for (auto& [k, v] : m_textCache) {
        if (v.tex) SDL_DestroyTexture(v.tex);
    }
    m_textCache.clear();

    for (auto& [k, v] : m_imageCache) {
        if (v.tex) SDL_DestroyTexture(v.tex);
    }
    m_imageCache.clear();

    for (auto*& f : m_fonts) {
        if (f) {
            TTF_CloseFont(f);
            f = nullptr;
        }
    }
}

TTF_Font* UIDraw::font(FontRole role) const {
    return m_fonts[static_cast<int>(role)];
}

void UIDraw::fillGradientV(int x, int y, int w, int h, SDL_Color top, SDL_Color bot) {
    if (h <= 0 || w <= 0) return;
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    // Draw in 2px bands for ultra-fast smooth gradients
    for (int dy = 0; dy < h; dy += 2) {
        float t = static_cast<float>(dy) / static_cast<float>(std::max(1, h - 1));
        Uint8 r = static_cast<Uint8>(top.r + (bot.r - top.r) * t);
        Uint8 g = static_cast<Uint8>(top.g + (bot.g - top.g) * t);
        Uint8 b = static_cast<Uint8>(top.b + (bot.b - top.b) * t);
        Uint8 a = static_cast<Uint8>(top.a + (bot.a - top.a) * t);
        SDL_SetRenderDrawColor(m_renderer, r, g, b, a);
        SDL_Rect band = {x, y + dy, w, std::min(2, h - dy)};
        SDL_RenderFillRect(m_renderer, &band);
    }
}

void UIDraw::drawRoundedBox(int x, int y, int w, int h, int radius, SDL_Color fill) {
    if (w <= 0 || h <= 0) return;
    int r = std::min({radius, w / 2, h / 2});
    roundedBoxRGBA(m_renderer,
                   static_cast<Sint16>(x), static_cast<Sint16>(y),
                   static_cast<Sint16>(x + w - 1), static_cast<Sint16>(y + h - 1),
                   static_cast<Sint16>(r),
                   fill.r, fill.g, fill.b, fill.a);
}

void UIDraw::drawRoundedBorder(int x, int y, int w, int h, int radius, SDL_Color border, int thickness) {
    if (w <= 0 || h <= 0) return;
    for (int i = 0; i < thickness; ++i) {
        int r = std::min({std::max(0, radius - i), (w - 2 * i) / 2, (h - 2 * i) / 2});
        roundedRectangleRGBA(m_renderer,
                             static_cast<Sint16>(x + i), static_cast<Sint16>(y + i),
                             static_cast<Sint16>(x + w - 1 - i), static_cast<Sint16>(y + h - 1 - i),
                             static_cast<Sint16>(r),
                             border.r, border.g, border.b, border.a);
    }
}

void UIDraw::drawShadowCard(int x, int y, int w, int h, int radius, SDL_Color fill, SDL_Color border, bool focused) {
    // Soft warm layered drop shadow
    drawRoundedBox(x + 2, y + 4, w, h, radius, {52, 34, 22, 18});
    drawRoundedBox(x + 1, y + 2, w, h, radius, {52, 34, 22, 22});
    // Card body
    drawRoundedBox(x, y, w, h, radius, fill);
    // Border or Luxury Gold Focus Ring
    if (focused) {
        drawRoundedBorder(x - 1, y - 1, w + 2, h + 2, radius + 1, Theme::BORDER_GOLD, 2);
    } else if (border.a > 0) {
        drawRoundedBorder(x, y, w, h, radius, border, 1);
    }
}

void UIDraw::drawPill(int x, int y, int w, int h, SDL_Color fill, SDL_Color border, bool focused) {
    int r = h / 2;
    drawRoundedBox(x, y, w, h, r, fill);
    if (focused) {
        drawRoundedBorder(x - 1, y - 1, w + 2, h + 2, r + 1, Theme::ACCENT_CHAMPAGNE, 2);
    } else if (border.a > 0) {
        drawRoundedBorder(x, y, w, h, r, border, 1);
    }
}

void UIDraw::drawGoldEmblem(int cx, int cy, int r) {
    // Outer espresso medallion with champagne gold ring & 4-point neural star
    filledCircleRGBA(m_renderer, cx, cy, r, Theme::SIDEBAR_ACTIVE.r, Theme::SIDEBAR_ACTIVE.g, Theme::SIDEBAR_ACTIVE.b, 255);
    aacircleRGBA(m_renderer, cx, cy, r, Theme::ACCENT_GOLD.r, Theme::ACCENT_GOLD.g, Theme::ACCENT_GOLD.b, 255);
    aacircleRGBA(m_renderer, cx, cy, r - 1, Theme::ACCENT_CHAMPAGNE.r, Theme::ACCENT_CHAMPAGNE.g, Theme::ACCENT_CHAMPAGNE.b, 200);

    // 4-point diamond star
    Sint16 vx[8] = {
        static_cast<Sint16>(cx),
        static_cast<Sint16>(cx + r / 4),
        static_cast<Sint16>(cx + (r * 3) / 4),
        static_cast<Sint16>(cx + r / 4),
        static_cast<Sint16>(cx),
        static_cast<Sint16>(cx - r / 4),
        static_cast<Sint16>(cx - (r * 3) / 4),
        static_cast<Sint16>(cx - r / 4)
    };
    Sint16 vy[8] = {
        static_cast<Sint16>(cy - (r * 3) / 4),
        static_cast<Sint16>(cy - r / 4),
        static_cast<Sint16>(cy),
        static_cast<Sint16>(cy + r / 4),
        static_cast<Sint16>(cy + (r * 3) / 4),
        static_cast<Sint16>(cy + r / 4),
        static_cast<Sint16>(cy),
        static_cast<Sint16>(cy - r / 4)
    };
    filledPolygonRGBA(m_renderer, vx, vy, 8, Theme::ACCENT_CHAMPAGNE.r, Theme::ACCENT_CHAMPAGNE.g, Theme::ACCENT_CHAMPAGNE.b, 255);
    aapolygonRGBA(m_renderer, vx, vy, 8, Theme::TEXT_CREAM.r, Theme::TEXT_CREAM.g, Theme::TEXT_CREAM.b, 220);
}

void UIDraw::drawDivider(int x, int y, int w, SDL_Color col) {
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(m_renderer, col.r, col.g, col.b, col.a);
    SDL_RenderDrawLine(m_renderer, x, y, x + w, y);
}

const CachedText& UIDraw::getOrCreateText(FontRole role, const std::string& text, SDL_Color color, int wrapW) {
    char keyPrefix[64];
    std::snprintf(keyPrefix, sizeof(keyPrefix), "%d|%u,%u,%u,%u|%d|",
                  static_cast<int>(role), color.r, color.g, color.b, color.a, wrapW);
    std::string key = std::string(keyPrefix) + text;

    auto it = m_textCache.find(key);
    if (it != m_textCache.end()) return it->second;

    CachedText entry;
    if (!text.empty()) {
        TTF_Font* f = font(role);
        SDL_Surface* surf = (wrapW > 0)
            ? TTF_RenderUTF8_Blended_Wrapped(f, text.c_str(), color, static_cast<Uint32>(wrapW))
            : TTF_RenderUTF8_Blended(f, text.c_str(), color);
        if (surf) {
            entry.tex = SDL_CreateTextureFromSurface(m_renderer, surf);
            entry.w = surf->w;
            entry.h = surf->h;
            SDL_FreeSurface(surf);
        }
    }
    auto [inserted, _] = m_textCache.emplace(std::move(key), entry);
    return inserted->second;
}

void UIDraw::drawText(FontRole role, const std::string& text, int x, int y, SDL_Color color) {
    if (text.empty()) return;
    const auto& ct = getOrCreateText(role, text, color, 0);
    if (!ct.tex) return;
    SDL_Rect dst = {x, y, ct.w, ct.h};
    SDL_RenderCopy(m_renderer, ct.tex, nullptr, &dst);
}

void UIDraw::drawTextCentered(FontRole role, const std::string& text, SDL_Rect box, SDL_Color color) {
    if (text.empty()) return;
    const auto& ct = getOrCreateText(role, text, color, 0);
    if (!ct.tex) return;
    SDL_Rect dst = {
        box.x + (box.w - ct.w) / 2,
        box.y + (box.h - ct.h) / 2,
        ct.w, ct.h
    };
    SDL_RenderCopy(m_renderer, ct.tex, nullptr, &dst);
}

int UIDraw::measureTextWidth(FontRole role, const std::string& text) {
    if (text.empty()) return 0;
    int w = 0, h = 0;
    TTF_SizeUTF8(font(role), text.c_str(), &w, &h);
    return w;
}

void UIDraw::drawTextEllipsis(FontRole role, const std::string& text, int x, int y, int maxW, SDL_Color color) {
    if (text.empty() || maxW <= 12) return;
    if (measureTextWidth(role, text) <= maxW) {
        drawText(role, text, x, y, color);
        return;
    }
    std::string trimmed = text;
    while (trimmed.size() > 3) {
        // Trim safely on UTF-8 boundaries
        do { trimmed.pop_back(); } while (!trimmed.empty() && (trimmed.back() & 0xC0) == 0x80);
        if (measureTextWidth(role, trimmed + "...") <= maxW) {
            drawText(role, trimmed + "...", x, y, color);
            return;
        }
    }
    drawText(role, "...", x, y, color);
}

int UIDraw::drawTextWrapped(FontRole role, const std::string& text, int x, int y, int maxW, SDL_Color color) {
    if (text.empty() || maxW <= 16) return 0;
    const auto& ct = getOrCreateText(role, text, color, maxW);
    if (!ct.tex) return 0;
    SDL_Rect dst = {x, y, ct.w, ct.h};
    SDL_RenderCopy(m_renderer, ct.tex, nullptr, &dst);
    return ct.h;
}

int UIDraw::measureTextWrappedHeight(FontRole role, const std::string& text, int maxW) {
    if (text.empty() || maxW <= 16) return 0;
    const auto& ct = getOrCreateText(role, text, Theme::TEXT_DARK, maxW);
    return ct.h;
}

SDL_Texture* UIDraw::getImageThumbnail(const std::string& path, int& outW, int& outH) {
    auto it = m_imageCache.find(path);
    if (it != m_imageCache.end()) {
        outW = it->second.w;
        outH = it->second.h;
        return it->second.tex;
    }

    CachedText entry;
    SDL_Surface* surf = IMG_Load(path.c_str());
    if (surf) {
        entry.tex = SDL_CreateTextureFromSurface(m_renderer, surf);
        entry.w = surf->w;
        entry.h = surf->h;
        SDL_FreeSurface(surf);
    }
    if (m_imageCache.size() > 24) {
        for (auto& [k, v] : m_imageCache) {
            if (v.tex) SDL_DestroyTexture(v.tex);
        }
        m_imageCache.clear();
    }
    auto [ins, _] = m_imageCache.emplace(path, entry);
    outW = ins->second.w;
    outH = ins->second.h;
    return ins->second.tex;
}

void UIDraw::drawImageContain(const std::string& path, SDL_Rect dest, int cornerRadius) {
    drawRoundedBox(dest.x, dest.y, dest.w, dest.h, cornerRadius, Theme::SURFACE_LATTE);
    int iw = 0, ih = 0;
    SDL_Texture* tex = getImageThumbnail(path, iw, ih);
    if (tex && iw > 0 && ih > 0) {
        float scale = std::min(static_cast<float>(dest.w - 8) / iw,
                               static_cast<float>(dest.h - 8) / ih);
        int dw = static_cast<int>(iw * scale);
        int dh = static_cast<int>(ih * scale);
        SDL_Rect dst = {dest.x + (dest.w - dw) / 2, dest.y + (dest.h - dh) / 2, dw, dh};
        SDL_RenderCopy(m_renderer, tex, nullptr, &dst);
    } else {
        drawTextCentered(FontRole::Small, "Preview unavailable", dest, Theme::TEXT_MUTED);
    }
    drawRoundedBorder(dest.x, dest.y, dest.w, dest.h, cornerRadius, Theme::BORDER_WARM, 1);
}

void UIDraw::clearCachesIfLarge() {
    if (m_textCache.size() > 380) {
        for (auto& [k, v] : m_textCache) {
            if (v.tex) SDL_DestroyTexture(v.tex);
        }
        m_textCache.clear();
    }
}
