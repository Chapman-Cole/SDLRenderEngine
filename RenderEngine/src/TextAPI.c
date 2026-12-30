#include "TextAPI.h"
#include "GPUTexture.h"
#include "GPUTransferContext.h"
#include "HashMap.h"
#include "freetype2/ft2build.h"
#include "harfbuzz/hb.h"
#include "plutosvg-ft.h"
#include "plutovg.h"
#include "utf8helpers.h"
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_COLOR_H
#include FT_OUTLINE_H
#include FT_MULTIPLE_MASTERS_H

#define TEXTURE_ATLAS_WIDTH 2048
#define TEXTURE_ATLAS_HEIGHT 2048

#define BASE_TRANSFER_CONTEXT_SIZE 100'000

typedef struct TEXTAPI_Glyph {
    // For the glyphs, a Y-Up system is used
    Uint32 offsetX;  // x offset in the texture atlas
    Uint32 offsetY;  // y offset in texture atlas
    Uint32 width;    // Width of glyph bitmap
    Uint32 height;   // Height of glyph bitmap
    int bitmap_left; // Left bearing of the bitmap in pixels
    int bitmap_top;  // Top bearing in pixels (measured from baseline to top corner)
    Uint32 glyphIndex;
    Uint32 textureIndex;
    long advanceX;
} TEXTAPI_Glyph;

HASH_MAP_UINT32_KEY_DEFINE_TYPE(TEXTAPI_Glyph_Hashmap, TEXTAPI_Glyph)

typedef struct TEXTAPI_TextureAtlas {
    GPUTexture* atlas;
    Uint32 x;
    Uint32 y;
    /*
    The texture atlas will be written left to right, bottom to top, so it is necessary
    to keep track of the maximum height on the current line so there is no accidental overlapping
    of glyphs across line boundaries
    */
    Uint32 currLineMaxHeight;
} TEXTAPI_TextureAtlas;

typedef struct TEXTAPI_TextureAtlasArray {
    TEXTAPI_TextureAtlas* arr;
    size_t len;
    size_t capacity;
} TEXTAPI_TextureAtlasArray;

struct TEXTAPI_Context {
    FT_Library library;
    GPUTransferContext transferContext;
    SDL_GPUDevice* device;
};

typedef struct TEXTAPI_FontArray {
    TEXTAPI_Font** arr;
    size_t len;
    size_t capacity;
} TEXTAPI_FontArray;

struct TEXTAPI_Font {
    FT_Face face;
    TEXTAPI_Glyph_Hashmap glyphHashmap;
    TEXTAPI_TextureAtlasArray atlasArray;
    TEXTAPI_Context* context;
    hb_blob_t* hb_blob;
    hb_face_t* hb_face;
    hb_font_t* hb_font;
    TEXTAPI_FontArray fallbackFonts;
    float pt_size;
    uint32_t hdpi;
    uint32_t vdpi;
};

typedef struct Vector2 {
    float x;
    float y;
} Vector2;

static void TEXTAPI_DrawBitmap(TEXTAPI_PixelBuffer* pixelBuffer, FT_Bitmap* bitmap, int64_t x, int64_t y) {
    const Uint32 texelWidth = 4 * sizeof(uint8_t);

    if (x < 0) {
        x = 0;
    }

    if (y < 0) {
        y = 0;
    }

    Uint32 endRow = SDL_min(y + bitmap->rows, pixelBuffer->height);
    Uint32 endWidth = SDL_min(x + bitmap->width, pixelBuffer->width);

    switch (bitmap->pixel_mode) {
    case FT_PIXEL_MODE_GRAY: {
        const Uint32 bitmapTexelWidth = sizeof(uint8_t);
        for (Uint32 i = y; i < endRow; i++) {
            for (Uint32 j = x; j < endWidth; j++) {
                // Color channels will defualt to white
                uint8_t alpha = bitmap->buffer[((i - y) * bitmap->pitch) + ((j - x) * bitmapTexelWidth)];
                float alpha_multiplier = (float)(alpha) / 255.0f;

                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 0] = (uint8_t)(255.0f * alpha_multiplier);
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 1] = (uint8_t)(255.0f * alpha_multiplier);
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 2] = (uint8_t)(255.0f * alpha_multiplier);
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 3] = alpha;
            }
        }
    } break;

    // Freetype already stores bgra glyphs with pre-multiplied alpha
    case FT_PIXEL_MODE_BGRA: {
        const Uint32 bitmapTexelWidth = 4 * sizeof(uint8_t);
        for (Uint32 i = y; i < endRow; i++) {
            for (Uint32 j = x; j < endWidth; j++) {
                // Color channels will defualt to white
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 0] = bitmap->buffer[((i - y) * bitmap->pitch) + ((j - x) * bitmapTexelWidth) + 2];
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 1] = bitmap->buffer[((i - y) * bitmap->pitch) + ((j - x) * bitmapTexelWidth) + 1];
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 2] = bitmap->buffer[((i - y) * bitmap->pitch) + ((j - x) * bitmapTexelWidth) + 0];
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 3] = bitmap->buffer[((i - y) * bitmap->pitch) + ((j - x) * bitmapTexelWidth) + 3];
            }
        }
    } break;
    }
}

// Expects that the surface has a width greater than or equal to the width of the pixelBuffer
// x_offset is the offset into plutovg surface, which should be equal to the left bearing of the glyph
static void TEXTAPI_CopyPlutoVGSurfaceToPixelBuffer(TEXTAPI_PixelBuffer* pixelBuffer, plutovg_surface_t* surface) {
    Uint32 surface_pitch = plutovg_surface_get_stride(surface);
    uint8_t* surface_pixels = plutovg_surface_get_data(surface);
    const Uint32 texelWidth = 4;

    // plutovg uses bgra format
    for (Uint32 i = 0; i < pixelBuffer->height; i++) {
        for (Uint32 j = 0; j < pixelBuffer->width; j++) {
            pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 0] = surface_pixels[(i * surface_pitch) + (j * texelWidth) + 2];
            pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 1] = surface_pixels[(i * surface_pitch) + (j * texelWidth) + 1];
            pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 2] = surface_pixels[(i * surface_pitch) + (j * texelWidth) + 0];
            pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 3] = surface_pixels[(i * surface_pitch) + (j * texelWidth) + 3];
        }
    }
}

static inline float lerp(float start, float end, float t) {
    return start * (1 - t) + end * t;
}

// t between 0 and 1
static inline plutovg_color_t plutovg_color_t_interpolate(plutovg_color_t* start, plutovg_color_t* end, float t) {
    return (plutovg_color_t){
        .r = lerp(start->r, end->r, t),
        .g = lerp(start->g, end->g, t),
        .b = lerp(start->b, end->b, t),
        .a = lerp(start->a, end->a, t),
    };
}

// angles are in degrees
static inline void sweep_gradient(plutovg_surface_t* surface, plutovg_canvas_t* canvas, float cx, float cy, float angle_start, float angle_end, plutovg_gradient_stop_t* stops, int num_stops, plutovg_spread_method_t extend_mode) {
    if (stops == NULL) {
        return;
    }

    uint8_t* data = plutovg_surface_get_data(surface);
    uint32_t width = plutovg_surface_get_width(surface);
    uint32_t height = plutovg_surface_get_height(surface);
    uint32_t pitch = plutovg_surface_get_stride(surface);

    if (num_stops == 1) {
        // Treat a single color stop as a solid fill
        for (uint32_t i = 0; i < height; i++) {
            for (uint32_t j = 0; j < width; j++) {
                plutovg_canvas_set_rgba(canvas, stops[0].color.r, stops[0].color.g, stops[0].color.b, stops[0].color.a);
                plutovg_canvas_rect(canvas, 0, 0, width, height);
                plutovg_canvas_fill(canvas);
            }
        }
    }

    for (uint32_t i = 0; i < height; i++) {
        for (uint32_t j = 0; j < width; j++) {
            if (!plutovg_canvas_clip_contains(canvas, j, i)) {
                continue;
            }

            float x = (float)(j)-cx;
            float y = (float)(height - i) - cy;

            float theta_rad = SDL_atan2f(y, x);
            if (theta_rad < 0) {
                theta_rad = (2.0 * SDL_PI_F) + theta_rad;
            }
            float theta_deg = theta_rad * 180.0 / SDL_PI_F;

            float t = (theta_deg - angle_start) / (angle_end - angle_start);

            if (t < 0.0 || t > 1.0) {
                switch (extend_mode) {
                case PLUTOVG_SPREAD_METHOD_PAD: {
                    t = SDL_clamp(t, 0.0, 1.0);
                } break;

                case PLUTOVG_SPREAD_METHOD_REPEAT: {
                    t = t - SDL_floorf(t);
                } break;

                case PLUTOVG_SPREAD_METHOD_REFLECT: {
                    t = 2.0 * SDL_fabsf(((t - 1.0) / 2.0) - SDL_floorf((t - 1.0) / 2.0) - 0.5);
                } break;
                }
            }

            float startTVal = stops[num_stops - 2].offset;
            float endTVal = stops[num_stops - 1].offset;

            plutovg_color_t startColor = stops[num_stops - 2].color;
            plutovg_color_t endColor = stops[num_stops - 1].color;

            for (int i = 1; i < num_stops; i++) {
                if (stops[i].offset > t) {
                    endTVal = stops[i].offset;
                    endColor = stops[i].color;

                    startTVal = stops[i - 1].offset;
                    startColor = stops[i - 1].color;
                    break;
                }
            }

            float intermediateTVal = (t - startTVal) / (endTVal - startTVal);

            plutovg_color_t curr_color = plutovg_color_t_interpolate(&startColor, &endColor, intermediateTVal);

            plutovg_canvas_set_color(canvas, &curr_color);
            plutovg_canvas_rect(canvas, j, i, 1, 1);
            plutovg_canvas_fill(canvas);
        }
    }
}

typedef enum {
    GLYPH_LINE_STRAIGHT,
    GLYPH_LINE_QUADRATIC,
    GLYPH_LINE_CUBIC,
} GlyphLineType;

typedef struct StraightLine {
    Vector2 p0;
    Vector2 p1;
} StraightLine;

typedef struct QuadraticLine {
    Vector2 p0;
    Vector2 p1;
    // Control point
    Vector2 c0;
} QuadraticLine;

