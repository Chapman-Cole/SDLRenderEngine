#ifndef GPUTRANSFERCONTEXT_H
#define GPUTRANSFERCONTEXT_H

#include "GPUBufferContext.h"
#include "GPUTexture.h"
#include "MemoryArena.h"
#include "SDL3/SDL.h"

typedef enum TransferContextInfoType {
    TRANSFER_CONTEXT_INFO_TYPE_GPU_BUFFER,
    TRANSFER_CONTEXT_INFO_TYPE_GPU_TEXTURE,
} TransferContextInfoType;

typedef struct TransferContextData {
    void* buffer;
    Uint32 buffer_size;
    bool _stagingBuffer;
} TransferContextData;

typedef struct TransferContextGPUBufferInfo {
    GPUBuffer* gpuBuffer;
    void* data;
    Uint32 dataSize;
    Uint32 gpuBufferOffset;
} TransferContextGPUBufferInfo;

typedef struct TransferContextTextureUploadInfo {
    /*
    The following data is based on the information presented in the
    SDL3 wiki: https://wiki.libsdl.org/SDL3/SDL_GPUTextureTransferInfo and
    https://wiki.libsdl.org/SDL3/SDL_GPUTextureRegion. The descriptions below
    are fairly similar, but these values will map directly to the variables described
    in the links above
    */
    Uint32 src_pixels_per_row; // If 0, it is assumed the pixels and rows are tightly packed and will be set equal to w
    Uint32 src_rows_per_layer; // If 0, it is assumed the pixels and rows are tightly packed and will be set equal to h
    Uint32 mip_level;          // The mip_level index to use when transferring
    Uint32 layer;              // The index of the layer to transfer
    Uint32 x;                  // Left offset of texture region
    Uint32 y;                  // Top offset of texture region
    Uint32 z;                  // Front offset of texture region (refers to the layers)
    Uint32 w;                  // Width of the texture region
    Uint32 h;                  // Height of the texture region
    Uint32 d;                  // Depth of the region
} TransferContextTextureUploadInfo;

typedef struct TransferContextGPUTextureInfo {
    GPUTexture* gpuTexture;
    void* pixels; // Pointer to the pixel data
    Uint32 pixels_buff_len;
    TransferContextTextureUploadInfo textureUploadInfo;
} TransferContextGPUTextureInfo;

typedef struct TransferContextInfo {
    union {
        TransferContextGPUBufferInfo bufferInfo;
        TransferContextGPUTextureInfo textureInfo;
    };
    TransferContextInfoType type;
    Uint32 tbIndex;
    Uint32 tbOffset;
    bool enableCycling;
} TransferContextInfo;

typedef struct TransferContextInfoArray {
    TransferContextInfo* arr;
    size_t len;
    size_t capacity;
} TransferContextInfoArray;

typedef struct TransferBufferInfo {
    SDL_GPUTransferBuffer* transferBuffer;
    Uint32 bufferSize;
    Uint32 amountFilled;
} TransferBufferInfo;

typedef struct TransferBufferInfoArray {
    TransferBufferInfo* arr;
    size_t len;
    size_t capacity;
} TransferBufferInfoArray;

typedef struct GPUTransferContext {
    TransferContextInfoArray contextInfo;
    TransferBufferInfoArray transferBuffers;
    MemoryArena dataStagingArena;
    SDL_GPUCommandBuffer* cmdbuf;
    SDL_GPUCopyPass* copyPass;
    SDL_GPUDevice* device;
    Uint32 baseTextureAlignment;
} GPUTransferContext;

#define TRANSFER_CONTEXT_DATA(data, data_size) \
    (TransferContextData) { .buffer = data, .buffer_size = data_size, ._stagingBuffer = false }

int GPUTransferContextCreate(GPUTransferContext* transferContext, SDL_GPUDevice* device, size_t arenaSize);

int GPUTransferContextDestroy(GPUTransferContext* transferContext);

// Fence may be NULL if no fence is required
int GPUTransferContextSubmit(GPUTransferContext* transferContext, SDL_GPUFence** fence);

// If the data planned on being uploaded will be destroyed after calling GPUTransferContextUpload and you know the size of
// the buffer aheaad of time, you can avoid unnecessary copying of data by acquiring a staging buffer to directly upload your
// data to instead. Do not try freeing the pointer in this buffer.
TransferContextData GPUTransferContextAcquireStagingBuffer(GPUTransferContext* transferContext, Uint32 data_size);

// TransferContextData not acquired from GPUTransferContextAcquireStagingBuffer should be passed via the TRANSFER_CONTEXT_DATA
// macro with the pointer (data) and size (data_size) respectively
int GPUTransferContextUpload(GPUTransferContext* transferContext, GPUBuffer* gpuBuffer, Uint32 gpuBufferOffset, TransferContextData data, bool enableCycling);

int GPUTransferContextUploadTexture(GPUTransferContext* transferContext, GPUTexture* gpuTexture, TransferContextData data, TransferContextTextureUploadInfo* uploadInfo, bool enableCycling);

#endif
