#include "gfx.h"

#include "util.h"

#include <SDL.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>
#include <stb_image.h>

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

static void find_lining_figures(const uint8_t *font, size_t size);

// Quarter circles of each radius, white with the edge's coverage as alpha,
// drawn tinted at the four corners of a rounded box.
#define CORNER_SLOTS 48
static SDL_Texture *m_Corners[CORNER_SLOTS];
// The same, the other way round: opaque outside the circle.
static SDL_Texture *m_Masks[CORNER_SLOTS];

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
    find_lining_figures((const uint8_t *)m_FontData, size);

    // Pictures drawn at another size are smoothed, not blocky.
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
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
    for (int i = 0; i < CORNER_SLOTS; i++) {
        if (m_Corners[i] != NULL) {
            SDL_DestroyTexture(m_Corners[i]);
            m_Corners[i] = NULL;
        }
        if (m_Masks[i] != NULL) {
            SDL_DestroyTexture(m_Masks[i]);
            m_Masks[i] = NULL;
        }
    }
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

// The font's lining figures (zero.lf to nine.lf), found by name in its post
// table: Alegreya's own digits are old-style, so TR1 reads like TRı.
static int m_Lining[10];

static uint32_t read_u32(const uint8_t *const p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void find_lining_figures(const uint8_t *const font, const size_t size)
{
    static const char *const NAMES[10] = {
        "zero.lf", "one.lf", "two.lf", "three.lf", "four.lf", "five.lf", "six.lf", "seven.lf", "eight.lf", "nine.lf",
    };
    const uint32_t post = stbtt__find_table((unsigned char *)font, 0, "post");
    if (post == 0 || post + 34 > size || read_u32(font + post) != 0x20000) {
        return;
    }
    const int glyphs = font[post + 32] << 8 | font[post + 33];
    const size_t names_at = post + 34 + 2 * (size_t)glyphs;
    if (names_at > size) {
        return;
    }
    // The table's own names, in order, numbered from 258.
    enum { MAX_NAMES = 8192 };
    static uint32_t offsets[MAX_NAMES];
    int count = 0;
    for (size_t at = names_at; at < size && count < MAX_NAMES; at += 1 + font[at]) {
        offsets[count++] = (uint32_t)at;
    }
    for (int g = 0; g < glyphs; g++) {
        const int index = font[post + 34 + 2 * g] << 8 | font[post + 35 + 2 * g];
        if (index < 258 || index - 258 >= count) {
            continue;
        }
        const uint8_t *const name = font + offsets[index - 258];
        for (int d = 0; d < 10; d++) {
            if (name[0] == strlen(NAMES[d]) && memcmp(name + 1, NAMES[d], name[0]) == 0) {
                m_Lining[d] = g;
            }
        }
    }
}

static int glyph_index(const uint32_t codepoint)
{
    if (codepoint >= '0' && codepoint <= '9' && m_Lining[codepoint - '0'] != 0) {
        return m_Lining[codepoint - '0'];
    }
    return stbtt_FindGlyphIndex(&m_Font, (int)codepoint);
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
    const int index = glyph_index(codepoint);
    int advance, lsb;
    stbtt_GetGlyphHMetrics(&m_Font, index, &advance, &lsb);
    g->key = key;
    g->advance = advance * scale;

    unsigned char *const bitmap = stbtt_GetGlyphBitmap(
        &m_Font, 0, scale, index, &g->w, &g->h, &g->x_offset, &g->y_offset);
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
            width += stbtt_GetGlyphKernAdvance(&m_Font, glyph_index(previous), glyph_index(cp)) * scale;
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
            pen += stbtt_GetGlyphKernAdvance(&m_Font, glyph_index(previous), glyph_index(cp)) * scale;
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

void Gfx_DrawImageCover(const GFX_IMAGE *const image, const int x, const int y, const int w, const int h)
{
    if (image == NULL || image->width <= 0 || image->height <= 0 || w <= 0 || h <= 0) {
        return;
    }
    // The largest part of the picture with the box's shape, from its middle.
    SDL_Rect source = { 0, 0, image->width, image->height };
    if ((int64_t)image->width * h > (int64_t)image->height * w) {
        source.w = (int)((int64_t)image->height * w / h);
        source.x = (image->width - source.w) / 2;
    } else {
        source.h = (int)((int64_t)image->width * h / w);
        source.y = (image->height - source.h) / 2;
    }
    const SDL_Rect rect = { x, y, w, h };
    SDL_RenderCopy(m_Renderer, image->texture, &source, &rect);
}

GFX_IMAGE *Gfx_LoadImage(const char *const path)
{
    int width, height, channels;
    char *data = NULL;
    size_t size = 0;
    uint8_t *const pixels = read_file(path, &data, &size)
        ? stbi_load_from_memory((const unsigned char *)data, (int)size, &width, &height, &channels, 4)
        : NULL;
    free(data);
    if (pixels == NULL) {
        log_error("cannot read the picture %s", path);
        return NULL;
    }
    GFX_IMAGE *const image = Gfx_CreateImage(pixels, width, height);
    stbi_image_free(pixels);
    return image;
}


static SDL_Texture *corner_of(const int radius, const bool outside)
{
    if (radius <= 0 || radius >= CORNER_SLOTS) {
        return NULL;
    }
    SDL_Texture **const slot = outside ? &m_Masks[radius] : &m_Corners[radius];
    if (*slot != NULL) {
        return *slot;
    }
    uint32_t *const pixels = xcalloc((size_t)(radius * radius), sizeof(uint32_t));
    // The circle's middle is the quarter's bottom right corner; each pixel
    // is as opaque as the share of it inside, sampled 4 by 4.
    for (int py = 0; py < radius; py++) {
        for (int px = 0; px < radius; px++) {
            int inside = 0;
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    const float dx = (float)radius - (px + (sx + 0.5f) / 4.0f);
                    const float dy = (float)radius - (py + (sy + 0.5f) / 4.0f);
                    inside += dx * dx + dy * dy <= (float)(radius * radius);
                }
            }
            const int covered = outside ? 16 - inside : inside;
            pixels[py * radius + px] = ((uint32_t)(covered * 255 / 16) << 24) | 0xffffffu;
        }
    }
    SDL_Texture *const texture = SDL_CreateTexture(
        m_Renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, radius, radius);
    if (texture != NULL) {
        SDL_UpdateTexture(texture, NULL, pixels, radius * 4);
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    }
    free(pixels);
    *slot = texture;
    return texture;
}