typedef struct CubicLine {
    Vector2 p0;
    Vector2 p1;
    // control points
    Vector2 c0;
    Vector2 c1;
} CubicLine;

typedef struct DecompositionStateData {
    Vector2 pos;
    plutovg_path_t* path;
    float x_bearing;
    float y_bearing;
    FT_Affine23* transform;
} DecompositionStateData;

static inline FT_Vector affine23_mul(FT_Affine23* affine, FT_Vector vec) {
    return (FT_Vector){
        .x = FT_MulFix(vec.x, affine->xx) + FT_MulFix(vec.y, affine->xy) + affine->dx,
        .y = FT_MulFix(vec.x, affine->yx) + FT_MulFix(vec.y, affine->yy) + affine->dy,
    };
}

static int GlyphOutline_MoveTo(const FT_Vector* to, void* user) {
    DecompositionStateData* state = (DecompositionStateData*)user;

    // Have to convert the unscaled outline data from a standard integer to
    // a 16.16 fixed format
    FT_Vector new_to = {
        .x = to->x * (1 << 16),
        .y = to->y * (1 << 16),
    };

    FT_Vector transformed_to = affine23_mul(state->transform, new_to);

    state->pos = (Vector2){
        .x = (float)(transformed_to.x) / (float)(1 << 16),
        .y = (float)(transformed_to.y) / (float)(1 << 16),
    };

    plutovg_path_move_to(
        state->path,
        state->pos.x - state->x_bearing,
        state->y_bearing - state->pos.y);

    return 0;
}

static int GlyphOutline_LineTo(const FT_Vector* to, void* user) {
    DecompositionStateData* state = (DecompositionStateData*)user;

    StraightLine line;
    line.p0 = state->pos;

    // Have to convert the unscaled outline data from a standard integer to
    // a 16.16 fixed format
    FT_Vector new_to = {
        .x = to->x * (1 << 16),
        .y = to->y * (1 << 16),
    };

    FT_Vector transformed_to = affine23_mul(state->transform, new_to);

    line.p1 = (Vector2){
        .x = (float)(transformed_to.x) / (float)(1 << 16),
        .y = (float)(transformed_to.y) / (float)(1 << 16),
    };

    state->pos = line.p1;

    plutovg_path_line_to(
        state->path,
        line.p1.x - state->x_bearing,
        state->y_bearing - line.p1.y);

    return 0;
}

static int GlyphOutline_ConicTo(const FT_Vector* control, const FT_Vector* to, void* user) {
    DecompositionStateData* state = (DecompositionStateData*)user;

    QuadraticLine quad;
    quad.p0 = state->pos;

    // Have to convert the unscaled outline data from a standard integer to
    // a 16.16 fixed format
    FT_Vector new_control = {
        .x = control->x * (1 << 16),
        .y = control->y * (1 << 16),
    };

    FT_Vector new_to = {
        .x = to->x * (1 << 16),
        .y = to->y * (1 << 16),
    };

    FT_Vector transformed_control = affine23_mul(state->transform, new_control);
    FT_Vector transformed_to = affine23_mul(state->transform, new_to);

    quad.c0 = (Vector2){
        .x = (float)(transformed_control.x) / (float)(1 << 16),
        .y = (float)(transformed_control.y) / (float)(1 << 16),
    };

    quad.p1 = (Vector2){
        .x = (float)(transformed_to.x) / (float)(1 << 16),
        .y = (float)(transformed_to.y) / (float)(1 << 16),
    };

    state->pos = quad.p1;

    plutovg_path_quad_to(
        state->path,
        quad.c0.x - state->x_bearing,
        state->y_bearing - quad.c0.y,
        quad.p1.x - state->x_bearing,
        state->y_bearing - quad.p1.y);

    return 0;
}

static int GlyphOutline_CubicTo(const FT_Vector* control1, const FT_Vector* control2, const FT_Vector* to, void* user) {
    DecompositionStateData* state = (DecompositionStateData*)user;

    CubicLine cubic;
    cubic.p0 = state->pos;

    // Have to convert the unscaled outline data from a standard integer to
    // a 16.16 fixed format
    FT_Vector new_control1 = {
        .x = control1->x * (1 << 16),
        .y = control1->y * (1 << 16),
    };

    FT_Vector new_control2 = {
        .x = control2->x * (1 << 16),
        .y = control2->y * (1 << 16),
    };

    FT_Vector new_to = {
        .x = to->x * (1 << 16),
        .y = to->y * (1 << 16),
    };

    FT_Vector transformed_control1 = affine23_mul(state->transform, new_control1);
    FT_Vector transformed_control2 = affine23_mul(state->transform, new_control2);
    FT_Vector transformed_to = affine23_mul(state->transform, new_to);

    cubic.c0 = (Vector2){
        .x = (float)(transformed_control1.x) / (float)(1 << 16),
        .y = (float)(transformed_control1.y) / (float)(1 << 16),
    };

    cubic.c1 = (Vector2){
        .x = (float)(transformed_control2.x) / (float)(1 << 16),
        .y = (float)(transformed_control2.y) / (float)(1 << 16),
    };

    cubic.p1 = (Vector2){
        .x = (float)(transformed_to.x) / (float)(1 << 16),
        .y = (float)(transformed_to.y) / (float)(1 << 16),
    };

    state->pos = cubic.p1;

    plutovg_path_cubic_to(
        state->path,
        cubic.c0.x - state->x_bearing,
        state->y_bearing - cubic.c0.y,
        cubic.c1.x - state->x_bearing,
        state->y_bearing - cubic.c1.y,
        cubic.p1.x - state->x_bearing,
        state->y_bearing - cubic.p1.y);

    return 0;
}

static inline void TEXTAPI_SetGlyphOutlineClip(TEXTAPI_Font* font, plutovg_surface_t* surface_input, plutovg_canvas_t* canvas, FT_Affine23* transform, uint32_t glyphID, float x_bearing, float y_bearing) {
    FT_Load_Glyph(font->face, glyphID, FT_LOAD_NO_SCALE);

    plutovg_path_t* path = plutovg_path_create();
    plutovg_path_move_to(path, 0, 0);

    FT_Outline_Funcs outline_funcs = {
        .move_to = GlyphOutline_MoveTo,
        .line_to = GlyphOutline_LineTo,
        .conic_to = GlyphOutline_ConicTo,
        .cubic_to = GlyphOutline_CubicTo,
        .shift = 0,
        .delta = 0,
    };

    DecompositionStateData state;
    state.pos = (Vector2){.x = 0, .y = 0};
    state.path = path;
    state.x_bearing = x_bearing;
    state.y_bearing = y_bearing;
    state.transform = transform;

    FT_Outline_Decompose(&font->face->glyph->outline, &outline_funcs, &state);

    plutovg_canvas_set_fill_rule(canvas, PLUTOVG_FILL_RULE_NON_ZERO);
    plutovg_canvas_clip_path(canvas, path);

    plutovg_path_destroy(path);
}

static inline float angle_between_vectors(Vector2 v1, Vector2 v2) {
    float dot_product = v1.x * v2.x + v1.y * v2.y;
    float v1_mag = SDL_sqrtf(v1.x * v1.x + v1.y * v1.y);
    float v2_mag = SDL_sqrtf(v2.x * v2.x + v2.y * v2.y);
    return SDL_acosf(dot_product / (v1_mag * v2_mag));
}

static inline Vector2 vector2_scale(Vector2 v, float s) {
    return (Vector2){
        .x = s * v.x,
        .y = s * v.y,
    };
}

static inline Vector2 vector2_add(Vector2 v1, Vector2 v2) {
    return (Vector2){
        .x = v1.x + v2.x,
        .y = v1.y + v2.y,
    };
}

// Returns v1 - v2
static inline Vector2 vector2_subtract(Vector2 v1, Vector2 v2) {
    return (Vector2){
        .x = v1.x - v2.x,
        .y = v1.y - v2.y,
    };
}

// The orthogonal projection of v1 onto v2
static inline Vector2 orthogonal_projection(Vector2 v1, Vector2 v2) {
    float dot_product = v1.x * v2.x + v1.y * v2.y;
    float v2_mag_squared = v2.x * v2.x + v2.y * v2.y;
    float multiplier = dot_product / v2_mag_squared;

    return (Vector2){
        .x = multiplier * v2.x,
        .y = multiplier * v2.y,
    };
}

static int SDLCALL
compare_color_stops(const void* stop1, const void* stop2) {
    const plutovg_gradient_stop_t* s1 = (const plutovg_gradient_stop_t*)stop1;
    const plutovg_gradient_stop_t* s2 = (const plutovg_gradient_stop_t*)stop2;

    if (s1->offset < s2->offset) {
        return -1;
    } else if (s2->offset < s1->offset) {
        return 1;
    } else {
        return 0;
    }
}

static inline void affine23_left_multiply(FT_Affine23* left, FT_Affine23* right, FT_Affine23* out) {
    *out = (FT_Affine23){
        .xx = FT_MulFix(left->xx, right->xx) + FT_MulFix(left->xy, right->yx),
        .xy = FT_MulFix(left->xx, right->xy) + FT_MulFix(left->xy, right->yy),
        .dx = FT_MulFix(left->xx, right->dx) + FT_MulFix(left->xy, right->dy) + left->dx,
        .yx = FT_MulFix(left->yx, right->xx) + FT_MulFix(left->yy, right->yx),
        .yy = FT_MulFix(left->yx, right->xy) + FT_MulFix(left->yy, right->yy),
        .dy = FT_MulFix(left->yx, right->dx) + FT_MulFix(left->yy, right->dy) + left->dy,
    };
}

