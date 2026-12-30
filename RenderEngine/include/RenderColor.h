#ifndef RENDERCOLOR_H
#define RENDERCOLOR_H

#include <stdint.h>

// Stores a color in a pre-multiplied alpha form
typedef struct RenderColor {
    float r;
    float g;
    float b;
    float a;
} RenderColor;

typedef struct ByteColor {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} ByteColor;

// Make a render color with float values ranging between 0 and 1
// It takes in straight rgba values and converts to pre-multiplied values automatically
#define RENDER_COLOR_MAKE(r_float, g_float, b_float, a_float) \
    (RenderColor) { .r = (r_float) * (a_float), .g = (g_float) * (a_float), .b = (b_float) * (a_float), .a = a_float }

// Make a render color with 8 bit unsigned integer values ranging from 0 to 255
#define RENDER_COLOR_MAKE_RGBA8(r_8, g_8, b_8, a_8)         \
    (RenderColor) {                                         \
        .r = (float)(r_8) / 255.0f * (float)(a_8) / 255.0f, \
        .g = (float)(g_8) / 255.0f * (float)(a_8) / 255.0f, \
        .b = (float)(b_8) / 255.0f * (float)(a_8) / 255.0f, \
        .a = (float)(a_8) / 255.0f,                         \
    }

// expects capital letters
#define CHAR_TO_HEX_NUMBER(c) (((char)(c) - 65) < 0 ? ((char)(c) - 48) : (10 + (char)(c) - 65))

// Takes in a hex string that must be at least 8 characters long and must use capital letters
// for A-F
#define RENDER_COLOR_MAKE_HEX(str)                                                                                                                                  \
    (RenderColor) {                                                                                                                                                 \
        .r = ((CHAR_TO_HEX_NUMBER(str[1]) + 16 * CHAR_TO_HEX_NUMBER(str[0])) / 255.0f) * ((CHAR_TO_HEX_NUMBER(str[7]) + 16 * CHAR_TO_HEX_NUMBER(str[6])) / 255.0f), \
        .g = ((CHAR_TO_HEX_NUMBER(str[3]) + 16 * CHAR_TO_HEX_NUMBER(str[2])) / 255.0f) * ((CHAR_TO_HEX_NUMBER(str[7]) + 16 * CHAR_TO_HEX_NUMBER(str[6])) / 255.0f), \
        .b = ((CHAR_TO_HEX_NUMBER(str[5]) + 16 * CHAR_TO_HEX_NUMBER(str[4])) / 255.0f) * ((CHAR_TO_HEX_NUMBER(str[7]) + 16 * CHAR_TO_HEX_NUMBER(str[6])) / 255.0f), \
        .a = (CHAR_TO_HEX_NUMBER(str[7]) + 16 * CHAR_TO_HEX_NUMBER(str[6])) / 255.0f,                                                                               \
    }

// Assumes the renderColor is already in pre-multiplied alpha form
#define RENDER_COLOR_MAKE_BYTE_COLOR(renderColor) \
    (ByteColor) {                                 \
        .r = renderColor.r * 255.0f,              \
        .g = renderColor.g * 255.0f,              \
        .b = renderColor.b * 255.0f,              \
        .a = renderColor.a * 255.0f,              \
    }

// Assumes the byte color is already in pre-multiplied alpha form
#define BYTE_COLOR_MAKE_RENDER_COLOR(byteColor) \
    (RenderColor) {                             \
        .r = (float)(byteColor.r) / 255.0f,     \
        .g = (float)(byteColor.g) / 255.0f,     \
        .b = (float)(byteColor.b) / 255.0f,     \
        .a = (float)(byteColor.a) / 255.0f,     \
    }

#endif