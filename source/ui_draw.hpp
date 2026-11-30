#pragma once
#include <SDL.h>
#include <SDL_ttf.h>
#include <string>
#include <unordered_map>
#include <vector>

enum class FontRole {
    BrandSerif,   // DejaVuSerif-Bold 26pt (luxury brand title)
    HeadingSerif, // DejaVuSerif-Bold 20pt (section & modal headings)
    BodyBold,     // DejaVuSans-Bold 16pt
    Body,         // DejaVuSans 16pt
    SmallBold,    // DejaVuSans-Bold 13pt
    Small,        // DejaVuSans 13pt
    Caption,      // DejaVuSans 11pt
    Mono          // DejaVuSansMono 13pt
};

struct CachedText {
    SDL_Texture* tex = nullptr;
    int w = 0;
    int h = 0;
};

class UIDraw {
public:
    UIDraw();
    ~UIDraw();

    bool init(SDL_Renderer* renderer);
    void shutdown();

    TTF_Font* font(FontRole role) const;

    // Primitive luxury shapes
    void fillGradientV(int x, int y, int w, int h, SDL_Color top, SDL_Color bot);
    void drawShadowCard(int x, int y, int w, int h, int radius, SDL_Color fill, SDL_Color border, bool focused = false);
    void drawRoundedBox(int x, int y, int w, int h, int radius, SDL_Color fill);
    void drawRoundedBorder(int x, int y, int w, int h, int radius, SDL_Color border, int thickness = 1);
    void drawPill(int x, int y, int w, int h, SDL_Color fill, SDL_Color border, bool focused = false);
    void drawGoldEmblem(int cx, int cy, int r);
    void drawDivider(int x, int y, int w, SDL_Color col);

    // Cached UTF-8 text rendering
    void drawText(FontRole role, const std::string& text, int x, int y, SDL_Color color);
    void drawTextCentered(FontRole role, const std::string& text, SDL_Rect box, SDL_Color color);
    void drawTextEllipsis(FontRole role, const std::string& text, int x, int y, int maxW, SDL_Color color);
    int  drawTextWrapped(FontRole role, const std::string& text, int x, int y, int maxW, SDL_Color color);
    int  measureTextWrappedHeight(FontRole role, const std::string& text, int maxW);
    int  measureTextWidth(FontRole role, const std::string& text);

    // Image thumbnail cache (for Switch Album screenshots & attached images)
    SDL_Texture* getImageThumbnail(const std::string& path, int& outW, int& outH);
    void drawImageContain(const std::string& path, SDL_Rect dest, int cornerRadius = 8);

    void clearCachesIfLarge();

private:
    const CachedText& getOrCreateText(FontRole role, const std::string& text, SDL_Color color, int wrapW);

    SDL_Renderer* m_renderer = nullptr;
    TTF_Font* m_fonts[8] = {nullptr};
    std::vector<std::vector<uint8_t>> m_fontBuffers;

    std::unordered_map<std::string, CachedText> m_textCache;
    std::unordered_map<std::string, CachedText> m_imageCache;
};