static inline void TEXTAPI_DrawCOLRV1_Glyph(TEXTAPI_Font* font, FT_COLR_Paint* paint, plutovg_surface_t* surface, plutovg_canvas_t* canvas, FT_Affine23* transform, float x_bearing, float y_bearing) {
    FT_Color* palettes;
    // For now just select palette 0 by default, but technically a font can have multiple different palettes
    // for different colorschemes. FT_Palette_Data_Get can be used to determine the number of palettes there
    // are, and sometimes fonts will provide names for each palette, but not always.
    FT_Palette_Select(font->face, 0, &palettes);

    if (palettes == NULL) {
        return;
    }

    switch (paint->format) {
    case FT_COLR_PAINTFORMAT_COLR_LAYERS: {
        FT_OpaquePaint new_paint;
        int counter = 0;
        while (FT_Get_Paint_Layers(font->face, &paint->u.colr_layers.layer_iterator, &new_paint)) {
            FT_COLR_Paint new_colr_paint;
            FT_Get_Paint(font->face, new_paint, &new_colr_paint);
            TEXTAPI_DrawCOLRV1_Glyph(font, &new_colr_paint, surface, canvas, transform, x_bearing, y_bearing);
            counter++;
        }
    } break;

    case FT_COLR_PAINTFORMAT_SOLID: {
        float alpha = (float)(paint->u.solid.color.alpha) / (float)(1 << 14);

        if (paint->u.solid.color.palette_index == 0xFFFF) {
            // This means to use the system foreground, but for now that will just mean a color with alpha 0
            plutovg_canvas_set_rgba(canvas, 0, 0, 0, 0);
            plutovg_canvas_fill(canvas);
        } else {
            Uint32 entry_index = paint->u.solid.color.palette_index;

            plutovg_canvas_set_rgba(canvas, (float)palettes[entry_index].red / 255.0f, (float)palettes[entry_index].green / 255.0f, (float)palettes[entry_index].blue / 255.0f, alpha * (float)palettes[entry_index].alpha / 255.0f);
            plutovg_canvas_fill_rect(canvas, 0, 0, plutovg_surface_get_width(surface), plutovg_surface_get_height(surface));
        }
    } break;

    case FT_COLR_PAINTFORMAT_LINEAR_GRADIENT: {
        Uint32 num_stops = paint->u.linear_gradient.colorline.color_stop_iterator.num_color_stops;
        plutovg_gradient_stop_t* stops = SDL_malloc(num_stops * sizeof(plutovg_gradient_stop_t));

        float offset_min = 0.0f;
        float offset_max = 1.0f;

        FT_ColorStop color_stop;
        Uint32 stop_index = 0;
        while (FT_Get_Colorline_Stops(font->face, &color_stop, &paint->u.linear_gradient.colorline.color_stop_iterator)) {
            stops[stop_index].offset = (float)(color_stop.stop_offset) / (float)(1 << 16);

            if (stops[stop_index].offset < offset_min) {
                offset_min = stops[stop_index].offset;
            }

            if (stops[stop_index].offset > offset_max) {
                offset_max = stops[stop_index].offset;
            }

            float alpha = (float)(color_stop.color.alpha) / (float)(1 << 14);
            FT_Color curr_color = palettes[color_stop.color.palette_index];

            stops[stop_index].color.r = (float)(curr_color.red) / 255.0f;
            stops[stop_index].color.g = (float)(curr_color.green) / 255.0f;
            stops[stop_index].color.b = (float)(curr_color.blue) / 255.0f;
            stops[stop_index].color.a = alpha * (float)(curr_color.alpha) / 255.0f;

            stop_index++;
        }

        // Must rescale offsets to be between 0 and 1
        for (int i = 0; i < num_stops; i++) {
            stops[i].offset = (stops[i].offset - offset_min) / (offset_max - offset_min);
        }

        // plutovg requires color stops to be sorted in ascending order
        SDL_qsort(stops, num_stops, sizeof(stops[0]), compare_color_stops);

        // In order for shears and non-uniform scales to work properly with gradients
        // the transform must be applied directly to the rendering of the gradient by plutovg
        // instead of simply adjusting the points defining the gradient
        plutovg_matrix_t canvas_transform;

        // This translates the y-up coordinate system to the y-down coordinate system used by plutovg
        plutovg_matrix_t y_down_transform = {
            .a = 1.0f,
            .b = 0.0f,
            .c = 0.0f,
            .d = -1.0f,
            .e = -x_bearing,
            .f = y_bearing,
        };

        plutovg_matrix_t root_transform = {
            .a = (float)(transform->xx) / (float)(1 << 16),
            .b = (float)(transform->yx) / (float)(1 << 16),
            .c = (float)(transform->xy) / (float)(1 << 16),
            .d = (float)(transform->yy) / (float)(1 << 16),
            .e = (float)(transform->dx) / (float)(1 << 16),
            .f = (float)(transform->dy) / (float)(1 << 16),
        };

        plutovg_matrix_multiply(&canvas_transform, &root_transform, &y_down_transform);

        FT_Vector fixed_p0 = paint->u.linear_gradient.p0;
        FT_Vector fixed_p1 = paint->u.linear_gradient.p1;
        FT_Vector fixed_p2 = paint->u.linear_gradient.p2;

        Vector2 p0 = {.x = (float)(fixed_p0.x) / (float)(1 << 16), .y = (float)(fixed_p0.y) / (float)(1 << 16)};
        Vector2 p1 = {.x = (float)(fixed_p1.x) / (float)(1 << 16), .y = (float)(fixed_p1.y) / (float)(1 << 16)};
        Vector2 p2 = {.x = (float)(fixed_p2.x) / (float)(1 << 16), .y = (float)(fixed_p2.y) / (float)(1 << 16)};

        if (
            (p0.x == p1.x && p0.y == p1.y) ||
            (p0.x == p2.x && p0.y == p2.y)) {
            // The gradient is ill-formed and should not be rendered
            return;
        }

        Vector2 p0p1 = vector2_subtract(p1, p0);
        Vector2 p0p2 = vector2_subtract(p2, p0);

        float angle = angle_between_vectors(p0p1, p0p2);
        if (angle > SDL_PI_F - 0.01 || angle < 0.01) {
            // This would imply that the vectors p0p1 and p0p2 are roughly parallel
            // which the spec considers ill-formed and unfit to be rendered
            return;
        }

        // Construct a vector orthogonal to p0p2 by rotating it 90degrees CW
        Vector2 orthog_p0p2 = {.x = -p0p2.y, .y = p0p2.x};

        Vector2 p3 = orthogonal_projection(p0p1, orthog_p0p2);
        p3.x += p0.x;
        p3.y += p0.y;

        Vector2 w = vector2_subtract(p3, p0);

        Vector2 p0_prime = vector2_add(p0, vector2_scale(w, offset_min));
        Vector2 p3_prime = vector2_add(p0, vector2_scale(w, offset_max));

        float x0 = p0_prime.x;
        float y0 = p0_prime.y;

        float x3 = p3_prime.x;
        float y3 = p3_prime.y;

        plutovg_spread_method_t spread_method;
        switch (paint->u.linear_gradient.colorline.extend) {
        case FT_COLR_PAINT_EXTEND_PAD: {
            spread_method = PLUTOVG_SPREAD_METHOD_PAD;
        } break;

        case FT_COLR_PAINT_EXTEND_REPEAT: {
            spread_method = PLUTOVG_SPREAD_METHOD_REPEAT;
        } break;

        case FT_COLR_PAINT_EXTEND_REFLECT: {
            spread_method = PLUTOVG_SPREAD_METHOD_REFLECT;
        } break;
        }

        plutovg_canvas_set_linear_gradient(canvas, x0, y0, x3, y3, spread_method, stops, num_stops, &canvas_transform);
        plutovg_canvas_paint(canvas);

        SDL_free(stops);
    } break;

    case FT_COLR_PAINTFORMAT_RADIAL_GRADIENT: {
        Uint32 num_stops = paint->u.radial_gradient.colorline.color_stop_iterator.num_color_stops;
        plutovg_gradient_stop_t* stops = SDL_malloc(num_stops * sizeof(plutovg_gradient_stop_t));

        float offset_min = 0.0f;
        float offset_max = 1.0f;

        FT_ColorStop color_stop;
        Uint32 stop_index = 0;
        while (FT_Get_Colorline_Stops(font->face, &color_stop, &paint->u.radial_gradient.colorline.color_stop_iterator)) {
            stops[stop_index].offset = (float)(color_stop.stop_offset) / (float)(1 << 16);

            if (stops[stop_index].offset < offset_min) {
                offset_min = stops[stop_index].offset;
            }

            if (stops[stop_index].offset > offset_max) {
                offset_max = stops[stop_index].offset;
            }

            float alpha = (float)(color_stop.color.alpha) / (float)(1 << 14);
            FT_Color curr_color = palettes[color_stop.color.palette_index];

            stops[stop_index].color.r = (float)(curr_color.red) / 255.0f;
            stops[stop_index].color.g = (float)(curr_color.green) / 255.0f;
            stops[stop_index].color.b = (float)(curr_color.blue) / 255.0f;
            stops[stop_index].color.a = alpha * (float)(curr_color.alpha) / 255.0f;

            stop_index++;
        }

        // Must rescale offsets to be between 0 and 1
        for (int i = 0; i < num_stops; i++) {
            stops[i].offset = (stops[i].offset - offset_min) / (offset_max - offset_min);
        }

        // plutovg requires color stops to be sorted in ascending order
        SDL_qsort(stops, num_stops, sizeof(stops[0]), compare_color_stops);

        // In order for shears and non-uniform scales to work properly with gradients
        // the transform must be applied directly to the rendering of the gradient by plutovg
        // instead of simply adjusting the points defining the gradient
        plutovg_matrix_t canvas_transform;

        // This translates the y-up coordinate system to the y-down coordinate system used by plutovg
        plutovg_matrix_t y_down_transform = {
            .a = 1.0f,
            .b = 0.0f,
            .c = 0.0f,
            .d = -1.0f,
            .e = -x_bearing,
            .f = y_bearing,
        };

        plutovg_matrix_t root_transform = {
            .a = (float)(transform->xx) / (float)(1 << 16),
            .b = (float)(transform->yx) / (float)(1 << 16),
            .c = (float)(transform->xy) / (float)(1 << 16),
            .d = (float)(transform->yy) / (float)(1 << 16),
            .e = (float)(transform->dx) / (float)(1 << 16),
            .f = (float)(transform->dy) / (float)(1 << 16),
        };

        plutovg_matrix_multiply(&canvas_transform, &root_transform, &y_down_transform);

        // colrv1 treats c1 as the center
        FT_Vector fixed_center = paint->u.radial_gradient.c1;
        // colrv1 treats c0 as the focal point
        FT_Vector fixed_focal = paint->u.radial_gradient.c0;

        float cx = (float)(fixed_center.x) / (float)(1 << 16);
        float cy = (float)(fixed_center.y) / (float)(1 << 16);
        float cr = (float)(paint->u.radial_gradient.r1) / (float)(1 << 16);

        float fx = (float)(fixed_focal.x) / (float)(1 << 16);
        float fy = (float)(fixed_focal.y) / (float)(1 << 16);
        float fr = (float)(paint->u.radial_gradient.r0) / (float)(1 << 16);

        plutovg_spread_method_t spread_method;
        switch (paint->u.radial_gradient.colorline.extend) {
        case FT_COLR_PAINT_EXTEND_PAD: {
            spread_method = PLUTOVG_SPREAD_METHOD_PAD;
        } break;

        case FT_COLR_PAINT_EXTEND_REPEAT: {
            spread_method = PLUTOVG_SPREAD_METHOD_REPEAT;
        } break;

        case FT_COLR_PAINT_EXTEND_REFLECT: {
            spread_method = PLUTOVG_SPREAD_METHOD_REFLECT;
        } break;
        }

        plutovg_canvas_set_radial_gradient(canvas, cx, cy, cr, fx, fy, fr, spread_method, stops, num_stops, &canvas_transform);
        plutovg_canvas_paint(canvas);

        SDL_free(stops);
    } break;

    case FT_COLR_PAINTFORMAT_SWEEP_GRADIENT: {
        Uint32 num_stops = paint->u.sweep_gradient.colorline.color_stop_iterator.num_color_stops;
        plutovg_gradient_stop_t* stops = SDL_malloc(num_stops * sizeof(plutovg_gradient_stop_t));

        float offset_min = 0.0f;
        float offset_max = 1.0f;

        FT_ColorStop color_stop;
        Uint32 stop_index = 0;
        while (FT_Get_Colorline_Stops(font->face, &color_stop, &paint->u.sweep_gradient.colorline.color_stop_iterator)) {
            stops[stop_index].offset = (float)(color_stop.stop_offset) / (float)(1 << 16);

            if (stops[stop_index].offset < offset_min) {
                offset_min = stops[stop_index].offset;
            }

            if (stops[stop_index].offset > offset_max) {
                offset_max = stops[stop_index].offset;
            }

            float alpha = (float)(color_stop.color.alpha) / (float)(1 << 14);
            FT_Color curr_color = palettes[color_stop.color.palette_index];

            stops[stop_index].color.r = (float)(curr_color.red) / 255.0f;
            stops[stop_index].color.g = (float)(curr_color.green) / 255.0f;
            stops[stop_index].color.b = (float)(curr_color.blue) / 255.0f;
            stops[stop_index].color.a = alpha * (float)(curr_color.alpha) / 255.0f;

            stop_index++;
        }

        // Must rescale offsets to be between 0 and 1
        for (int i = 0; i < num_stops; i++) {
            stops[i].offset = (stops[i].offset - offset_min) / (offset_max - offset_min);
        }

        // plutovg requires color stops to be sorted in ascending order
        SDL_qsort(stops, num_stops, sizeof(stops[0]), compare_color_stops);

        // In order for shears and non-uniform scales to work properly with gradients
        // the transform must be applied directly to the rendering of the gradient by plutovg
        // instead of simply adjusting the points defining the gradient
        plutovg_matrix_t canvas_transform;

        // This translates the y-up coordinate system to the y-down coordinate system used by plutovg
        plutovg_matrix_t y_down_transform = {
            .a = 1.0f,
            .b = 0.0f,
            .c = 0.0f,
            .d = -1.0f,
            .e = -x_bearing,
            .f = y_bearing,
        };

        plutovg_matrix_t root_transform = {
            .a = (float)(transform->xx) / (float)(1 << 16),
            .b = (float)(transform->yx) / (float)(1 << 16),
            .c = (float)(transform->xy) / (float)(1 << 16),
            .d = (float)(transform->yy) / (float)(1 << 16),
            .e = (float)(transform->dx) / (float)(1 << 16),
            .f = (float)(transform->dy) / (float)(1 << 16),
        };

        plutovg_matrix_multiply(&canvas_transform, &root_transform, &y_down_transform);

        FT_Vector fixed_center = paint->u.sweep_gradient.center;

        Vector2 center = {
            .x = (float)(fixed_center.x) / (float)(1 << 16),
            .y = (float)(fixed_center.y) / (float)(1 << 16),
        };

        float start_angle = (float)(paint->u.sweep_gradient.start_angle) / (float)(1 << 16) * 180.0f;
        float end_angle = (float)(paint->u.sweep_gradient.end_angle) / (float)(1 << 16) * 180.0f;

        plutovg_spread_method_t spread_method;
        switch (paint->u.radial_gradient.colorline.extend) {
        case FT_COLR_PAINT_EXTEND_PAD: {
            spread_method = PLUTOVG_SPREAD_METHOD_PAD;
        } break;

        case FT_COLR_PAINT_EXTEND_REPEAT: {
            spread_method = PLUTOVG_SPREAD_METHOD_REPEAT;
        } break;

        case FT_COLR_PAINT_EXTEND_REFLECT: {
            spread_method = PLUTOVG_SPREAD_METHOD_REFLECT;
        } break;
        }

        plutovg_canvas_save(canvas);
        plutovg_canvas_set_matrix(canvas, &canvas_transform);

        sweep_gradient(surface, canvas, center.x, center.y, start_angle, end_angle, stops, num_stops, spread_method);

        plutovg_canvas_restore(canvas);

        SDL_free(stops);
    } break;

    case FT_COLR_PAINTFORMAT_GLYPH: {
        plutovg_canvas_save(canvas);

        TEXTAPI_SetGlyphOutlineClip(font, surface, canvas, transform, paint->u.glyph.glyphID, x_bearing, y_bearing);

        FT_COLR_Paint colr_paint;
        FT_Get_Paint(font->face, paint->u.glyph.paint, &colr_paint);
        TEXTAPI_DrawCOLRV1_Glyph(font, &colr_paint, surface, canvas, transform, x_bearing, y_bearing);

        plutovg_canvas_restore(canvas);
    } break;

    case FT_COLR_PAINTFORMAT_COLR_GLYPH: {
        FT_OpaquePaint opaque_paint = {
            .p = NULL,
        };

        // root transform is not needed since it will already have been passed down from the higher level glyph
        if (FT_Get_Color_Glyph_Paint(font->face, paint->u.colr_glyph.glyphID, FT_COLOR_NO_ROOT_TRANSFORM, &opaque_paint)) {
            FT_COLR_Paint colr_paint;
            FT_Get_Paint(font->face, opaque_paint, &colr_paint);

            TEXTAPI_DrawCOLRV1_Glyph(font, &colr_paint, surface, canvas, transform, x_bearing, y_bearing);
        } else {
            return;
        }
    } break;

    case FT_COLR_PAINTFORMAT_TRANSFORM: {
        FT_Affine23 new_transform;
        FT_Affine23 paint_transform = paint->u.transform.affine;

        // The translations are unscaled in the affine23 multiplication, so they
        // need to be scaled here so they are in the right size instead of the base
        // font units
        paint_transform.dx = FT_MulFix(paint_transform.dx, transform->xx);
        paint_transform.dy = FT_MulFix(paint_transform.dy, transform->yy);

        affine23_left_multiply(&paint_transform, transform, &new_transform);

        FT_COLR_Paint colr_paint;
        FT_Get_Paint(font->face, paint->u.transform.paint, &colr_paint);
        TEXTAPI_DrawCOLRV1_Glyph(font, &colr_paint, surface, canvas, &new_transform, x_bearing, y_bearing);
    } break;

    case FT_COLR_PAINTFORMAT_TRANSLATE: {
        FT_Affine23 new_transform;
        FT_Affine23 translate_affine = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = paint->u.translate.dx,
            .yx = 0,
            .yy = 1 << 16,
            .dy = paint->u.translate.dy,
        };

        // The translations are unscaled in the affine23 multiplication, so they
        // need to be scaled here so they are in the right size instead of the base
        // font units
        translate_affine.dx = FT_MulFix(translate_affine.dx, transform->xx);
        translate_affine.dy = FT_MulFix(translate_affine.dy, transform->yy);

        affine23_left_multiply(&translate_affine, transform, &new_transform);

        FT_COLR_Paint colr_paint;
        FT_Get_Paint(font->face, paint->u.translate.paint, &colr_paint);
        TEXTAPI_DrawCOLRV1_Glyph(font, &colr_paint, surface, canvas, &new_transform, x_bearing, y_bearing);
    } break;

    case FT_COLR_PAINTFORMAT_SCALE: {
        FT_Affine23 new_transform = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = 0,
            .yx = 0,
            .yy = 1 << 16,
            .dy = 0,
        };

        // The dx and dy components need to be appropriately scaled
        // by the xx and yy components of the root transform

        FT_Affine23 translate_to_center = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = -FT_MulFix(paint->u.scale.center_x, transform->xx),
            .yx = 0,
            .yy = 1 << 16,
            .dy = -FT_MulFix(paint->u.scale.center_y, transform->yy),
        };

        FT_Affine23 scale_affine = {
            .xx = paint->u.scale.scale_x,
            .xy = 0,
            .dx = 0,
            .yx = 0,
            .yy = paint->u.scale.scale_y,
            .dy = 0,
        };

        FT_Affine23 translate_back = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = FT_MulFix(paint->u.scale.center_x, transform->xx),
            .yx = 0,
            .yy = 1 << 16,
            .dy = FT_MulFix(paint->u.scale.center_y, transform->yy),
        };

        FT_Affine23 temp1, temp2;
        affine23_left_multiply(&scale_affine, &translate_to_center, &temp1);
        affine23_left_multiply(&translate_back, &temp1, &temp2);

        affine23_left_multiply(&temp2, transform, &new_transform);

        FT_COLR_Paint colr_paint;
        FT_Get_Paint(font->face, paint->u.scale.paint, &colr_paint);
        TEXTAPI_DrawCOLRV1_Glyph(font, &colr_paint, surface, canvas, &new_transform, x_bearing, y_bearing);
    } break;

    case FT_COLR_PAINTFORMAT_ROTATE: {
        FT_Affine23 new_transform = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = 0,
            .yx = 0,
            .yy = 1 << 16,
            .dy = 0,
        };

        // The dx and dy components need to be appropriately scaled
        // by the xx and yy components of the root transform

        FT_Affine23 translate_to_center = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = -FT_MulFix(paint->u.rotate.center_x, transform->xx),
            .yx = 0,
            .yy = 1 << 16,
            .dy = -FT_MulFix(paint->u.rotate.center_y, transform->yy),
        };

        float angle = (float)(paint->u.rotate.angle) / (float)(1 << 16) * 180.0f;
        angle *= SDL_PI_F / 180.0f;

        float angle_cos = SDL_cosf(angle);
        float angle_sin = SDL_sinf(angle);

        float xx = angle_cos;
        float xy = -angle_sin;
        float yx = angle_sin;
        float yy = angle_cos;

        FT_Fixed fixed_xx = (FT_Fixed)(xx * (float)(1 << 16));
        FT_Fixed fixed_xy = (FT_Fixed)(xy * (float)(1 << 16));
        FT_Fixed fixed_yx = (FT_Fixed)(yx * (float)(1 << 16));
        FT_Fixed fixed_yy = (FT_Fixed)(yy * (float)(1 << 16));

        FT_Affine23 rotate_affine = {
            .xx = fixed_xx,
            .xy = fixed_xy,
            .dx = 0,
            .yx = fixed_yx,
            .yy = fixed_yy,
            .dy = 0,
        };

        FT_Affine23 translate_back = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = FT_MulFix(paint->u.rotate.center_x, transform->xx),
            .yx = 0,
            .yy = 1 << 16,
            .dy = FT_MulFix(paint->u.rotate.center_y, transform->yy),
        };

        FT_Affine23 temp1, temp2;
        affine23_left_multiply(&rotate_affine, &translate_to_center, &temp1);
        affine23_left_multiply(&translate_back, &temp1, &temp2);

        affine23_left_multiply(&temp2, transform, &new_transform);

        FT_COLR_Paint colr_paint;
        FT_Get_Paint(font->face, paint->u.rotate.paint, &colr_paint);
        TEXTAPI_DrawCOLRV1_Glyph(font, &colr_paint, surface, canvas, &new_transform, x_bearing, y_bearing);
    } break;

    case FT_COLR_PAINTFORMAT_SKEW: {
        FT_Affine23 new_transform = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = 0,
            .yx = 0,
            .yy = 1 << 16,
            .dy = 0,
        };

        // The dx and dy components need to be appropriately scaled
        // by the xx and yy components of the root transform

        FT_Affine23 translate_to_center = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = -FT_MulFix(paint->u.skew.center_x, transform->xx),
            .yx = 0,
            .yy = 1 << 16,
            .dy = -FT_MulFix(paint->u.skew.center_y, transform->yy),
        };

        float skew_x_angle = (float)(paint->u.skew.x_skew_angle) / (float)(1 << 16) * 180.0f;
        skew_x_angle *= SDL_PI_F / 180.0f;

        float skew_y_angle = (float)(paint->u.skew.y_skew_angle) / (float)(1 << 16) * 180.0f;
        skew_y_angle *= SDL_PI_F / 180.0f;

        float xy = -SDL_tanf(skew_x_angle);
        float yx = SDL_tanf(skew_y_angle);

        FT_Fixed fixed_xy = (FT_Fixed)(xy * (float)(1 << 16));
        FT_Fixed fixed_yx = (FT_Fixed)(yx * (float)(1 << 16));

        FT_Affine23 skew_affine = {
            .xx = 1 << 16,
            .xy = fixed_xy,
            .dx = 0,
            .yx = fixed_yx,
            .yy = 1 << 16,
            .dy = 0,
        };

        FT_Affine23 translate_back = {
            .xx = 1 << 16,
            .xy = 0,
            .dx = FT_MulFix(paint->u.skew.center_x, transform->xx),
            .yx = 0,
            .yy = 1 << 16,
            .dy = FT_MulFix(paint->u.skew.center_y, transform->yy),
        };

        FT_Affine23 temp1, temp2;
        affine23_left_multiply(&skew_affine, &translate_to_center, &temp1);
        affine23_left_multiply(&translate_back, &temp1, &temp2);

        affine23_left_multiply(&temp2, transform, &new_transform);

        FT_COLR_Paint colr_paint;
        FT_Get_Paint(font->face, paint->u.skew.paint, &colr_paint);
        TEXTAPI_DrawCOLRV1_Glyph(font, &colr_paint, surface, canvas, &new_transform, x_bearing, y_bearing);
    } break;

    case FT_COLR_PAINTFORMAT_COMPOSITE: {
        // The way the compositing is handled needs to be updated later at some point
        // look at the way it is described in the basic overview of the rendering algorithm here:
        // https://learn.microsoft.com/en-us/typography/opentype/spec/colr#colr-version-1-rendering-algorithm

        plutovg_operator_t operator = PLUTOVG_OPERATOR_SRC_OVER;

        switch (paint->u.composite.composite_mode) {
        case FT_COLR_COMPOSITE_CLEAR: {
            operator = PLUTOVG_OPERATOR_CLEAR;
        } break;

        case FT_COLR_COMPOSITE_SRC: {
            operator = PLUTOVG_OPERATOR_SRC;
        } break;

        case FT_COLR_COMPOSITE_DEST: {
            operator = PLUTOVG_OPERATOR_DST;
        } break;

        case FT_COLR_COMPOSITE_SRC_OVER: {
            operator = PLUTOVG_OPERATOR_SRC_OVER;
        } break;

        case FT_COLR_COMPOSITE_DEST_OVER: {
            operator = PLUTOVG_OPERATOR_DST_OVER;
        } break;

        case FT_COLR_COMPOSITE_SRC_IN: {
            operator = PLUTOVG_OPERATOR_SRC_IN;
        } break;

        case FT_COLR_COMPOSITE_DEST_IN: {
            operator = PLUTOVG_OPERATOR_DST_IN;
        } break;

        case FT_COLR_COMPOSITE_SRC_OUT: {
            operator = PLUTOVG_OPERATOR_SRC_OUT;
        } break;

        case FT_COLR_COMPOSITE_DEST_OUT: {
            operator = PLUTOVG_OPERATOR_DST_OUT;
        } break;

        case FT_COLR_COMPOSITE_SRC_ATOP: {
            operator = PLUTOVG_OPERATOR_SRC_ATOP;
        } break;

        case FT_COLR_COMPOSITE_DEST_ATOP: {
            operator = PLUTOVG_OPERATOR_DST_ATOP;
        } break;

        case FT_COLR_COMPOSITE_XOR: {
            operator = PLUTOVG_OPERATOR_XOR;
        } break;

            // Note: In the future it might be possible for me to implement the blending modes manually

        case FT_COLR_COMPOSITE_PLUS: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_PLUS");
        } break;

        case FT_COLR_COMPOSITE_SCREEN: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_SCREEN");
        } break;

        case FT_COLR_COMPOSITE_OVERLAY: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_OVERLAY");
        } break;

        case FT_COLR_COMPOSITE_DARKEN: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_DARKEN");
        } break;

        case FT_COLR_COMPOSITE_LIGHTEN: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_LIGHTEN");
        } break;

        case FT_COLR_COMPOSITE_COLOR_DODGE: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_COLOR_DODGE");
        } break;

        case FT_COLR_COMPOSITE_COLOR_BURN: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_COLOR_BURN");
        } break;

        case FT_COLR_COMPOSITE_HARD_LIGHT: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_HARD_LIGHT");
        } break;

        case FT_COLR_COMPOSITE_SOFT_LIGHT: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_SOFT_LIGHT");
        } break;

        case FT_COLR_COMPOSITE_DIFFERENCE: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_DIFFERENCE");
        } break;

        case FT_COLR_COMPOSITE_EXCLUSION: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_EXCLUSION");
        } break;

        case FT_COLR_COMPOSITE_MULTIPLY: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_MULTIPLY");
        } break;

        case FT_COLR_COMPOSITE_HSL_HUE: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_HSL_HUE");
        } break;

        case FT_COLR_COMPOSITE_HSL_SATURATION: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_HSL_SATURATION");
        } break;

        case FT_COLR_COMPOSITE_HSL_COLOR: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_HSL_COLOR");
        } break;

        case FT_COLR_COMPOSITE_HSL_LUMINOSITY: {
            // Currently unsupported by plutovg
            SDL_Log("TEXTAPI: COLRV1 Unsupported blend mode: FT_COLR_COMPOSITE_HSL_LUMINOSITY");
        } break;

        default: {
            // The spec states that an unrecognized value should use clear compositing
            operator = PLUTOVG_OPERATOR_CLEAR;
        } break;
        }

        plutovg_surface_t* composite_surface = plutovg_surface_create(plutovg_surface_get_width(surface), plutovg_surface_get_height(surface));
        plutovg_canvas_t* composite_canvas = plutovg_canvas_create(composite_surface);
        plutovg_canvas_set_operator(composite_canvas, operator);

        FT_COLR_Paint colr_paint;
        FT_Get_Paint(font->face, paint->u.composite.backdrop_paint, &colr_paint);
        TEXTAPI_DrawCOLRV1_Glyph(font, &colr_paint, composite_surface, composite_canvas, transform, x_bearing, y_bearing);

        FT_Get_Paint(font->face, paint->u.composite.source_paint, &colr_paint);
        TEXTAPI_DrawCOLRV1_Glyph(font, &colr_paint, composite_surface, composite_canvas, transform, x_bearing, y_bearing);

        plutovg_canvas_set_texture(canvas, composite_surface, PLUTOVG_TEXTURE_TYPE_PLAIN, 1, NULL);
        plutovg_canvas_paint(canvas);

        plutovg_canvas_destroy(composite_canvas);
        plutovg_surface_destroy(composite_surface);
    } break;

    case FT_COLR_PAINTFORMAT_UNSUPPORTED: {
        SDL_Log("Unsupported paint format.");
    } break;
    }
}

