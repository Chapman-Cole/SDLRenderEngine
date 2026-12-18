#ifndef GPUTEXT_H
#define GPUTEXT_H

#include "AppContext.h"
#include "GPUBufferContext.h"
#include "TextAPI.h"

typedef struct TextSequence {
    SDL_GPUTexture* atlas;
    GPUBuffer* vertexBuffer;
    GPUBuffer* indexBuffer;
    Uint32 numIndices;
} TextSequence;

typedef struct GPUText {
    TEXTAPI_Font* font;
    TEXTAPI_RenderInfo* renderInfo;
    AppContext* appContext;
    TextSequence* atlasses;
    Uint32 numAtlasses;
    char* string;
    int string_len;
    int lineCount;
    TEXTAPI_Color color;
    int width;
    int height;
    int x;
    int y;
} GPUText;

// A note about fonts: When rendering fonts on high dpi screens, you will want to account for the display scale
// factor when setting the font size. The best way to do this is with TTF_SetFontSizeDPI, which would look something
// like: TTF_SetFontSizeDPI(font, 15.0, 96.0 * appContext.displayScale, 96.0 * appContext.displayScale);
// the 96 is important here because the base dpi used by most programs when the display scale is 1.0
// is 96 ppi
// Also, you must provide a stable reference to a font, because if the font size changes it has to
// be able to re-generate the text.
// length can be 0 for null terminated strings
// the color can be changed at any point after this by simply setting the color field of the struct to the desired value
int GPUTextCreate(GPUText* renderText, AppContext* appContext, TEXTAPI_Font* font, const char* text, uint32_t length, TEXTAPI_Color* color);

int GPUTextDestroy(GPUText* renderText);

// length can be 0 for null terminated strings
int GPUTextUpdate(GPUText* renderText, const char* text, uint32_t length);

int GPUTextUpdateFont(GPUText* renderText, TEXTAPI_Font* font);

#endif
