#ifndef APPCONTEXT_H
#define APPCONTEXT_H

#include "GPUTransferContext.h"
#include "PerformanceQuery.h"
#include "SDL3/SDL.h"
#include "limits.h"
#include "TextAPI.h"

enum AppContextDeviceDriver {
    APP_CONTEXT_DEVICE_DRIVER_VULKAN,
    APP_CONTEXT_DEVICE_DRIVER_DIRECT3D12,
    APP_CONTEXT_DEVICE_DRIVER_AGNOSTIC,
    APP_CONTEXT_DEVICE_DRIVER_ENUM_END,
};

static const char* AppContextSupportedDeviceDriversList[APP_CONTEXT_DEVICE_DRIVER_ENUM_END] = {
    [APP_CONTEXT_DEVICE_DRIVER_VULKAN] = "vulkan",
    [APP_CONTEXT_DEVICE_DRIVER_DIRECT3D12] = "direct3d12",
    [APP_CONTEXT_DEVICE_DRIVER_AGNOSTIC] = NULL,
};

#define APP_CONTEXT_DRIVER_NAME(driver) AppContextSupportedDeviceDriversList[driver]

enum BuiltinPipelineIndex {
    BUILTIN_PIPELINE_RECTANGLE,
    BUILTIN_PIPELINE_CIRCLE,
    BUILTIN_PIPELINE_TEXT,
    BUILTIN_PIPELINE_TEXT_CURSOR,
    BUILTIN_PIPELINE_TEXT_HIGHLIGHT,
    BUILTIN_PIPELINE_TEXTURE_QUAD,
    BUILTIN_PIPELINE_MAX_PIPELINE_COUNT,
};

#define APP_CONTEXT_TARGET_FPS_UNLIMITED INT_MAX

typedef struct AppContext {
    GPUTransferContext transferContext;
    enum AppContextDeviceDriver driver;
    const char* windowName;
    SDL_Window* window;
    SDL_GPUDevice* device;
    TEXTAPI_Context* textContext;
    SDL_GPUGraphicsPipeline* builtinPipelines[BUILTIN_PIPELINE_MAX_PIPELINE_COUNT];
    SDL_GPUSampler* textSampler;
    SDL_GPUShaderFormat shaderFormat;
    float displayScale;
    double time;
    float deltaTime;
    float frameDeltaTime;
    float mouseLogicalX;
    float mouseLogicalY;
    float mousePixelX;
    float mousePixelY;
    bool isLeftMouseDown;
    double lastRenderFrameTime;
    float target_render_time;
    bool vsyncEnabled;
    float refreshRate;
    float latencyEaser;
    int latencyFrameReductionCount;
    int windowWidthPixels;
    int windowHeightPixels;
} AppContext;

#define APP_CONTEXT_DEVICE(appContext) ((appContext).device)

// Forces the app context to immediately submit all pending gpu uploads
#define APP_CONTEXT_FLUSH_TRANSFER_CONTEXT(appContext, fence_ptr) (GPUTransferContextSubmit(&((appContext).transferContext), fence_ptr));

static inline float __app_context_calculate_latency_easer(AppContext* app_context, float num_frames) {
    // Basic idea here is to calculate the percentage of the new target fps compared to the old
    // target fps (assuming the target fps is the refreshRate), which would be (refreshRate - numFrames) / refreshRate
    // However, since the latencyEaser is multiplied by the target_render_time, this has to be
    // 1 over the previous value, giving:
    return (float)(app_context->refreshRate) / (float)(app_context->refreshRate - num_frames);
}

// A latency easing of 1-3 frames (generally higher for a larger refresh rate) should help
// quite a bit with input latency when vsync is enabled.
static inline void AppContextSetLatencyEasing(AppContext* app_context, float num_frames) {
    app_context->latencyFrameReductionCount = num_frames;
    app_context->latencyEaser = __app_context_calculate_latency_easer(app_context, num_frames);
}

int AppContextInit(AppContext* app_context, const char* windowName, enum AppContextDeviceDriver driver, SDL_WindowFlags windowFlags, bool gpuDebugEnabled, size_t transferContextArenaSize);

