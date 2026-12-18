#include "GPUTransferContext.h"
#include "DynamicArray.h"
#include <stddef.h>

#define TRANSFER_BUFFER_SIZE 500'000

#define BASE_UPLOAD_ALIGNMENT 16

#define ALIGN_POINTER(ptr, alignAmount) \
    ((uintptr_t)(ptr) & (alignAmount - 1)) == 0 ? (ptr) : (typeof(ptr))((uintptr_t)(ptr) - ((uintptr_t)(ptr) & (alignAmount - 1)) + alignAmount)

int GPUTransferContextCreate(GPUTransferContext* transferContext, SDL_GPUDevice* device, size_t arenaSize) {
    MemoryArena_create(&transferContext->dataStagingArena, arenaSize);

    DYNAMIC_ARRAY_INIT(transferContext->transferBuffers);

    TransferBufferInfo tbInfo = {0};
    tbInfo.bufferSize = TRANSFER_BUFFER_SIZE;
    tbInfo.amountFilled = 0;
    tbInfo.transferBuffer = SDL_CreateGPUTransferBuffer(
        device,
        &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
            .size = tbInfo.bufferSize,
            .props = 0,
        });

    if (tbInfo.transferBuffer == NULL) {
        SDL_Log("Failed to allocate memory for transfer buffer: %s", SDL_GetError());
        return false;
    }

    DYNAMIC_ARRAY_APPEND(transferContext->transferBuffers, tbInfo);

    DYNAMIC_ARRAY_INIT(transferContext->contextInfo);
    transferContext->device = device;

    const char* deviceDriverName = SDL_GetGPUDeviceDriver(device);
    if (deviceDriverName == NULL) {
        SDL_Log("Failed to get device driver name during creation of gpu transfer context: %s.\nSettings base alignment to 512 bytes for safety", SDL_GetError());
        transferContext->baseTextureAlignment = 512;
    }

    if (SDL_strcmp(deviceDriverName, "direct3d12") == 0) {
        // Direct3d12 requires that the offset of gpu textures be 512 byte aligned
        transferContext->baseTextureAlignment = 512;
    } else {
        transferContext->baseTextureAlignment = 16;
    }

    return true;
}

int GPUTransferContextDestroy(GPUTransferContext* transferContext) {
    MemoryArena_destroy(&transferContext->dataStagingArena);

    for (int i = 0; i < transferContext->transferBuffers.len; i++) {
        SDL_ReleaseGPUTransferBuffer(transferContext->device, transferContext->transferBuffers.arr[i].transferBuffer);
    }

    for (int i = 0; i < transferContext->contextInfo.len; i++) {
        if (transferContext->contextInfo.arr[i].type == TRANSFER_CONTEXT_INFO_TYPE_GPU_BUFFER)
            GPUBuffer_unref(transferContext->contextInfo.arr[i].bufferInfo.gpuBuffer);
        else if (transferContext->contextInfo.arr[i].type == TRANSFER_CONTEXT_INFO_TYPE_GPU_TEXTURE)
            GPUTexture_unref(transferContext->contextInfo.arr[i].textureInfo.gpuTexture);
    }

    DYNAMIC_ARRAY_FREE(transferContext->transferBuffers);
    DYNAMIC_ARRAY_FREE(transferContext->contextInfo);
    return 0;
}