static inline TEXTAPI_Glyph* TEXTAPI_GetGlyph(TEXTAPI_Font* font, Uint32 glyphID) {
    TEXTAPI_Glyph* glyph = HASH_MAP_UINT32_GET_PTR(font->glyphHashmap, glyphID);

    TEXTAPI_PixelBuffer pixbuf = {0};
    TransferContextData transferData;

    int bitmap_left = 0;
    int bitmap_top = 0;

    if (glyph == NULL) {
        FT_OpaquePaint paint = {
            .p = NULL,
        };
        if (FT_Get_Color_Glyph_Paint(font->face, glyphID, FT_COLOR_INCLUDE_ROOT_TRANSFORM, &paint)) {
            FT_Error error = FT_Load_Glyph(font->face, glyphID, FT_LOAD_DEFAULT);

            FT_COLR_Paint root_paint_glyph;
            if (FT_Get_Paint(font->face, paint, &root_paint_glyph)) {
                Uint32 surface_width = font->face->glyph->metrics.width >> 6;
                Uint32 surface_height = font->face->glyph->metrics.height >> 6;

                if (surface_width == 0) {
                    surface_width = FT_MulFix(font->face->bbox.xMax, font->face->size->metrics.x_scale) >> 6;
                }
                if (surface_height == 0) {
                    surface_height = (float)(font->face->size->metrics.height) / (float)(1 << 6);
                }

                float x_bearing = (float)(font->face->glyph->metrics.horiBearingX) / (float)(1 << 6);
                float y_bearing = (float)(font->face->glyph->metrics.horiBearingY) / (float)(1 << 6);

                if (y_bearing == 0) {
                    y_bearing = (float)(font->face->size->metrics.ascender) / (float)(1 << 6);
                }

                bitmap_left = (int)(x_bearing);
                bitmap_top = (int)(y_bearing);

                // Make sure the surface has enough space to account for the left bearing of the glyph
                surface_width += bitmap_left;

                plutovg_surface_t* surface = plutovg_surface_create(surface_width, surface_height);
                plutovg_canvas_t* canvas = plutovg_canvas_create(surface);

                // Initialize identity transform
                FT_Affine23 root_transform = {
                    .xx = 1 << 16,
                    .xy = 0,
                    .dx = 0,
                    .yy = 1 << 16,
                    .yx = 0,
                    .dy = 0,
                };

                // TEXTAPI_TestCOLRV1_Glyph(font, &root_paint_glyph, surface_width, surface_height);
                TEXTAPI_DrawCOLRV1_Glyph(font, &root_paint_glyph, surface, canvas, &root_transform, x_bearing, y_bearing);

                pixbuf.width = surface_width;
                pixbuf.height = surface_height;
                pixbuf.pitch = 4 * pixbuf.width;

                transferData = GPUTransferContextAcquireStagingBuffer(&font->context->transferContext, pixbuf.pitch * pixbuf.height);
                pixbuf.pixels = transferData.buffer;

                TEXTAPI_CopyPlutoVGSurfaceToPixelBuffer(&pixbuf, surface);

                plutovg_canvas_destroy(canvas);
                plutovg_surface_destroy(surface);
            }
        } else {

            FT_Error error = FT_Load_Glyph(font->face, glyphID, FT_LOAD_DEFAULT | FT_LOAD_COLOR);

            error = FT_Render_Glyph(font->face->glyph, FT_RENDER_MODE_NORMAL);

            bitmap_left = font->face->glyph->bitmap_left;
            bitmap_top = font->face->glyph->bitmap_top;

            pixbuf.width = font->face->glyph->bitmap.width;
            pixbuf.height = font->face->glyph->bitmap.rows;
            pixbuf.pitch = 4 * pixbuf.width;

            transferData = GPUTransferContextAcquireStagingBuffer(&font->context->transferContext, pixbuf.pitch * pixbuf.height);
            pixbuf.pixels = transferData.buffer;

            TEXTAPI_DrawBitmap(&pixbuf, &font->face->glyph->bitmap, 0, 0);
        }

        TEXTAPI_TextureAtlas* atlas = &(TEXTAPI_TextureAtlas){
            .atlas = NULL,
            .currLineMaxHeight = 0,
            .x = 0,
            .y = 0,
        };

        if (pixbuf.width != 0 && pixbuf.height != 0) {
            atlas = &font->atlasArray.arr[font->atlasArray.len - 1];
            if (atlas->x + pixbuf.width > TEXTURE_ATLAS_WIDTH) {
                atlas->x = 0;
                // The +1 is to add a pixel space between glyphs to help prevent bilinear filtering
                // from spilling over into surrounding glyphs.
                atlas->y += atlas->currLineMaxHeight + 1;
                atlas->currLineMaxHeight = 0;
            }

            if (atlas->y + pixbuf.height > TEXTURE_ATLAS_HEIGHT) {
                GPUTexture* newAtlas = GPUTexture_create(
                    font->context->device,
                    &(SDL_GPUTextureCreateInfo){
                        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
                        .width = TEXTURE_ATLAS_WIDTH,
                        .height = TEXTURE_ATLAS_HEIGHT,
                        .layer_count_or_depth = 1,
                        .num_levels = 1,
                        .props = 0,
                    });
                if (newAtlas == NULL) {
                    SDL_Log("Failed to create new texture atlas for font.");
                    return NULL;
                }

                DYNAMIC_ARRAY_APPEND(font->atlasArray, ((TEXTAPI_TextureAtlas){.atlas = newAtlas, .x = 0, .y = 0, .currLineMaxHeight = 0}));

                atlas = &font->atlasArray.arr[font->atlasArray.len - 1];
            }

            // Cycling must be false because only a portion of the texture is being updated, meaning
            // that cycling to the next buffer in the ring would write the new glyphs but leave out all of
            // the data in the already bound texture
            GPUTransferContextUploadTexture(
                &font->context->transferContext,
                atlas->atlas,
                transferData,
                &(TransferContextTextureUploadInfo){
                    .src_pixels_per_row = pixbuf.width,
                    .src_rows_per_layer = pixbuf.height,
                    .mip_level = 0,
                    .layer = 0,
                    .x = atlas->x,
                    .y = atlas->y,
                    .z = 0,
                    .w = pixbuf.width,
                    .h = pixbuf.height,
                    .d = 0,
                },
                false);

            SDL_GPUFence* fence;
            GPUTransferContextSubmit(&font->context->transferContext, &fence);
            SDL_WaitForGPUFences(font->context->device, true, (SDL_GPUFence*[]){fence}, 1);
            SDL_ReleaseGPUFence(font->context->device, fence);
        }

        HASH_MAP_UINT32_PUT(
            font->glyphHashmap,
            glyphID,
            ((TEXTAPI_Glyph){
                .textureIndex = font->atlasArray.len - 1,
                .width = pixbuf.width,
                .height = pixbuf.height,
                .offsetX = atlas->x,
                .offsetY = atlas->y,
                .bitmap_left = bitmap_left,
                .bitmap_top = bitmap_top,
                .glyphIndex = glyphID,
                .advanceX = font->face->glyph->advance.x,
            }));

        // The +1 is to add a pixel space between glyphs to help prevent bilinear filtering
        // from spilling over into surrounding glyphs.
        atlas->x += pixbuf.width + 1;
        if (atlas->currLineMaxHeight < pixbuf.height) {
            atlas->currLineMaxHeight = pixbuf.height;
        }

        glyph = HASH_MAP_UINT32_GET_PTR(font->glyphHashmap, glyphID);
        return glyph;
    } else {
        return glyph;
    }
}