// Must be called at the start of every frame to get accurate updates of the current time value and the delta time
static inline void AppContextUpdate(AppContext* app_context) {
    double prevTime = app_context->time;
    app_context->time = (double)SDL_GetTicksNS() / 1'000'000'000.0;

    app_context->deltaTime = app_context->time - prevTime;
    app_context->frameDeltaTime = app_context->time - app_context->lastRenderFrameTime;

    SDL_GetMouseState(&app_context->mouseLogicalX, &app_context->mouseLogicalY);

    #ifdef _WIN32
    app_context->mousePixelX = app_context->mouseLogicalX;
    app_context->mousePixelY = app_context->mouseLogicalY;
    #elif defined(__linux__)
    app_context->mousePixelX = app_context->mouseLogicalX * app_context->displayScale;
    app_context->mousePixelY = app_context->mouseLogicalY * app_context->displayScale;
    #endif
}

static inline void AppContextProcessEvent(AppContext* app_context, SDL_Event* event) {
    switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        if (event->button.button == SDL_BUTTON_LEFT) {
            app_context->isLeftMouseDown = true;
        }
    } break;

    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (event->button.button == SDL_BUTTON_LEFT) {
            app_context->isLeftMouseDown = false;
        }
    } break;

    case SDL_EVENT_WINDOW_DISPLAY_CHANGED: {
        SDL_DisplayID displayId = SDL_GetDisplayForWindow(app_context->window);
        const SDL_DisplayMode* displayMode = SDL_GetDesktopDisplayMode(displayId);
        app_context->refreshRate = displayMode->refresh_rate;
        if (app_context->vsyncEnabled == true) {
            app_context->target_render_time = 1.0f / displayMode->refresh_rate;
            app_context->latencyEaser = __app_context_calculate_latency_easer(app_context, app_context->latencyFrameReductionCount);
        }
    } break;

    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED: {
        SDL_DisplayID displayId = SDL_GetDisplayForWindow(app_context->window);
        const SDL_DisplayMode* displayMode = SDL_GetDesktopDisplayMode(displayId);
        app_context->refreshRate = displayMode->refresh_rate;
        if (app_context->vsyncEnabled == true) {
            app_context->target_render_time = 1.0f / displayMode->refresh_rate;
            app_context->latencyEaser = __app_context_calculate_latency_easer(app_context, app_context->latencyFrameReductionCount);
        }
    } break;

    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
        app_context->displayScale = SDL_GetWindowDisplayScale(app_context->window);
    } break;

    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
        app_context->windowWidthPixels = event->window.data1;
        app_context->windowHeightPixels = event->window.data2;
    } break;
    }
}

int AppContextTerminate(AppContext* app_context);

static inline void AppContextSetTargetFps(AppContext* app_context, float target_fps) {
    if (app_context->vsyncEnabled == false) {
        app_context->target_render_time = 1.0f / target_fps;
    }
}

static inline void AppContextSetSwapchainParameters(AppContext* app_context, SDL_GPUSwapchainComposition swapchain_composition, SDL_GPUPresentMode present_mode) {
    if (
        SDL_WindowSupportsGPUPresentMode(app_context->device, app_context->window, present_mode) == false ||
        SDL_WindowSupportsGPUSwapchainComposition(app_context->device, app_context->window, swapchain_composition) == false) {
        SDL_Log("Unsupported swapchain composition or present_mode.\n");
        return;
    }

    SDL_SetGPUSwapchainParameters(app_context->device, app_context->window, swapchain_composition, present_mode);
    if (present_mode == SDL_GPU_PRESENTMODE_VSYNC) {
        app_context->vsyncEnabled = true;
        SDL_DisplayID displayId = SDL_GetDisplayForWindow(app_context->window);
        const SDL_DisplayMode* displayMode = SDL_GetDesktopDisplayMode(displayId);
        app_context->target_render_time = 1.0f / displayMode->refresh_rate;
    } else {
        app_context->vsyncEnabled = false;
    }
}

#endif