int GPUTransferContextSubmit(GPUTransferContext* transferContext, SDL_GPUFence** fence) {
    if (transferContext->contextInfo.len == 0) {
        return 0;
    }

    Uint32 currTransferBufferIndex = transferContext->contextInfo.arr[0].tbIndex;
    SDL_GPUTransferBuffer* transferBuffer = transferContext->transferBuffers.arr[currTransferBufferIndex].transferBuffer;
    void* transfer_data = SDL_MapGPUTransferBuffer(
        transferContext->device,
        transferBuffer,
        true // cycling allows reuse of the same transfer buffers even if the gpu is still using that transfer buffer for something else
    );

    for (Uint32 i = 0; i < transferContext->contextInfo.len; i++) {
        TransferContextInfo currInfo = transferContext->contextInfo.arr[i];

        if (currInfo.tbIndex != currTransferBufferIndex) {
            currTransferBufferIndex = currInfo.tbIndex;
            SDL_UnmapGPUTransferBuffer(
                transferContext->device,
                transferBuffer);

            transferBuffer = transferContext->transferBuffers.arr[currTransferBufferIndex].transferBuffer;

            transfer_data = SDL_MapGPUTransferBuffer(
                transferContext->device,
                transferBuffer,
                true // cycling allows reuse of the same transfer buffers even if the gpu is still using that transfer buffer for something else
            );
        }

        if (currInfo.type == TRANSFER_CONTEXT_INFO_TYPE_GPU_BUFFER)
            SDL_memcpy((uint8_t*)transfer_data + currInfo.tbOffset, currInfo.bufferInfo.data, currInfo.bufferInfo.dataSize);
        else if (currInfo.type == TRANSFER_CONTEXT_INFO_TYPE_GPU_TEXTURE)
            SDL_memcpy((uint8_t*)transfer_data + currInfo.tbOffset, currInfo.textureInfo.pixels, currInfo.textureInfo.pixels_buff_len);
    }

    SDL_UnmapGPUTransferBuffer(
        transferContext->device,
        transferBuffer);

    SDL_GPUCommandBuffer* cmdbuf = SDL_AcquireGPUCommandBuffer(transferContext->device);
    if (cmdbuf == NULL) {
        SDL_Log("Failed to acquire command buffer transfer context upload: %s", SDL_GetError());
        return -1;
    }

    SDL_GPUCopyPass* copypass = SDL_BeginGPUCopyPass(cmdbuf);

    for (Uint32 i = 0; i < transferContext->contextInfo.len; i++) {
        TransferContextInfo currInfo = transferContext->contextInfo.arr[i];
        SDL_GPUTransferBuffer* transferBuffer = transferContext->transferBuffers.arr[currInfo.tbIndex].transferBuffer;

        if (currInfo.type == TRANSFER_CONTEXT_INFO_TYPE_GPU_BUFFER) {
            // If the refcount is 1, that means the transfer context is the only thing referencing it,
            // and therefore it is safe to not upload and simply free it at the end of the function
            if (currInfo.bufferInfo.gpuBuffer->refCount > 1) {
                SDL_UploadToGPUBuffer(
                    copypass,
                    &(SDL_GPUTransferBufferLocation){
                        .transfer_buffer = transferBuffer,
                        .offset = currInfo.tbOffset,
                    },
                    &(SDL_GPUBufferRegion){
                        .buffer = currInfo.bufferInfo.gpuBuffer->buffer,
                        .offset = currInfo.bufferInfo.gpuBufferOffset,
                        .size = currInfo.bufferInfo.dataSize,
                    },
                    currInfo.enableCycling);
            }
        } else if (currInfo.type == TRANSFER_CONTEXT_INFO_TYPE_GPU_TEXTURE) {
            // Same reasoning as above
            if (currInfo.textureInfo.gpuTexture->refCount > 1) {
                SDL_UploadToGPUTexture(
                    copypass,
                    &(SDL_GPUTextureTransferInfo){
                        .transfer_buffer = transferBuffer,
                        .offset = currInfo.tbOffset,
                        .pixels_per_row = currInfo.textureInfo.textureUploadInfo.src_pixels_per_row,
                        .rows_per_layer = currInfo.textureInfo.textureUploadInfo.src_rows_per_layer,
                    },
                    &(SDL_GPUTextureRegion){
                        .texture = currInfo.textureInfo.gpuTexture->texture,
                        .mip_level = currInfo.textureInfo.textureUploadInfo.mip_level,
                        .layer = currInfo.textureInfo.textureUploadInfo.layer,
                        .x = currInfo.textureInfo.textureUploadInfo.x,
                        .y = currInfo.textureInfo.textureUploadInfo.y,
                        .z = currInfo.textureInfo.textureUploadInfo.z,
                        .w = currInfo.textureInfo.textureUploadInfo.w,
                        .h = currInfo.textureInfo.textureUploadInfo.h,
                        .d = currInfo.textureInfo.textureUploadInfo.d,
                    },
                    currInfo.enableCycling);
            }
        }
    }

    SDL_EndGPUCopyPass(copypass);

    if (fence == NULL) {
        SDL_SubmitGPUCommandBuffer(cmdbuf);
    } else {
        *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmdbuf);
    }

    for (int i = 0; i < transferContext->transferBuffers.len; i++) {
        transferContext->transferBuffers.arr[i].amountFilled = 0;
    }

    for (int i = 0; i < transferContext->contextInfo.len; i++) {
        if (transferContext->contextInfo.arr[i].type == TRANSFER_CONTEXT_INFO_TYPE_GPU_BUFFER)
            GPUBuffer_unref(transferContext->contextInfo.arr[i].bufferInfo.gpuBuffer);
        else if (transferContext->contextInfo.arr[i].type == TRANSFER_CONTEXT_INFO_TYPE_GPU_TEXTURE)
            GPUTexture_unref(transferContext->contextInfo.arr[i].textureInfo.gpuTexture);
    }

    DYNAMIC_ARRAY_CLEAR(transferContext->contextInfo);
    MemoryArena_clear(&transferContext->dataStagingArena);

    return 0;
}

TransferContextData GPUTransferContextAcquireStagingBuffer(GPUTransferContext* transferContext, Uint32 data_size) {
    TransferContextData transferData = {0};
    transferData.buffer = MemoryArena_alloc(&transferContext->dataStagingArena, data_size);
    transferData.buffer_size = data_size;
    transferData._stagingBuffer = true;
    return transferData;
}

