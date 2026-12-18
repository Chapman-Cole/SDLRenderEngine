#include "TextAPI.h"
#include "GPUTexture.h"
#include "GPUTransferContext.h"
#include "HashMap.h"
#include "freetype2/ft2build.h"
#include FT_FREETYPE_H

#define TEXTURE_ATLAS_WIDTH 2048
#define TEXTURE_ATLAS_HEIGHT 2048

#define BASE_TRANSFER_CONTEXT_SIZE 1'000'000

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

struct TEXTAPI_Font {
    FT_Face face;
    TEXTAPI_Glyph_Hashmap glyphHashmap;
    TEXTAPI_TextureAtlasArray atlasArray;
    TEXTAPI_Context* context;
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
        FT_Error error = FT_Load_Glyph(font->face, glyphID, FT_LOAD_DEFAULT);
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

    return font;
}

void TEXTAPI_CloseFont(TEXTAPI_Font* font) {
    for (size_t i = 0; i < font->atlasArray.len; i++) {
        GPUTexture_unref(font->atlasArray.arr[i].atlas);
    }
    DYNAMIC_ARRAY_FREE(font->atlasArray);

    HASH_MAP_UINT32_FREE(font->glyphHashmap);
    FT_Done_Face(font->face);
    SDL_free(font);
}

