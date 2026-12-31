
#define SDL_MAIN_USE_CALLBACKS
#include "HashMap.h"
#include "MemoryHeap.h"
#include "SDL3/SDL.h"
#include "SDL3/SDL_main.h"
#include "SDLRenderEngine.h"
#include "stdlib.h"

#ifdef _WIN32
static char font_path[256] = "C:\\WINDOWS\\FONTS\\SEGUIVAR.TTF";
#elif defined(__linux__)
static char font_path[256] = "/home/cole/Fonts/Noto_Sans/static/NotoSans-Regular.ttf";
#endif
static char fontNameNoExtension[256];
static bool fontWasUpdated = false;
static float file_dialog_font_size = 70.0f;

static bool fallbackWasUpdated = false;
static char fallbackNameNoExtensions[256];
static char fallbackPath[256];

static AppContext appContext = {0};
static FontRegistry fontRegistry;
static InputContext inputContext;
static GPUText fpsText;
static GPUText fontNameText;

SDL_Mutex* fontMutex;

TEXTAPI_Font* testFont = NULL;

// This code is just based on the example from the SDL3 wiki: https://wiki.libsdl.org/SDL3/SDL_DialogFileCallback
static void SDLCALL file_dialog_callback(void* userdata, const char* const* filelist, int filter) {
    if (!filelist) {
        SDL_Log("Failed to get font file: %s", SDL_GetError());
        return;
    } else if (*filelist == NULL) {
        SDL_Log("No file selected.\n");
        return;
    }

    SDL_LockMutex(fontMutex);

    const char* file = filelist[0];
    int file_len = SDL_strlen(file);
    int lastSlashIndex = -1; // -1 so that in the case there are no slashes, lastSlashIndex + 1 just evaluates to 0 in SDL_snprintf and the whole string is printed
    int lastPeriodIndex = file_len;
    for (int i = 0; i < file_len; i++) {
        if (file[i] == '\\' || file[i] == '/') {
            lastSlashIndex = i;
        } else if (file[i] == '.') {
            lastPeriodIndex = i;
        }
    }

    fontWasUpdated = true;
    SDL_snprintf(fontNameNoExtension, sizeof(fontNameNoExtension) / sizeof(fontNameNoExtension[0]), "%.*s%0.1f", lastPeriodIndex - (lastSlashIndex + 1), &file[lastSlashIndex + 1], file_dialog_font_size);
    SDL_strlcpy(font_path, file, sizeof(font_path) / sizeof(font_path[0]));

    SDL_UnlockMutex(fontMutex);
}

static void SDLCALL font_fallback_callback(void* userdata, const char* const* filelist, int filter) {
    if (!filelist) {
        SDL_Log("Failed to get font file: %s", SDL_GetError());
        return;
    } else if (*filelist == NULL) {
        SDL_Log("No file selected.\n");
        return;
    }

    const char* file = filelist[0];
    int file_len = SDL_strlen(file);
    int lastSlashIndex = -1;
    int lastPeriodIndex = file_len;
    for (int i = 0; i < file_len; i++) {
        if (file[i] == '\\' || file[i] == '/') {
            lastSlashIndex = i;
        } else if (file[i] == '.') {
            lastPeriodIndex = i;
        }
    }

    SDL_LockMutex(fontMutex);

    fallbackWasUpdated = true;
    SDL_snprintf(fallbackNameNoExtensions, sizeof(fallbackNameNoExtensions) / sizeof(fallbackNameNoExtensions[0]), "%.*s%0.1f", lastPeriodIndex - (lastSlashIndex + 1), &file[lastSlashIndex + 1], file_dialog_font_size);
    SDL_strlcpy(fallbackPath, file, sizeof(fallbackPath) / sizeof(fallbackPath[0]));

    SDL_UnlockMutex(fontMutex);
}

