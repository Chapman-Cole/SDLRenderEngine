#ifndef GPUTEXTURE_H
#define GPUTEXTURE_H

#include "SDL3/SDL.h"

typedef struct GPUTexture {
    SDL_GPUDevice* device;
    SDL_GPUTexture* texture;
    Uint32 refCount;
    SDL_GPUTextureCreateInfo info;
} GPUTexture;

#define GPUTEXTURE_ACQUIRE_REFERENCE(gpuTexture) ((gpuTexture)->refCount++)

static inline GPUTexture* GPUTexture_create(SDL_GPUDevice* device, const SDL_GPUTextureCreateInfo* createInfo) {
    GPUTexture* texture = (GPUTexture*)SDL_malloc(sizeof(GPUTexture));
    if (texture == NULL) {
        SDL_Log("Failed to allocate memory for GPUTexture object: %s", SDL_GetError());
        return NULL;
    }

    texture->texture = SDL_CreateGPUTexture(device, createInfo);
    if (texture->texture == NULL) {
        SDL_Log("Failed to create GPUTexture: %s", SDL_GetError());
        return NULL;
    }

    texture->refCount = 1;
    texture->device = device;
    texture->info = *createInfo;

    return texture;
}

static inline void GPUTexture_unref(GPUTexture* gpuTexture) {
    gpuTexture->refCount--;
    if (gpuTexture->refCount == 0) {
        SDL_ReleaseGPUTexture(gpuTexture->device, gpuTexture->texture);
        SDL_free(gpuTexture);
    }
}

#endif