TEXTAPI_PixelBuffer* TEXTAPI_DrawString(TEXTAPI_Font* font, const char* string, uint32_t len) {
    if (len == 0) {
        len = SDL_strlen(string);
    }

    Uint32 pixbufWidth = 0;
    Uint32 pixbufHeight = font->face->size->metrics.height >> 6;
    Uint32 tempWidth = 0;

    Uint32 maximumDescender = 0;

    size_t psLen = len;
    const char* stringCopy = string;
    while (psLen > 0) {
        Uint32 code = SDL_StepUTF8(&stringCopy, &psLen);
        FT_UInt glyphIndex = FT_Get_Char_Index(font->face, code);
        FT_Load_Glyph(font->face, glyphIndex, FT_LOAD_BITMAP_METRICS_ONLY);

        Uint32 glyphDescender = 0;
        // Some characters like '<' can have a horiBearingY that is larger than the glyph height, which
        // cause glyphDescender to wrap around to larger numbers because it is unsigned
        if (font->face->glyph->metrics.height > font->face->glyph->metrics.horiBearingY) {
            glyphDescender = (font->face->glyph->metrics.height - font->face->glyph->metrics.horiBearingY) >> 6;
        }

        if (glyphDescender > maximumDescender) {
            maximumDescender = glyphDescender;
        }

        if (code == '\n') {
            pixbufHeight += font->face->size->metrics.height >> 6;
            if (tempWidth > pixbufWidth) {
                pixbufWidth = tempWidth;
            }
            tempWidth = 0;
        } else {
            tempWidth += font->face->glyph->advance.x >> 6;
        }
    }

    // Make sure to account for maximum descender width so the text actually fits
    pixbufWidth += maximumDescender;

    if (tempWidth > pixbufWidth) {
        pixbufWidth = tempWidth;
    }

    TEXTAPI_PixelBuffer* pixbuf = TEXTAPI_CreatePixelBuffer(pixbufWidth, pixbufHeight);

    SDL_memset(pixbuf->pixels, 0, pixbuf->height * pixbuf->pitch);

    psLen = len;
    stringCopy = string;
    FT_Int32 loadFlags = FT_LOAD_RENDER;
    if (FT_HAS_COLOR(font->face)) {
        loadFlags = FT_LOAD_COLOR;
    }

    int64_t pen_x = 0;
    int64_t pen_y = font->face->size->metrics.height >> 6;
    while (psLen > 0) {
        Uint32 code = SDL_StepUTF8(&stringCopy, &psLen);
        if (code == '\n') {
            pen_y += font->face->size->metrics.height >> 6;
            pen_x = 0;
            continue;
        }

        FT_Load_Char(font->face, code, loadFlags);
        TEXTAPI_DrawBitmap(pixbuf, &font->face->glyph->bitmap, pen_x + font->face->glyph->bitmap_left, pen_y - font->face->glyph->bitmap_top);
        pen_x += font->face->glyph->advance.x >> 6;
    }

    return pixbuf;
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

    const char* string_copy = string;
    size_t psLen = len;

    uint32_t textWidth, textHeight;
    uint32_t lineCount = TEXTAPI_MeasureText(font, string, len, &textWidth, &textHeight);
    renderInfo->text_width = textWidth;
    renderInfo->text_height = textHeight;
    renderInfo->line_count = lineCount;

    int64_t pen_x = 0;
    int64_t pen_y = (lineCount - 1) * (font->face->size->metrics.height >> 6);
    while (psLen > 0) {
        Uint32 code = SDL_StepUTF8(&string_copy, &psLen);

        if (code == '\n') {
            pen_y -= (font->face->size->metrics.height >> 6);
            pen_x = 0;
            continue;
        }

        Uint32 glyphID = FT_Get_Char_Index(font->face, code);
        TEXTAPI_Glyph* glyph = TEXTAPI_GetGlyph(font, glyphID);

        if (glyph->width == 0 || glyph->height == 0) {
            pen_x += glyph->advanceX >> 6;
            continue;
        }

        if (glyph->textureIndex >= infoArray.len) {
            TEXTAPI_AtlasSequence sequence;
            sequence.atlas = font->atlasArray.arr[glyph->textureIndex].atlas;
            sequence.imageType = TEXTAPI_SEQUENCE_IMAGE_TYPE_ALPHA_ONLY; // Add the color type later on
            DYNAMIC_ARRAY_INIT(sequence.vertices);
            DYNAMIC_ARRAY_INIT(sequence.indices);
            DYNAMIC_ARRAY_APPEND(infoArray, sequence);
        }

        int startVertexIndex = infoArray.arr[glyph->textureIndex].vertices.len;

        int descenderAmount = (int)(glyph->height) - glyph->bitmap_top;

        TEXTAPI_Vertex bottomLeftCorner;
        bottomLeftCorner.pos.x = pen_x + glyph->bitmap_left;
        bottomLeftCorner.pos.y = pen_y - descenderAmount;
        bottomLeftCorner.tex.u = (float)(glyph->offsetX) / (float)(TEXTURE_ATLAS_WIDTH);
        bottomLeftCorner.tex.v = (float)(glyph->offsetY + glyph->height) / (float)(TEXTURE_ATLAS_HEIGHT);
        bottomLeftCorner.color = *baseColor;

        DYNAMIC_ARRAY_APPEND(infoArray.arr[glyph->textureIndex].vertices, bottomLeftCorner);

        TEXTAPI_Vertex bottomRightCorner;
        bottomRightCorner.pos.x = pen_x + glyph->width + glyph->bitmap_left;
        bottomRightCorner.pos.y = pen_y - descenderAmount;
        bottomRightCorner.tex.u = (float)(glyph->offsetX + glyph->width) / (float)(TEXTURE_ATLAS_WIDTH);
        bottomRightCorner.tex.v = (float)(glyph->offsetY + glyph->height) / (float)(TEXTURE_ATLAS_HEIGHT);
        bottomRightCorner.color = *baseColor;

        DYNAMIC_ARRAY_APPEND(infoArray.arr[glyph->textureIndex].vertices, bottomRightCorner);

        TEXTAPI_Vertex topLeftCorner;
        topLeftCorner.pos.x = pen_x + glyph->bitmap_left;
        topLeftCorner.pos.y = pen_y + glyph->height - descenderAmount;
        topLeftCorner.tex.u = (float)(glyph->offsetX) / (float)(TEXTURE_ATLAS_WIDTH);
        topLeftCorner.tex.v = (float)(glyph->offsetY) / (float)(TEXTURE_ATLAS_HEIGHT);
        topLeftCorner.color = *baseColor;

        DYNAMIC_ARRAY_APPEND(infoArray.arr[glyph->textureIndex].vertices, topLeftCorner);

        TEXTAPI_Vertex topRightCorner;
        topRightCorner.pos.x = pen_x + glyph->width + glyph->bitmap_left;
        topRightCorner.pos.y = pen_y + glyph->height - descenderAmount;
        topRightCorner.tex.u = (float)(glyph->offsetX + glyph->width) / (float)(TEXTURE_ATLAS_WIDTH);
        topRightCorner.tex.v = (float)(glyph->offsetY) / (float)(TEXTURE_ATLAS_HEIGHT);
        topRightCorner.color = *baseColor;

        DYNAMIC_ARRAY_APPEND(infoArray.arr[glyph->textureIndex].vertices, topRightCorner);

        DYNAMIC_ARRAY_INSERT_ARRAY(
            infoArray.arr[glyph->textureIndex].indices,
            ((TEXTAPI_IndexArray){
                .arr = (int[]){
                    // Left Triangle (counter clockwise)
                    startVertexIndex, startVertexIndex + 1, startVertexIndex + 2,
                    // Right Triangle (counter clockwise)
                    startVertexIndex + 1, startVertexIndex + 3, startVertexIndex + 2},
                .len = 6,
                .capacity = 0,
            }),
            infoArray.arr[glyph->textureIndex].indices.len);

        pen_x += glyph->advanceX >> 6;
    }

    renderInfo->info = infoArray;

    return renderInfo;
}

void TEXTAPI_FreeRenderInfo(TEXTAPI_RenderInfo* info) {
    for (size_t i = 0; i < info->info.len; i++) {
        DYNAMIC_ARRAY_FREE(info->info.arr[i].vertices);
        DYNAMIC_ARRAY_FREE(info->info.arr[i].indices);
    }
    DYNAMIC_ARRAY_FREE(info->info);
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

    size_t psLen = len;
    const char* stringCopy = string;
    while (psLen > 0) {
        Uint32 code = SDL_StepUTF8(&stringCopy, &psLen);
        FT_UInt glyphIndex = FT_Get_Char_Index(font->face, code);
        FT_Load_Glyph(font->face, glyphIndex, FT_LOAD_BITMAP_METRICS_ONLY);

        if (code == '\n') {
            textHeight += font->face->size->metrics.height >> 6;
            if (tempTextWidth > textWidth) {
                textWidth = tempTextWidth;
            }
            tempTextWidth = 0;
            lineCount++;
        } else {
            tempTextWidth += font->face->glyph->advance.x >> 6;
        }
    }

    // Make sure to account for maximum descender width so the text actually fits
    textHeight += font->face->size->metrics.height >> 6;

    if (tempTextWidth > textWidth) {
        textWidth = tempTextWidth;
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