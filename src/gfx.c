#include "gfx.h"

#include "util.h"

#include <SDL.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

#define GLYPH_SLOTS 2048

typedef struct {
    // size << 21 | codepoint, 0 for an empty slot.
    uint32_t key;
    SDL_Texture *texture;
    int w, h;
    int x_offset, y_offset;
    float advance;
} GLYPH;

static SDL_Window *m_Window = NULL;
static SDL_Renderer *m_Renderer = NULL;
static int m_Width = 640;
static int m_Height = 480;

static char *m_FontData = NULL;
static stbtt_fontinfo m_Font;
static int m_Ascent, m_Descent, m_LineGap;
static GLYPH m_Glyphs[GLYPH_SLOTS];

bool Gfx_Init(const char *const font_path, const bool windowed)
{
    size_t size;
    if (!read_file(font_path, &m_FontData, &size)
        || !stbtt_InitFont(
            &m_Font, (unsigned char *)m_FontData,
            stbtt_GetFontOffsetForIndex((unsigned char *)m_FontData, 0))) {
        log_error("cannot read the font %s", font_path);
        return false;
    }
    stbtt_GetFontVMetrics(&m_Font, &m_Ascent, &m_Descent, &m_LineGap);

    const Uint32 flags = windowed ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP;
    m_Window = SDL_CreateWindow(
        "Tombs Nexus", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 640,
        480, flags);
    if (m_Window == NULL) {
        log_error("SDL_CreateWindow: %s", SDL_GetError());
        return false;
    }
    m_Renderer = SDL_CreateRenderer(
        m_Window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (m_Renderer == NULL) {
        log_info("no accelerated renderer (%s); drawing in software", SDL_GetError());
        m_Renderer = SDL_CreateRenderer(m_Window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (m_Renderer == NULL) {
        log_error("SDL_CreateRenderer: %s", SDL_GetError());
        return false;
    }
    SDL_GetRendererOutputSize(m_Renderer, &m_Width, &m_Height);
    SDL_SetRenderDrawBlendMode(m_Renderer, SDL_BLENDMODE_BLEND);
    SDL_ShowCursor(SDL_DISABLE);
    log_info("screen %dx%d", m_Width, m_Height);
    return true;
}

void Gfx_Shutdown(void)
{
    for (int i = 0; i < GLYPH_SLOTS; i++) {
        if (m_Glyphs[i].texture != NULL) {
            SDL_DestroyTexture(m_Glyphs[i].texture);
        }
    }
    memset(m_Glyphs, 0, sizeof(m_Glyphs));
    if (m_Renderer != NULL) {
        SDL_DestroyRenderer(m_Renderer);
    }
    if (m_Window != NULL) {
        SDL_DestroyWindow(m_Window);
    }
    m_Renderer = NULL;
    m_Window = NULL;
    free(m_FontData);
    m_FontData = NULL;
}

int Gfx_Width(void)
{
    return m_Width;
}

int Gfx_Height(void)
{
    return m_Height;
}

int Gfx_Px(const int px_at_480)
{
    return (px_at_480 * m_Height + 240) / 480;
}

void Gfx_Clear(const COLOR color)
{
    SDL_SetRenderDrawColor(m_Renderer, color.r, color.g, color.b, 255);
    SDL_RenderClear(m_Renderer);
}

void Gfx_Present(void)
{
    SDL_RenderPresent(m_Renderer);
}

void Gfx_FillRect(
    const int x, const int y, const int w, const int h, const COLOR color)
{
    SDL_SetRenderDrawColor(m_Renderer, color.r, color.g, color.b, color.a);
    const SDL_Rect rect = { x, y, w, h };
    SDL_RenderFillRect(m_Renderer, &rect);
}

void Gfx_OutlineRect(
    const int x, const int y, const int w, const int h, const int thickness,
    const COLOR color)
{
    Gfx_FillRect(x, y, w, thickness, color);
    Gfx_FillRect(x, y + h - thickness, w, thickness, color);
    Gfx_FillRect(x, y + thickness, thickness, h - 2 * thickness, color);
    Gfx_FillRect(x + w - thickness, y + thickness, thickness, h - 2 * thickness, color);
}

// Decodes one UTF-8 character, answering U+FFFD for broken ones.
static uint32_t next_codepoint(const char **const text)
{
    const unsigned char *s = (const unsigned char *)*text;
    uint32_t cp;
    int extra;
    if (s[0] < 0x80) {
        cp = s[0];
        extra = 0;
    } else if ((s[0] & 0xE0) == 0xC0) {
        cp = s[0] & 0x1F;
        extra = 1;
    } else if ((s[0] & 0xF0) == 0xE0) {
        cp = s[0] & 0x0F;
        extra = 2;
    } else if ((s[0] & 0xF8) == 0xF0) {
        cp = s[0] & 0x07;
        extra = 3;
    } else {
        *text += 1;
        return 0xFFFD;
    }
    for (int i = 1; i <= extra; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            *text += i;
            return 0xFFFD;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *text += extra + 1;
    return cp;
}

static float scale_for(const int size)
{
    return stbtt_ScaleForPixelHeight(&m_Font, (float)size);
}

static GLYPH *glyph(const int size, const uint32_t codepoint)
{
    const uint32_t key = ((uint32_t)size << 21) | (codepoint & 0x1FFFFF);
    uint32_t slot = (key * 2654435761u) % GLYPH_SLOTS;
    for (int probe = 0; probe < GLYPH_SLOTS; probe++) {
        GLYPH *const g = &m_Glyphs[slot];
        if (g->key == key) {
            return g;
        }
        if (g->key == 0) {
            break;
        }
        slot = (slot + 1) % GLYPH_SLOTS;
    }
    GLYPH *g = &m_Glyphs[slot];
    if (g->key != 0) {
        // Full: drop the slot's glyph, which a later frame makes again.
        if (g->texture != NULL) {
            SDL_DestroyTexture(g->texture);
        }
        memset(g, 0, sizeof(*g));
    }

    const float scale = scale_for(size);
    int advance, lsb;
    stbtt_GetCodepointHMetrics(&m_Font, (int)codepoint, &advance, &lsb);
    g->key = key;
    g->advance = advance * scale;

    unsigned char *const bitmap = stbtt_GetCodepointBitmap(
        &m_Font, 0, scale, (int)codepoint, &g->w, &g->h, &g->x_offset,
        &g->y_offset);
    if (bitmap != NULL && g->w > 0 && g->h > 0) {
        SDL_Surface *const surface = SDL_CreateRGBSurfaceWithFormat(
            0, g->w, g->h, 32, SDL_PIXELFORMAT_ARGB8888);
        if (surface != NULL) {
            for (int y = 0; y < g->h; y++) {
                uint32_t *const row =
                    (uint32_t *)((uint8_t *)surface->pixels + y * surface->pitch);
                for (int x = 0; x < g->w; x++) {
                    row[x] = ((uint32_t)bitmap[y * g->w + x] << 24) | 0xFFFFFF;
                }
            }
            g->texture = SDL_CreateTextureFromSurface(m_Renderer, surface);
            SDL_SetTextureBlendMode(g->texture, SDL_BLENDMODE_BLEND);
            SDL_FreeSurface(surface);
        }
    }
    stbtt_FreeBitmap(bitmap, NULL);
    return g;
}

int Gfx_LineHeight(const int size)
{
    return (int)((m_Ascent - m_Descent + m_LineGap) * scale_for(size) + 0.5f);
}

int Gfx_TextWidth(const int size, const char *text)
{
    const float scale = scale_for(size);
    float width = 0.0f;
    uint32_t previous = 0;
    while (*text != '\0') {
        const uint32_t cp = next_codepoint(&text);
        if (previous != 0) {
            width += stbtt_GetCodepointKernAdvance(&m_Font, (int)previous, (int)cp) * scale;
        }
        width += glyph(size, cp)->advance;
        previous = cp;
    }
    return (int)(width + 0.5f);
}

int Gfx_Text(
    int x, const int y, const int size, const COLOR color, const ALIGN align,
    const char *text)
{
    const int width = Gfx_TextWidth(size, text);
    if (align == ALIGN_CENTER) {
        x -= width / 2;
    } else if (align == ALIGN_RIGHT) {
        x -= width;
    }
    const float scale = scale_for(size);
    const int baseline = y + (int)(m_Ascent * scale + 0.5f);
    float pen = (float)x;
    uint32_t previous = 0;
    while (*text != '\0') {
        const uint32_t cp = next_codepoint(&text);
        if (previous != 0) {
            pen += stbtt_GetCodepointKernAdvance(&m_Font, (int)previous, (int)cp) * scale;
        }
        const GLYPH *const g = glyph(size, cp);
        if (g->texture != NULL) {
            SDL_SetTextureColorMod(g->texture, color.r, color.g, color.b);
            SDL_SetTextureAlphaMod(g->texture, color.a);
            const SDL_Rect dest = {
                (int)(pen + 0.5f) + g->x_offset, baseline + g->y_offset, g->w,
                g->h,
            };
            SDL_RenderCopy(m_Renderer, g->texture, NULL, &dest);
        }
        pen += g->advance;
        previous = cp;
    }
    return width;
}

int Gfx_TextWrapped(
    const int x, const int y, const int width, const int size,
    const COLOR color, const char *const text)
{
    const int line_height = Gfx_LineHeight(size);
    int line_y = y;
    char *const copy = xstrdup(text);
    char *line_start = copy;
    while (*line_start != '\0') {
        // Take words while they fit; a lone word too long takes the line.
        char *end = line_start;
        char *last_break = NULL;
        for (;;) {
            char *const next_space = strpbrk(end, " \n");
            char *const word_end = next_space ? next_space : end + strlen(end);
            const char saved = *word_end;
            *word_end = '\0';
            const bool fits = Gfx_TextWidth(size, line_start) <= width;
            *word_end = saved;
            if (!fits && last_break != NULL) {
                break;
            }
            last_break = word_end;
            if (saved != ' ') {
                break;
            }
            end = word_end + 1;
        }
        const char saved = *last_break;
        *last_break = '\0';
        Gfx_Text(x, line_y, size, color, ALIGN_LEFT, line_start);
        line_y += line_height;
        if (saved == '\0') {
            break;
        }
        line_start = last_break + 1;
    }
    free(copy);
    return line_y - y;
}

struct GFX_IMAGE {
    SDL_Texture *texture;
    int width;
    int height;
};

GFX_IMAGE *Gfx_CreateImage(const uint8_t *const rgba, const int width, const int height)
{
    SDL_Texture *const texture = SDL_CreateTexture(
        m_Renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, width, height);
    if (texture == NULL) {
        log_error("SDL_CreateTexture: %s", SDL_GetError());
        return NULL;
    }
    SDL_UpdateTexture(texture, NULL, rgba, width * 4);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    GFX_IMAGE *const image = xmalloc(sizeof(*image));
    image->texture = texture;
    image->width = width;
    image->height = height;
    return image;
}

void Gfx_FreeImage(GFX_IMAGE *const image)
{
    if (image != NULL) {
        SDL_DestroyTexture(image->texture);
        free(image);
    }
}

int Gfx_ImageWidth(const GFX_IMAGE *const image)
{
    return image ? image->width : 0;
}

int Gfx_ImageHeight(const GFX_IMAGE *const image)
{
    return image ? image->height : 0;
}

void Gfx_DrawImage(const GFX_IMAGE *const image, const int x, const int y, const int w, const int h)
{
    if (image == NULL || image->width <= 0 || image->height <= 0) {
        return;
    }
    int dw = w;
    int dh = (int)((int64_t)image->height * w / image->width);
    if (dh > h) {
        dh = h;
        dw = (int)((int64_t)image->width * h / image->height);
    }
    const SDL_Rect rect = { x + (w - dw) / 2, y + (h - dh) / 2, dw, dh };
    SDL_RenderCopy(m_Renderer, image->texture, NULL, &rect);
}

void Gfx_Clip(const int x, const int y, const int w, const int h)
{
    const SDL_Rect rect = { x, y, w, h };
    SDL_RenderSetClipRect(m_Renderer, &rect);
}

void Gfx_Unclip(void)
{
    SDL_RenderSetClipRect(m_Renderer, NULL);
}