SDL_AppResult SDL_AppInit(void** appstate, int argc, char** argv) {
    AppContextInit(
        &appContext, "main",
        APP_CONTEXT_DEVICE_DRIVER_AGNOSTIC,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY,
        false,
        1'000'000);
    AppContextSetSwapchainParameters(&appContext, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
    AppContextSetLatencyEasing(&appContext, 3);

    FontRegistryCreate(&fontRegistry, &appContext);
    FontRegistrySet(&fontRegistry, "Hack-Regular15", font_path, 60.0f);
#ifdef _WIN32
    TEXTAPI_AddFallbackFont(FontRegistryGet(&fontRegistry, "Hack-Regular15"), "C:\\WINDOWS\\FONTS\\SEGUIEMJ.TTF", 0);
#elif defined(__linux__)
    FontRegistrySet(&fontRegistry, "Noto-Sans-Emoji", "/home/cole/Fonts/Noto_Color_Emoji/NotoColorEmoji-Regular.ttf", 15.0f);
#endif

    InputContextCreate(&inputContext, &appContext, FontRegistryGet(&fontRegistry, "Hack-Regular15"), &RENDER_COLOR_MAKE(1.0, 1.0, 1.0, 1.0f), &RENDER_COLOR_MAKE(1.0, 1.0, 1.0, 1.0f), (InputContextLayout){.x = 0, .y = 0, .width = appContext.windowWidthPixels, .height = appContext.windowHeightPixels});
    InputContextSetLayoutMode(&inputContext, INPUT_CONTEXT_LAYOUT_MODE_SCROLLABLE);

    testFont = TEXTAPI_LoadFont(appContext.textContext, font_path, 0, 15.0f, 96 * appContext.displayScale, 96 * appContext.displayScale);

    GPUTextCreate(&fpsText, &appContext, testFont, "FPS:", 0, &RENDER_COLOR_MAKE(1.0, 1.0, 1.0, 1.0));
    GPUTextCreate(&fontNameText, &appContext, testFont, "Font: Hack-Regular15", 0, &RENDER_COLOR_MAKE(1.0, 1.0, 1.0, 1.0));

    fontMutex = SDL_CreateMutex();

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate) {
    if (SDL_TryLockMutex(fontMutex)) {
        if (fontWasUpdated == true) {
            fontWasUpdated = false;
            FontRegistrySet(&fontRegistry, fontNameNoExtension, font_path, file_dialog_font_size);
            InputContextSetFont(&inputContext, FontRegistryGet(&fontRegistry, fontNameNoExtension));

            char tempBuff[256];
            SDL_snprintf(tempBuff, 256, "Font: %s", fontNameNoExtension);
            GPUTextUpdate(&fontNameText, tempBuff, 0);
        }

        if (fallbackWasUpdated == true) {
            fallbackWasUpdated = false;
            TEXTAPI_ClearFallbackFonts(inputContext.font);
            TEXTAPI_AddFallbackFont(inputContext.font, fallbackPath, 0);
        }
        SDL_UnlockMutex(fontMutex);
    }

    AppContextUpdate(&appContext);
    InputContextRefresh(&inputContext);

    RenderContext renderContext = {0};
    renderContext.texture = NULL;

    if (RenderContextBegin(&renderContext, &appContext, NULL)) {
        static char buff[200] = {0};
        static int buffLen = 0;
        static double fps_counter = 0.0;
        static int frame_counter = 0;
        static double fps_time_tracker = 0.0;

        fps_counter += 1.0 / appContext.frameDeltaTime;
        fps_time_tracker += appContext.frameDeltaTime;
        frame_counter++;

        if (fps_time_tracker >= 0.2) {
            SDL_snprintf(buff, 200, "FPS: %d", (int)(fps_counter / (double)frame_counter));

            GPUTextUpdate(&fpsText, buff, buffLen);

            fps_counter = 0.0;
            frame_counter = 0;
            fps_time_tracker = 0.0;
        }

        InputContextUpdateLayout(&inputContext, (InputContextLayout){.x = 0, .y = 0, .width = renderContext.renderWidth, .height = renderContext.renderHeight});

        DrawText(&renderContext, &fpsText, (float[2]){renderContext.renderWidth - fpsText.width, renderContext.renderHeight - fpsText.height});
        DrawText(&renderContext, &fontNameText, (float[2]){0, renderContext.renderHeight - fpsText.height});
        DrawInputContext(&renderContext, &inputContext);

        RenderContextEnd(&renderContext);
    }

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    if (event->type == SDL_EVENT_QUIT) {
        return SDL_APP_SUCCESS;
    } else if (event->type == SDL_EVENT_KEY_DOWN) {
        const bool* key_states = SDL_GetKeyboardState(NULL);
        switch (event->key.key) {
        case SDLK_O: {
            if (key_states[SDL_SCANCODE_LCTRL] == true) {
                SDL_ShowOpenFileDialog(
                    file_dialog_callback,
                    NULL,
                    appContext.window, NULL, 0, NULL, false);
            }
        } break;

        case SDLK_F: {
            if (key_states[SDL_SCANCODE_LCTRL] == true) {
                SDL_ShowOpenFileDialog(
                    font_fallback_callback,
                    NULL,
                    appContext.window, NULL, 0, NULL, false);
            }
        } break;
        }
    } else if (event->type == SDL_EVENT_WINDOW_RESIZED) {
        int windowWidth, windowHeight;
        SDL_GetWindowSizeInPixels(appContext.window, &windowWidth, &windowHeight);
        InputContextUpdateLayout(&inputContext, (InputContextLayout){.x = 0, .y = 0, .width = windowWidth, .height = windowHeight});
    }

    InputContextProcessEvent(&inputContext, event);

    AppContextProcessEvent(&appContext, event);

    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* appstate, SDL_AppResult result) {
    SDL_DestroyMutex(fontMutex);

    GPUTextDestroy(&fpsText);
    GPUTextDestroy(&fontNameText);

    InputContextDestroy(&inputContext);

    FontRegistryDestroy(&fontRegistry);

    TEXTAPI_CloseFont(testFont);

    AppContextTerminate(&appContext);
}