TEXTAPI_Context* TEXTAPI_CreateContext(SDL_GPUDevice* device) {
    TEXTAPI_Context* context = SDL_malloc(sizeof(TEXTAPI_Context));
    if (context == NULL) {
        SDL_Log("Failed to allocate memory for TEXTAPI_Context: %s", SDL_GetError());
        return NULL;
    }

    FT_Error error = FT_Init_FreeType(&context->library);
    if (error) {
        SDL_Log("Failed to initialize TEXTAPI");
        return NULL;
    }

    context->device = device;

    if (!GPUTransferContextCreate(&context->transferContext, context->device, BASE_TRANSFER_CONTEXT_SIZE)) {
        SDL_Log("Failed to create GPUTransferContext for TEXTAPI_Context.");
        return NULL;
    }

    if (FT_Property_Set(context->library, "ot-svg", "svg-hooks", &plutosvg_ft_hooks)) {
        SDL_Log("Failed to set plutosvg hooks for freetype rendering.");
        return NULL;
    }

    return context;
}

void TEXTAPI_DestroyContext(TEXTAPI_Context* context) {
    GPUTransferContextDestroy(&context->transferContext);
    FT_Done_FreeType(context->library);
    SDL_free(context);
}

TEXTAPI_Font* TEXTAPI_LoadFont(TEXTAPI_Context* context, const char* path, uint32_t len, float pt_size, uint32_t hdpi, uint32_t vdpi) {
    TEXTAPI_Font* font = SDL_malloc(sizeof(TEXTAPI_Font));
    if (font == NULL) {
        SDL_Log("Failed to allocate memory for TEXTAPI_Font: %s", SDL_GetError());
        return NULL;
    }

    char* file_path = NULL;
    if (len == 0) {
        file_path = (char*)path;
    } else {
        file_path = SDL_malloc((len + 1) * sizeof(char));
        if (file_path == NULL) {
            SDL_Log("Failed to allocate memory for file_path string: %s", SDL_GetError());
            SDL_free(font);
            return NULL;
        }
        SDL_memcpy(file_path, path, len * sizeof(char));
        file_path[len] = '\0';
    }

    FT_Error error = FT_New_Face(context->library, file_path, 0, &font->face);
    if (error == FT_Err_Unknown_File_Format) {
        SDL_Log("Font file format is unsupported.");
        SDL_free(font);
        len > 0 ? SDL_free(file_path) : 0;
        return NULL;
    } else if (error) {
        SDL_Log("Failed to open font file.");
        SDL_free(font);
        len > 0 ? SDL_free(file_path) : 0;
        return NULL;
    }

    if (FT_IS_SCALABLE(font->face)) {
        error = FT_Set_Char_Size(font->face, 0, SDL_lroundf(pt_size * 64.0f), hdpi, vdpi);
        if (error) {
            SDL_Log("Failed to set font char size.");
            SDL_free(font);
            len > 0 ? SDL_free(file_path) : 0;
            return NULL;
        }
    } else if (FT_HAS_FIXED_SIZES(font->face)) {
        FT_Pos targetPPEM = SDL_lroundf(pt_size * 64.0f);
        int target_index = font->face->num_fixed_sizes - 1;
        for (int i = font->face->num_fixed_sizes - 1; i >= 0; i--) {
            if (font->face->available_sizes[i].y_ppem > targetPPEM) {
                target_index = i;
            }
        }

        error = FT_Select_Size(font->face, target_index);
        if (error) {
            SDL_Log("Failed to select strike size");
            SDL_free(font);
            len > 0 ? SDL_free(file_path) : 0;
            return NULL;
        }
    } else {
        SDL_Log("Failed to select char sie or strike size.");
        SDL_free(font);
        len > 0 ? SDL_free(file_path) : 0;
        return NULL;
    }

    if (len > 0) {
        SDL_free(file_path);
    }

    HASH_MAP_UINT32_INIT(font->glyphHashmap);
    DYNAMIC_ARRAY_INIT(font->atlasArray);

    font->context = context;

    GPUTexture* initialAtlas = GPUTexture_create(
        font->context->device,
        &(SDL_GPUTextureCreateInfo){
            .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = TEXTURE_ATLAS_WIDTH,
            .height = TEXTURE_ATLAS_HEIGHT,
            .layer_count_or_depth = 1,
            .num_levels = 1,
            .props = 0,
        });

    if (initialAtlas == NULL) {
        SDL_Log("Failed to create initial atlas for TEXTAPI_Font.");
        SDL_free(font);
        len > 0 ? SDL_free(file_path) : 0;
        return NULL;
    }

    DYNAMIC_ARRAY_APPEND(font->atlasArray, ((TEXTAPI_TextureAtlas){.atlas = initialAtlas, .x = 0, .y = 0, .currLineMaxHeight = 0}));

    font->hb_blob = hb_blob_create_from_file(file_path);
    font->hb_face = hb_face_create(font->hb_blob, 0);
    font->hb_font = hb_font_create(font->hb_face);

    // pixel_size = pt_size * (DPI / 72)
    int pt_pixel_size_x = SDL_lroundf(pt_size * hdpi / 72.0f);
    int pt_pixel_size_y = SDL_lroundf(pt_size * vdpi / 72.0f);
    // Multiply by 64 to match the freetype format of reserving 6 bits for a fixed point fraction representation
    hb_font_set_scale(font->hb_font, pt_pixel_size_x * 64, pt_pixel_size_y * 64);

    font->pt_size = pt_size;
    font->hdpi = hdpi;
    font->vdpi = vdpi;

    DYNAMIC_ARRAY_INIT(font->fallbackFonts);

    return font;
}

