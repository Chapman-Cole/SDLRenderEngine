#define SDL_MAIN_USE_CALLBACKS
#include "SDL3/SDL.h"
#include "SDL3/SDL_main.h"
#include "SDLRenderEngine.h"
#include "TextAPI.h"

AppContext appContext;

TEXTAPI_Font* font;

GPUText textObj1;
GPUText fpsDisplay;

SDL_AppResult SDL_AppInit(void** appstate, int argc, char** argv) {
    AppContextInit(
        &appContext,
        "customtext",
        APP_CONTEXT_DEVICE_DRIVER_AGNOSTIC,
        SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE,
        false,
        1'000'000);
    AppContextSetSwapchainParameters(&appContext, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
    AppContextSetLatencyEasing(&appContext, 3);

    font = TEXTAPI_LoadFont(appContext.textContext, "/home/cole/Fonts/Google_Sans_Code/static/GoogleSansCode-Regular.ttf", 0, 24.0f, 96 * appContext.displayScale, 96 * appContext.displayScale);

    GPUTextCreate(&textObj1, &appContext, font, "This is a test to see how well this works", 0, &(TEXTAPI_Color){1.0f, 1.0f, 1.0f, 1.0f});
    TEXTAPI_MeasureText(textObj1.font, textObj1.string, textObj1.string_len, &textObj1.width, &textObj1.height);

    GPUTextCreate(&fpsDisplay, &appContext, font, "FPS", 0, &(TEXTAPI_Color){1.0f, 1.0f, 1.0f, 1.0f});

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate) {
    AppContextUpdate(&appContext);

    static float fpsRunningTotal = 0.0f;
    static Uint32 frameCount = 0;
    static double frameCountTimeBegin = 0.0;

    RenderContext renderContext;
    if (!RenderContextBegin(&renderContext, &appContext, NULL))
        return SDL_APP_CONTINUE;

    fpsRunningTotal += 1.0f / appContext.frameDeltaTime;
    frameCount++;

    if (appContext.time - frameCountTimeBegin > 0.25f) {
        frameCountTimeBegin = appContext.time;

        Uint32 frameAverage = SDL_lroundf(fpsRunningTotal / (float)(frameCount));
        char tempBuff[256];
        int buffLen = SDL_snprintf(tempBuff, 256, "FPS: %d", frameAverage);

        GPUTextUpdate(&fpsDisplay, tempBuff, buffLen);
    }

    DrawText(&renderContext, &textObj1, (float[2]){400, 400});
    DrawText(
        &renderContext,
        &fpsDisplay,
        (float[2]){
            100,
            100,
        });
    DrawRectangle(&renderContext, (float[2]){400, 400}, (float[2]){textObj1.width, textObj1.height}, (float[4]){0.0f, 1.0f, 0.0f, 0.7f});

    RenderContextEnd(&renderContext);
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    switch (event->type) {
    case SDL_EVENT_QUIT: {
        return SDL_APP_SUCCESS;
    } break;

    case SDL_EVENT_TEXT_INPUT: {

    } break;
    }

    AppContextProcessEvent(&appContext, event);
    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* appstate, SDL_AppResult result) {
    GPUTextDestroy(&textObj1);
    GPUTextDestroy(&fpsDisplay);

    TEXTAPI_CloseFont(font);

    AppContextTerminate(&appContext);
}