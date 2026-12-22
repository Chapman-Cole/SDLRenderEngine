#include "TextAPI.h"
#include "GPUTexture.h"
#include "GPUTransferContext.h"
#include "HashMap.h"
#include "freetype2/ft2build.h"
#include "harfbuzz/hb.h"
#include "plutosvg-ft.h"
#include "utf8helpers.h"
#include FT_FREETYPE_H
#include FT_MODULE_H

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
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 0] = 255;
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 1] = 255;
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 2] = 255;
                pixelBuffer->pixels[(i * pixelBuffer->pitch) + (j * texelWidth) + 3] = bitmap->buffer[((i - y) * bitmap->pitch) + ((j - x) * bitmapTexelWidth)];
            }
        }
    } break;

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

static inline TEXTAPI_Glyph* TEXTAPI_GetGlyph(TEXTAPI_Font* font, Uint32 glyphID) {
    TEXTAPI_Glyph* glyph = HASH_MAP_UINT32_GET_PTR(font->glyphHashmap, glyphID);
    if (glyph == NULL) {
        FT_Error error = FT_Load_Glyph(font->face, glyphID, FT_LOAD_DEFAULT | FT_LOAD_COLOR);

        error = FT_Render_Glyph(font->face->glyph, FT_RENDER_MODE_NORMAL);

        TEXTAPI_PixelBuffer pixbuf;
        pixbuf.width = font->face->glyph->bitmap.width;
        pixbuf.height = font->face->glyph->bitmap.rows;
        pixbuf.pitch = 4 * pixbuf.width;

        TEXTAPI_TextureAtlas* atlas = &(TEXTAPI_TextureAtlas){
            .atlas = NULL,
            .currLineMaxHeight = 0,
            .x = 0,
            .y = 0,
        };

        if (pixbuf.width != 0 && pixbuf.height != 0) {
            TransferContextData transferData = GPUTransferContextAcquireStagingBuffer(&font->context->transferContext, pixbuf.pitch * pixbuf.height);
            pixbuf.pixels = transferData.buffer;
            TEXTAPI_DrawBitmap(&pixbuf, &font->face->glyph->bitmap, 0, 0);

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
                .bitmap_left = font->face->glyph->bitmap_left,
                .bitmap_top = font->face->glyph->bitmap_top,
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

TEXTAPI_RenderInfo* TEXTAPI_GenRenderInfoFromString(TEXTAPI_Font* font, TEXTAPI_Color* baseColor, const char* string, uint32_t len) {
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