bool TEXTAPI_AddFallbackFont(TEXTAPI_Font* font, const char* path, uint32_t len) {
    TEXTAPI_Font* fallbackFont = TEXTAPI_LoadFont(font->context, path, len, font->pt_size, font->hdpi, font->vdpi);
    if (fallbackFont == NULL) {
        return false;
    }

    DYNAMIC_ARRAY_APPEND(font->fallbackFonts, fallbackFont);

    return true;
}

void TEXTAPI_ClearFallbackFonts(TEXTAPI_Font* font) {
    for (unsigned int i = 0; i < font->fallbackFonts.len; i++) {
        TEXTAPI_CloseFont(font->fallbackFonts.arr[i]);
    }
    DYNAMIC_ARRAY_FREE(font->fallbackFonts);
}

void TEXTAPI_CloseFont(TEXTAPI_Font* font) {
    for (size_t i = 0; i < font->atlasArray.len; i++) {
        GPUTexture_unref(font->atlasArray.arr[i].atlas);
    }
    DYNAMIC_ARRAY_FREE(font->atlasArray);

    HASH_MAP_UINT32_FREE(font->glyphHashmap);
    FT_Done_Face(font->face);

    hb_font_destroy(font->hb_font);
    hb_face_destroy(font->hb_face);
    hb_blob_destroy(font->hb_blob);

    for (size_t i = 0; i < font->fallbackFonts.len; i++) {
        TEXTAPI_CloseFont(font->fallbackFonts.arr[i]);
    }
    DYNAMIC_ARRAY_FREE(font->fallbackFonts);

    SDL_free(font);
}