static void draw_corners(SDL_Texture *const texture, const int x, const int y, const int w, const int h, const int r, const COLOR color)
{
    SDL_SetTextureColorMod(texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(texture, color.a);
    const SDL_Rect corners[4] = {
        { x, y, r, r }, { x + w - r, y, r, r }, { x, y + h - r, r, r }, { x + w - r, y + h - r, r, r },
    };
    const SDL_RendererFlip flips[4] = {
        SDL_FLIP_NONE, SDL_FLIP_HORIZONTAL, SDL_FLIP_VERTICAL,
        (SDL_RendererFlip)(SDL_FLIP_HORIZONTAL | SDL_FLIP_VERTICAL),
    };
    for (int i = 0; i < 4; i++) {
        SDL_RenderCopyEx(m_Renderer, texture, NULL, &corners[i], 0.0, NULL, flips[i]);
    }
}

void Gfx_RoundCorners(const int x, const int y, const int w, const int h, const int radius, const COLOR background)
{
    SDL_Texture *const texture = corner_of(radius, true);
    if (texture != NULL && w >= 2 * radius && h >= 2 * radius) {
        draw_corners(texture, x, y, w, h, radius, background);
    }
}

void Gfx_FillRound(const int x, const int y, const int w, const int h, int radius, const COLOR color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (radius > w / 2) {
        radius = w / 2;
    }
    if (radius > h / 2) {
        radius = h / 2;
    }
    SDL_Texture *const texture = corner_of(radius, false);
    if (texture == NULL) {
        Gfx_FillRect(x, y, w, h, color);
        return;
    }
    const int r = radius;
    Gfx_FillRect(x + r, y, w - 2 * r, h, color);
    Gfx_FillRect(x, y + r, r, h - 2 * r, color);
    Gfx_FillRect(x + w - r, y + r, r, h - 2 * r, color);
    draw_corners(texture, x, y, w, h, r, color);
}

void Gfx_FillTriangle(
    const int x1, const int y1, const int x2, const int y2, const int x3, const int y3, const COLOR color)
{
    const SDL_Color c = { color.r, color.g, color.b, color.a };
    const SDL_Vertex vertices[3] = {
        { { (float)x1, (float)y1 }, c, { 0, 0 } },
        { { (float)x2, (float)y2 }, c, { 0, 0 } },
        { { (float)x3, (float)y3 }, c, { 0, 0 } },
    };
    SDL_RenderGeometry(m_Renderer, NULL, vertices, 3, NULL, 0);
}

int Gfx_TextMiddle(
    const int x, const int middle_y, const int size, const COLOR color, const ALIGN align, const char *const text)
{
    // The capitals' height, from the font's H.
    int x0, y0, x1, y1;
    stbtt_GetCodepointBox(&m_Font, 'H', &x0, &y0, &x1, &y1);
    const float scale = scale_for(size);
    const int baseline = middle_y + (int)(y1 * scale / 2.0f + 0.5f);
    return Gfx_Text(x, baseline - (int)(m_Ascent * scale + 0.5f), size, color, align, text);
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
