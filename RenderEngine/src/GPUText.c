#include "GPUText.h"
#include "GPUTransferContext.h"

typedef TEXTAPI_Vertex TextVertex;

static inline int generateGPUBuffers(GPUText* renderText, AppContext* appContext) {
    renderText->numAtlasses = renderText->renderInfo->info.len;
    renderText->atlasses = SDL_calloc(renderText->numAtlasses, sizeof(TextSequence));

    for (int sequenceIdx = 0; sequenceIdx < renderText->numAtlasses; sequenceIdx++) {
        TEXTAPI_AtlasSequence currSequence = renderText->renderInfo->info.arr[sequenceIdx];
        TransferContextData vertexData = GPUTransferContextAcquireStagingBuffer(&appContext->transferContext, currSequence.vertices.len * sizeof(TextVertex));
        TransferContextData indexData = GPUTransferContextAcquireStagingBuffer(&appContext->transferContext, currSequence.indices.len * sizeof(int));

        TextVertex* vertices = vertexData.buffer;
        int* indices = indexData.buffer;

        SDL_memcpy(vertices, currSequence.vertices.arr, currSequence.vertices.len * sizeof(TextVertex));

        SDL_memcpy(indices, currSequence.indices.arr, currSequence.indices.len * sizeof(int));

        TextSequence textSequence = {0};
        textSequence.numIndices = currSequence.indices.len;
        textSequence.atlas = currSequence.atlas->texture;

        textSequence.vertexBuffer = GPUBuffer_create(appContext->device, &(SDL_GPUBufferCreateInfo){
                                                                             .usage = SDL_GPU_BUFFERUSAGE_VERTEX,
                                                                             .size = currSequence.vertices.len * sizeof(TextVertex),
                                                                             .props = 0,
                                                                         });

        textSequence.indexBuffer = GPUBuffer_create(appContext->device, &(SDL_GPUBufferCreateInfo){
                                                                            .usage = SDL_GPU_BUFFERUSAGE_INDEX,
                                                                            .size = currSequence.indices.len * sizeof(int),
                                                                            .props = 0,
                                                                        });

        GPUTransferContextUpload(&appContext->transferContext, textSequence.vertexBuffer, 0, vertexData, true);
        GPUTransferContextUpload(&appContext->transferContext, textSequence.indexBuffer, 0, indexData, true);

        renderText->atlasses[sequenceIdx] = textSequence;
    }

    return 0;
}

int GPUTextCreate(GPUText* renderText, AppContext* appContext, TEXTAPI_Font* font, const char* text, uint32_t length, TEXTAPI_Color* color) {
    renderText->appContext = appContext;
    renderText->font = font;

    renderText->string_len = length > 0 ? length : SDL_strlen(text);
    renderText->string = SDL_malloc((renderText->string_len + 1) * sizeof(char));
    SDL_memcpy(renderText->string, text, renderText->string_len);
    renderText->string[renderText->string_len] = '\0';

    renderText->color = *color;

    renderText->renderInfo = TEXTAPI_GenRenderInfoFromString(font, &renderText->color, text, length);
    if (renderText->renderInfo == NULL) {
        return -1;
    }

    if (generateGPUBuffers(renderText, appContext) < 0) {
        return -1;
    }

    renderText->width = renderText->renderInfo->text_width;
    renderText->height = renderText->renderInfo->text_height;
    renderText->lineCount = renderText->renderInfo->line_count;
    return 0;
}

int GPUTextDestroy(GPUText* renderText) {
    for (Uint32 i = 0; i < renderText->numAtlasses; i++) {
        GPUBuffer_unref(renderText->atlasses[i].vertexBuffer);
        GPUBuffer_unref(renderText->atlasses[i].indexBuffer);
    }
    SDL_free(renderText->atlasses);
    SDL_free(renderText->string);
    TEXTAPI_FreeRenderInfo(renderText->renderInfo);
    return 0;
}

int GPUTextUpdate(GPUText* renderText, const char* text, uint32_t length) {
    for (Uint32 i = 0; i < renderText->numAtlasses; i++) {
        GPUBuffer_unref(renderText->atlasses[i].vertexBuffer);
        GPUBuffer_unref(renderText->atlasses[i].indexBuffer);
    }
    SDL_free(renderText->atlasses);
    TEXTAPI_FreeRenderInfo(renderText->renderInfo);

    SDL_free(renderText->string);

    renderText->string_len = length > 0 ? length : SDL_strlen(text);
    renderText->string = SDL_malloc((renderText->string_len + 1) * sizeof(char));
    SDL_memcpy(renderText->string, text, renderText->string_len);
    renderText->string[renderText->string_len] = '\0';

    renderText->renderInfo = TEXTAPI_GenRenderInfoFromString(renderText->font, &renderText->color, text, length);
    if (renderText->renderInfo == NULL) {
        return -1;
    }

    if (generateGPUBuffers(renderText, renderText->appContext) < 0) {
        return -1;
    }

    renderText->width = renderText->renderInfo->text_width;
    renderText->height = renderText->renderInfo->text_height;
    renderText->lineCount = renderText->renderInfo->line_count;

    SDL_GPUFence* fence = NULL;
    APP_CONTEXT_FLUSH_TRANSFER_CONTEXT(*renderText->appContext, &fence);

    // Very important to make sure data is uploaded before continuing to rendering
    SDL_WaitForGPUFences(renderText->appContext->device, true, (SDL_GPUFence*[]){fence}, 1);
    SDL_ReleaseGPUFence(renderText->appContext->device, fence);

    return 0;
}

int GPUTextUpdateFont(GPUText* renderText, TEXTAPI_Font* font) {
    for (Uint32 i = 0; i < renderText->numAtlasses; i++) {
        GPUBuffer_unref(renderText->atlasses[i].vertexBuffer);
        GPUBuffer_unref(renderText->atlasses[i].indexBuffer);
    }
    SDL_free(renderText->atlasses);
    TEXTAPI_FreeRenderInfo(renderText->renderInfo);

    renderText->renderInfo = TEXTAPI_GenRenderInfoFromString(renderText->font, &renderText->color, renderText->string, renderText->string_len);
    if (renderText->renderInfo == NULL) {
        return -1;
    }

    if (generateGPUBuffers(renderText, renderText->appContext) < 0) {
        return -1;
    }

    renderText->width = renderText->renderInfo->text_width;
    renderText->height = renderText->renderInfo->text_height;
    renderText->lineCount = renderText->renderInfo->line_count;

    return 0;
}