TEXTAPI_PixelBuffer* TEXTAPI_CreatePixelBuffer(Uint32 width, Uint32 height) {
    TEXTAPI_PixelBuffer* pixbuf = SDL_malloc(sizeof(TEXTAPI_PixelBuffer));
    if (pixbuf == NULL) {
        SDL_Log("Failed to allocate memory for TEXTAPI_PixelBuffer.");
        return NULL;
    }

    pixbuf->width = width;
    pixbuf->height = height;

    const Uint32 texelWidth = 4 * sizeof(uint8_t);
    pixbuf->pitch = pixbuf->width * texelWidth;
    pixbuf->pixels = SDL_malloc(pixbuf->height * pixbuf->pitch);
    if (pixbuf->pixels == NULL) {
        SDL_Log("Failed to allocate memory for TEXTAPI_PixelBuffer internal buffer.");
        SDL_free(pixbuf);
        return NULL;
    }

    return pixbuf;
}

void TEXTAPI_DestroyPixelBuffer(TEXTAPI_PixelBuffer* pixbuf) {
    SDL_free(pixbuf->pixels);
    SDL_free(pixbuf);
}

TEXTAPI_RenderInfo* TEXTAPI_GenRenderInfoFromString(TEXTAPI_Font* font, RenderColor* baseColor, const char* string, uint32_t len) {
    if (len == 0) {
        len = SDL_strlen(string);
    }

    TEXTAPI_RenderInfo* renderInfo = SDL_malloc(sizeof(TEXTAPI_RenderInfo));
    if (renderInfo == NULL) {
        SDL_Log("Failed to allocate memory for TEXTAPI_RenderInfo: %s", SDL_GetError());
        return NULL;
    }

    TEXTAPI_AtlasSequenceArray infoArray;
    DYNAMIC_ARRAY_INIT(infoArray);

    Uint32 textWidth = 0;
    Uint32 textHeight = 0;
    Uint32 tempTextWidth = 0;

    Uint32 lineCount = 0;

    const char* string_copy = &string[len];
    const char* string_copy_copy = string_copy;

    size_t byte_start = len;
    size_t byte_end = len;

    while (true) {
        Uint32 code = SDL_StepBackUTF8(string, &string_copy);
        size_t codeWidth = (size_t)(string_copy_copy - string_copy);
        byte_start -= codeWidth;

        if (code == '\n' || string_copy == string) {
            size_t true_byte_start = 0;
            if (code == '\n') {
                true_byte_start = byte_start + 1;
            }

            hb_buffer_t* buff = hb_buffer_create();
            hb_buffer_add_utf8(buff, &string[true_byte_start], byte_end - true_byte_start, 0, -1);
            hb_buffer_set_direction(buff, HB_DIRECTION_LTR);
            hb_buffer_set_script(buff, HB_SCRIPT_LATIN);
            hb_buffer_set_language(buff, hb_language_from_string("en", -1));

            hb_shape(font->hb_font, buff, NULL, 0);

            unsigned int glyph_count = hb_buffer_get_length(buff);
            hb_glyph_info_t* glyph_info = hb_buffer_get_glyph_infos(buff, NULL);
            hb_glyph_position_t* glyph_pos = hb_buffer_get_glyph_positions(buff, NULL);

            int64_t pen_x = 0;
            int64_t pen_y = textHeight;

            for (unsigned int i = 0; i < glyph_count; i++) {
                hb_glyph_info_t* new_glyph_info = glyph_info;
                hb_glyph_position_t* new_glyph_pos = glyph_pos;
                hb_buffer_t* subBuffer = NULL;

                TEXTAPI_Font* curr_font = font;

                uint32_t subGlyphIndexStart = i;
                uint32_t subGlyphIndexEnd = i + 1;

                if (glyph_info[i].codepoint == 0 && font->fallbackFonts.len > 0) {
                    uint32_t subTextStart = true_byte_start + glyph_info[i].cluster;
                    uint32_t subTextEnd = len;

                    uint32_t finalClusterValue = glyph_info[i].cluster;
                    unsigned int final_i_index = glyph_count > 0 ? glyph_count - 1 : 0;
                    for (unsigned int j = i + 1; j < glyph_count; j++) {
                        if (glyph_info[j].cluster > finalClusterValue) {
                            finalClusterValue = glyph_info[j].cluster;
                            subTextEnd = true_byte_start + finalClusterValue;
                            // The -1 is to account for the automatic addition to i at the end of the loop
                            final_i_index = j - 1;
                            break;
                        }
                    }

                    i = final_i_index;

                    subBuffer = hb_buffer_create();
                    hb_buffer_add_utf8(subBuffer, &string[subTextStart], subTextEnd - subTextStart, 0, -1);
                    hb_buffer_set_direction(subBuffer, HB_DIRECTION_LTR);
                    hb_buffer_set_script(subBuffer, HB_SCRIPT_LATIN);
                    hb_buffer_set_language(subBuffer, hb_language_from_string("en", -1));

                    hb_shape(font->fallbackFonts.arr[0]->hb_font, subBuffer, NULL, 0);

                    unsigned int sub_buffer_glyph_count = hb_buffer_get_length(subBuffer);
                    new_glyph_info = hb_buffer_get_glyph_infos(subBuffer, NULL);
                    new_glyph_pos = hb_buffer_get_glyph_positions(subBuffer, NULL);

                    subGlyphIndexStart = 0;
                    subGlyphIndexEnd = sub_buffer_glyph_count;

                    curr_font = font->fallbackFonts.arr[0];
                }

                for (unsigned int j = subGlyphIndexStart; j < subGlyphIndexEnd; j++) {
                    tempTextWidth += new_glyph_pos[j].x_advance >> 6;

                    TEXTAPI_Glyph* glyph = TEXTAPI_GetGlyph(curr_font, new_glyph_info[j].codepoint);

                    if (glyph->width == 0 || glyph->height == 0) {
                        pen_x += new_glyph_pos[j].x_advance >> 6;
                        continue;
                    }

                    TEXTAPI_AtlasSequence* curr_sequence = NULL;
                    for (unsigned int k = 0; k < infoArray.len; k++) {
                        if (curr_font->atlasArray.arr[glyph->textureIndex].atlas == infoArray.arr[k].atlas) {
                            curr_sequence = &infoArray.arr[k];
                        }
                    }

                    if (curr_sequence == NULL) {
                        TEXTAPI_AtlasSequence sequence;
                        sequence.atlas = curr_font->atlasArray.arr[glyph->textureIndex].atlas;
                        sequence.imageType = TEXTAPI_SEQUENCE_IMAGE_TYPE_ALPHA_ONLY; // Add the color type later on
                        DYNAMIC_ARRAY_INIT(sequence.vertices);
                        DYNAMIC_ARRAY_INIT(sequence.indices);
                        DYNAMIC_ARRAY_APPEND(infoArray, sequence);
                        curr_sequence = &infoArray.arr[infoArray.len - 1];
                    }

                    int startVertexIndex = curr_sequence->vertices.len;

                    int glyph_pen_offset_x = (new_glyph_pos[j].x_offset >> 6) + glyph->bitmap_left;
                    int glyph_pen_offset_y = (new_glyph_pos[j].y_offset >> 6) + (glyph->bitmap_top - glyph->height);

                    TEXTAPI_Vertex bottomLeftCorner;
                    bottomLeftCorner.pos.x = pen_x + glyph_pen_offset_x;
                    bottomLeftCorner.pos.y = pen_y + glyph_pen_offset_y;
                    bottomLeftCorner.tex.u = (float)(glyph->offsetX) / (float)(TEXTURE_ATLAS_WIDTH);
                    bottomLeftCorner.tex.v = (float)(glyph->offsetY + glyph->height) / (float)(TEXTURE_ATLAS_HEIGHT);
                    bottomLeftCorner.color = *baseColor;

                    DYNAMIC_ARRAY_APPEND(curr_sequence->vertices, bottomLeftCorner);

                    TEXTAPI_Vertex bottomRightCorner;
                    bottomRightCorner.pos.x = pen_x + glyph->width + glyph_pen_offset_x;
                    bottomRightCorner.pos.y = pen_y + glyph_pen_offset_y;
                    bottomRightCorner.tex.u = (float)(glyph->offsetX + glyph->width) / (float)(TEXTURE_ATLAS_WIDTH);
                    bottomRightCorner.tex.v = (float)(glyph->offsetY + glyph->height) / (float)(TEXTURE_ATLAS_HEIGHT);
                    bottomRightCorner.color = *baseColor;

                    DYNAMIC_ARRAY_APPEND(curr_sequence->vertices, bottomRightCorner);

                    TEXTAPI_Vertex topLeftCorner;
                    topLeftCorner.pos.x = pen_x + glyph_pen_offset_x;
                    topLeftCorner.pos.y = pen_y + glyph->height + glyph_pen_offset_y;
                    topLeftCorner.tex.u = (float)(glyph->offsetX) / (float)(TEXTURE_ATLAS_WIDTH);
                    topLeftCorner.tex.v = (float)(glyph->offsetY) / (float)(TEXTURE_ATLAS_HEIGHT);
                    topLeftCorner.color = *baseColor;

                    DYNAMIC_ARRAY_APPEND(curr_sequence->vertices, topLeftCorner);

                    TEXTAPI_Vertex topRightCorner;
                    topRightCorner.pos.x = pen_x + glyph->width + glyph_pen_offset_x;
                    topRightCorner.pos.y = pen_y + glyph->height + glyph_pen_offset_y;
                    topRightCorner.tex.u = (float)(glyph->offsetX + glyph->width) / (float)(TEXTURE_ATLAS_WIDTH);
                    topRightCorner.tex.v = (float)(glyph->offsetY) / (float)(TEXTURE_ATLAS_HEIGHT);
                    topRightCorner.color = *baseColor;

                    DYNAMIC_ARRAY_APPEND(curr_sequence->vertices, topRightCorner);

                    DYNAMIC_ARRAY_INSERT_ARRAY(
                        curr_sequence->indices,
                        ((TEXTAPI_IndexArray){
                            .arr = (int[]){
                                // Left Triangle (counter clockwise)
                                startVertexIndex, startVertexIndex + 1, startVertexIndex + 2,
                                // Right Triangle (counter clockwise)
                                startVertexIndex + 1, startVertexIndex + 3, startVertexIndex + 2},
                            .len = 6,
                            .capacity = 0,
                        }),
                        curr_sequence->indices.len);

                    pen_x += new_glyph_pos[j].x_advance >> 6;
                }

                if (subBuffer != NULL) {
                    hb_buffer_destroy(subBuffer);
                }
            }

            if (tempTextWidth > textWidth) {
                textWidth = tempTextWidth;
            }

            tempTextWidth = 0;
            lineCount++;

            hb_buffer_destroy(buff);

            byte_end = byte_start;

            textHeight += font->face->size->metrics.height >> 6;
        }

        string_copy_copy = string_copy;

        if (string_copy == string) {
            break;
        }
    }

    renderInfo->text_width = textWidth;
    renderInfo->text_height = textHeight;
    renderInfo->line_count = lineCount;

    renderInfo->info = infoArray;

    return renderInfo;
}