static inline int GPUTransferContextAssignTransferBuffer(GPUTransferContext* transferContext, TransferContextInfo* transferContextInfo, Uint32 alignment, TransferContextData data) {
    for (int i = 0; i < transferContext->transferBuffers.len; i++) {
        TransferBufferInfo currTbInfo = transferContext->transferBuffers.arr[i];
        Uint32 alignedAmountFilled = ALIGN_POINTER(currTbInfo.amountFilled, alignment);

        if (i == transferContext->transferBuffers.len - 1 && alignedAmountFilled + data.buffer_size > currTbInfo.bufferSize) {
            TransferBufferInfo tbInfo = {0};
            tbInfo.bufferSize = SDL_max(2 * transferContext->transferBuffers.arr[i].bufferSize, data.buffer_size);
            tbInfo.amountFilled = 0;
            tbInfo.transferBuffer = SDL_CreateGPUTransferBuffer(
                transferContext->device,
                &(SDL_GPUTransferBufferCreateInfo){
                    .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                    .size = tbInfo.bufferSize,
                    .props = 0,
                });

            if (tbInfo.transferBuffer == NULL) {
                SDL_Log("Failed to allocate memory for transfer buffer: %s", SDL_GetError());
                return false;
            }
            DYNAMIC_ARRAY_APPEND(transferContext->transferBuffers, tbInfo);

            transferContextInfo->tbIndex = transferContext->transferBuffers.len - 1;
            transferContextInfo->tbOffset = 0;
            break;
        } else if (alignedAmountFilled + data.buffer_size > currTbInfo.bufferSize) {
            continue;
        } else {
            transferContextInfo->tbIndex = i;
            transferContextInfo->tbOffset = alignedAmountFilled;
            transferContext->transferBuffers.arr[i].amountFilled = alignedAmountFilled + data.buffer_size;
            break;
        }
    }

    return true;
}

int GPUTransferContextUpload(GPUTransferContext* transferContext, GPUBuffer* gpuBuffer, Uint32 gpuBufferOffset, TransferContextData data, bool enableCycling) {
    TransferContextInfo transferContextInfo = {0};
    transferContextInfo.type = TRANSFER_CONTEXT_INFO_TYPE_GPU_BUFFER;
    transferContextInfo.enableCycling = enableCycling;

    if (!GPUTransferContextAssignTransferBuffer(transferContext, &transferContextInfo, BASE_UPLOAD_ALIGNMENT, data))
        return false;

    GPUBUFFER_ACQUIRE_REFERENCE(gpuBuffer);
    transferContextInfo.bufferInfo.gpuBuffer = gpuBuffer;
    transferContextInfo.bufferInfo.gpuBufferOffset = gpuBufferOffset;

    if (data._stagingBuffer == true) {
        transferContextInfo.bufferInfo.data = data.buffer;
    } else {
        // This is done to ensure the data persists in memory by upload time, as the provided data pointer
        // be de-allocated by the program before GPUTransferContextSubmit is called, and mapping of the data
        // to the transfer buffer is handled then
        transferContextInfo.bufferInfo.data = MemoryArena_alloc(&transferContext->dataStagingArena, data.buffer_size);
        SDL_memcpy(transferContextInfo.bufferInfo.data, data.buffer, data.buffer_size);
    }

    transferContextInfo.bufferInfo.dataSize = data.buffer_size;

    DYNAMIC_ARRAY_APPEND(transferContext->contextInfo, transferContextInfo);

    return true;
}

int GPUTransferContextUploadTexture(GPUTransferContext* transferContext, GPUTexture* gpuTexture, TransferContextData data, TransferContextTextureUploadInfo* uploadInfo, bool enableCycling) {
    TransferContextInfo transferContextInfo = {0};
    transferContextInfo.type = TRANSFER_CONTEXT_INFO_TYPE_GPU_TEXTURE;
    transferContextInfo.enableCycling = enableCycling;

    Uint32 textureFormatTexelSize = SDL_GPUTextureFormatTexelBlockSize(gpuTexture->info.format);
    Uint32 alignmentAmount = SDL_max(transferContext->baseTextureAlignment, textureFormatTexelSize);

    if (!GPUTransferContextAssignTransferBuffer(transferContext, &transferContextInfo, alignmentAmount, data))
        return false;

    GPUTEXTURE_ACQUIRE_REFERENCE(gpuTexture);
    transferContextInfo.textureInfo.gpuTexture = gpuTexture;
    transferContextInfo.textureInfo.textureUploadInfo = *uploadInfo;
    transferContextInfo.textureInfo.pixels_buff_len = data.buffer_size;

    if (data._stagingBuffer == true) {
        transferContextInfo.textureInfo.pixels = data.buffer;
    } else {
        transferContextInfo.textureInfo.pixels = MemoryArena_aligned_alloc(&transferContext->dataStagingArena, data.buffer_size, alignmentAmount);
        SDL_memcpy(transferContextInfo.textureInfo.pixels, data.buffer, data.buffer_size);
    }

    DYNAMIC_ARRAY_APPEND(transferContext->contextInfo, transferContextInfo);

    return true;
}
