#ifndef TEXTAPI_H
#define TEXTAPI_H

#include "GPUTexture.h"
#include "SDL3/SDL.h"
#include "stdint.h"

typedef struct TEXTAPI_Context TEXTAPI_Context;

typedef struct TEXTAPI_Font TEXTAPI_Font;

// Always stored in an RGBA format with 1 byte per channel and tightly packed
typedef struct TEXTAPI_PixelBuffer {
    uint8_t* pixels;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
} TEXTAPI_PixelBuffer;

typedef struct TEXTAPI_Color {
    float r;
    float g;
    float b;
    float a;
} TEXTAPI_Color;

typedef struct TEXTAPI_Vertex {
    struct {
        float x;
        float y;
    } pos;
    struct {
        float u;
        float v;
    } tex;
    TEXTAPI_Color color;
} TEXTAPI_Vertex;

typedef struct TEXTAPI_IndexArray {
    int* arr;
    size_t len;
    size_t capacity;
} TEXTAPI_IndexArray;

typedef struct TEXTAPI_VertexArray {
    TEXTAPI_Vertex* arr;
    size_t len;
    size_t capacity;
} TEXTAPI_VertexArray;

typedef enum TEXTAPI_SequenceImageType {
    TEXTAPI_SEQUENCE_IMAGE_TYPE_ALPHA_ONLY,
    TEXTAPI_SEQUENCE_IMAGE_TYPE_COLOR,
} TEXTAPI_SequenceImageType;

typedef struct TEXTAPI_AtlasSequence {
    TEXTAPI_VertexArray vertices;
    TEXTAPI_IndexArray indices;
    GPUTexture* atlas;
    TEXTAPI_SequenceImageType imageType;
} TEXTAPI_AtlasSequence;

typedef struct TEXTAPI_AtlasSequenceArray {
    TEXTAPI_AtlasSequence* arr;
    size_t len;
    size_t capacity;
} TEXTAPI_AtlasSequenceArray;

typedef struct TEXTAPI_RenderInfo {
    TEXTAPI_AtlasSequenceArray info;
    uint32_t text_width;
    uint32_t text_height;
    uint32_t line_count;
} TEXTAPI_RenderInfo;

// Each thread may create its own context and any fonts opened with a context are locked to the thread
// that context was created on
TEXTAPI_Context* TEXTAPI_CreateContext(SDL_GPUDevice* device);

void TEXTAPI_DestroyContext(TEXTAPI_Context* context);

// If len is 0, the function will assume path is a null terminated string
TEXTAPI_Font* TEXTAPI_LoadFont(TEXTAPI_Context* context, const char* path, uint32_t len, float pt_size, uint32_t hdpi, uint32_t vdpi);

void TEXTAPI_CloseFont(TEXTAPI_Font* font);

// If len is 0, the function will assume string is null terminated
TEXTAPI_PixelBuffer* TEXTAPI_DrawString(TEXTAPI_Font* font, const char* string, uint32_t len);

TEXTAPI_PixelBuffer* TEXTAPI_CreatePixelBuffer(Uint32 width, Uint32 height);

void TEXTAPI_DestroyPixelBuffer(TEXTAPI_PixelBuffer* pixbuf);

// If len is 0, the function will assume string is null terminated
TEXTAPI_RenderInfo* TEXTAPI_GenRenderInfoFromString(TEXTAPI_Font* font, TEXTAPI_Color* baseColor, const char* string, uint32_t len);

void TEXTAPI_FreeRenderInfo(TEXTAPI_RenderInfo* infoArray);

// If len is 0, the function will assume string is null terminated
// Returns the number of lines counted
uint32_t TEXTAPI_MeasureText(TEXTAPI_Font* font, const char* string, uint32_t len, uint32_t* width, uint32_t* height);

long TEXTAPI_GetFontHeight(TEXTAPI_Font* font);

long TEXTAPI_GetFontAscender(TEXTAPI_Font* font);

long TEXTAPI_GetFontDescender(TEXTAPI_Font* font);

#endif