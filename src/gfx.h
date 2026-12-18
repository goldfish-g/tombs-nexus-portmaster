#pragma once

// Drawing: an SDL renderer, and text set in one TrueType font through
// stb_truetype, its glyphs cached as textures by size.

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t r, g, b, a;
} COLOR;

typedef enum {
    ALIGN_LEFT,
    ALIGN_CENTER,
    ALIGN_RIGHT,
} ALIGN;

bool Gfx_Init(const char *font_path, bool windowed);
void Gfx_Shutdown(void);

int Gfx_Width(void);
int Gfx_Height(void);
// Scales the layout, which is drawn for a 640x480 screen, to the real one.
int Gfx_Px(int px_at_480);

void Gfx_Clear(COLOR color);
void Gfx_Present(void);
void Gfx_FillRect(int x, int y, int w, int h, COLOR color);
void Gfx_OutlineRect(int x, int y, int w, int h, int thickness, COLOR color);

int Gfx_LineHeight(int size);
int Gfx_TextWidth(int size, const char *text);
// Draws a line of text with its top at y; answers its width.
int Gfx_Text(int x, int y, int size, COLOR color, ALIGN align, const char *text);
// Draws text wrapped to a width; answers the height it took.
int Gfx_TextWrapped(
    int x, int y, int width, int size, COLOR color, const char *text);

// A picture to draw, made from RGBA pixels.
typedef struct GFX_IMAGE GFX_IMAGE;
GFX_IMAGE *Gfx_CreateImage(const uint8_t *rgba, int width, int height);
void Gfx_FreeImage(GFX_IMAGE *image);
int Gfx_ImageWidth(const GFX_IMAGE *image);
int Gfx_ImageHeight(const GFX_IMAGE *image);
// Draws it scaled into the box, keeping its shape, centred.
void Gfx_DrawImage(const GFX_IMAGE *image, int x, int y, int w, int h);
// Draws it filling the box, keeping its shape: what overflows is cut off.
void Gfx_DrawImageCover(const GFX_IMAGE *image, int x, int y, int w, int h);
// A PNG or JPEG file, such as the logo; NULL when it cannot be read.
GFX_IMAGE *Gfx_LoadImage(const char *path);

// Shapes with smooth edges: a box with rounded corners (a circle when the
// radius is half its size), and a triangle.
void Gfx_FillRound(int x, int y, int w, int h, int radius, COLOR color);
// Rounds a picture's corners by painting the background over them.
void Gfx_RoundCorners(int x, int y, int w, int h, int radius, COLOR background);
void Gfx_FillTriangle(int x1, int y1, int x2, int y2, int x3, int y3, COLOR color);
// Text whose capitals sit centred on middle_y, for labels inside shapes.
int Gfx_TextMiddle(int x, int middle_y, int size, COLOR color, ALIGN align, const char *text);

// Limits drawing to a box, for scrolling text; Gfx_Unclip lifts it.
void Gfx_Clip(int x, int y, int w, int h);
void Gfx_Unclip(void);