void TEXTAPI_FreeRenderInfo(TEXTAPI_RenderInfo* info) {
    for (size_t i = 0; i < info->info.len; i++) {
        DYNAMIC_ARRAY_FREE(info->info.arr[i].vertices);
        DYNAMIC_ARRAY_FREE(info->info.arr[i].indices);
    }
    DYNAMIC_ARRAY_FREE(info->info);
    SDL_free(info);
}

uint32_t TEXTAPI_MeasureText(TEXTAPI_Font* font, const char* string, uint32_t len, uint32_t* width, uint32_t* height) {
    if (len == 0) {
        len = SDL_strlen(string);
    }

    uint32_t lineCount = 1;

    *width = 0;
    *height = 0;

    Uint32 textWidth = 0;
    Uint32 textHeight = 0;
    Uint32 tempTextWidth = 0;

    const char* string_copy = string;
    size_t psLen = len;
    size_t psLenCopy = psLen;

    size_t byte_start = 0;
    size_t byte_end = 0;

    while (true) {
        Uint32 code = SDL_StepUTF8(&string_copy, &psLen);
        Uint32 codeWidth = (psLenCopy - psLen);
        psLenCopy = psLen;

        if (code == '\n' || code == 0) {
            textHeight += font->face->size->metrics.height >> 6;

            hb_buffer_t* buff = hb_buffer_create();
            hb_buffer_add_utf8(buff, &string[byte_start], byte_end - byte_start, 0, -1);
            hb_buffer_set_direction(buff, HB_DIRECTION_LTR);
            hb_buffer_set_script(buff, HB_SCRIPT_LATIN);
            hb_buffer_set_language(buff, hb_language_from_string("en", -1));

            hb_shape(font->hb_font, buff, NULL, 0);

            unsigned int glyph_count = hb_buffer_get_length(buff);
            hb_glyph_info_t* glyph_info = hb_buffer_get_glyph_infos(buff, NULL);
            hb_glyph_position_t* glyph_pos = hb_buffer_get_glyph_positions(buff, NULL);

            for (unsigned int i = 0; i < glyph_count; i++) {
                hb_glyph_info_t* new_glyph_info = glyph_info;
                hb_glyph_position_t* new_glyph_pos = glyph_pos;
                hb_buffer_t* subBuffer = NULL;

                uint32_t subGlyphIndexStart = i;
                uint32_t subGlyphIndexEnd = i + 1;

                if (glyph_info[i].codepoint == 0 && font->fallbackFonts.len > 0) {
                    uint32_t subTextStart = byte_start + glyph_info[i].cluster;
                    uint32_t subTextEnd = len;

                    uint32_t finalClusterValue = glyph_info[i].cluster;
                    unsigned int final_i_index = glyph_count > 0 ? glyph_count - 1 : 0;
                    for (unsigned int j = i + 1; j < glyph_count; j++) {
                        if (glyph_info[j].cluster > finalClusterValue) {
                            finalClusterValue = glyph_info[j].cluster;
                            subTextEnd = byte_start + finalClusterValue;
                            // The -1 is to account for the automatic addition to i at the end of the loop
                            final_i_index = j - 1;
                            break;
                        }
                    }

                    i = final_i_index;

                    subBuffer = hb_buffer_create();
                    hb_buffer_add_utf8(subBuffer, &string[subTextStart], subTextEnd - subTextStart, 0, -1);
                    hb_buffer_set_direction(subBuffer, HB_DIRECTION_LTR);
                    hb_buffer_set_script(subBuffer, HB_SCRIPT_LATIN);
                    hb_buffer_set_language(subBuffer, hb_language_from_string("en", -1));

                    hb_shape(font->fallbackFonts.arr[0]->hb_font, subBuffer, NULL, 0);

                    unsigned int sub_buffer_glyph_count = hb_buffer_get_length(subBuffer);
                    new_glyph_info = hb_buffer_get_glyph_infos(subBuffer, NULL);
                    new_glyph_pos = hb_buffer_get_glyph_positions(subBuffer, NULL);

                    subGlyphIndexStart = 0;
                    subGlyphIndexEnd = sub_buffer_glyph_count;
                }

                for (unsigned int j = subGlyphIndexStart; j < subGlyphIndexEnd; j++) {
                    tempTextWidth += new_glyph_pos[j].x_advance >> 6;
                }

                if (subBuffer != NULL) {
                    hb_buffer_destroy(subBuffer);
                }
            }

            if (tempTextWidth > textWidth) {
                textWidth = tempTextWidth;
            }

            tempTextWidth = 0;
            lineCount++;

            hb_buffer_destroy(buff);

            byte_start = byte_end + codeWidth;
        }

        byte_end += codeWidth;

        if (code == 0) {
            break;
        }
    }

    *width = textWidth;
    *height = textHeight;

    return lineCount;
}

long TEXTAPI_GetFontHeight(TEXTAPI_Font* font) {
    return font->face->size->metrics.height >> 6;
}

long TEXTAPI_GetFontAscender(TEXTAPI_Font* font) {
    return font->face->size->metrics.ascender >> 6;
}

long TEXTAPI_GetFontDescender(TEXTAPI_Font* font) {
    return font->face->size->metrics.descender >> 6;
}