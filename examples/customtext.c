#define SDL_MAIN_USE_CALLBACKS
#include "SDL3/SDL.h"
#include "SDL3/SDL_main.h"
#include "SDLRenderEngine.h"
#include "TextAPI.h"
#include "plutovg.h"

AppContext appContext;

TEXTAPI_Font* font;

GPUText textObj1;
GPUText fpsDisplay;

GPUTexture* texture;
SDL_GPUSampler* sampler;

#ifdef _WIN32
static const char* default_font_path = "C:\\WINDOWS\\FONTS\\CONSOLA.TTF";
#elif defined(__linux__)
static const char* default_font_path = "";
#endif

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

    font = TEXTAPI_LoadFont(appContext.textContext, default_font_path, 0, 24.0f, 96 * appContext.displayScale, 96 * appContext.displayScale);

    GPUTextCreate(&textObj1, &appContext, font, "This is a test to see how well this works", 0, &RENDER_COLOR_MAKE(1.0f, 1.0f, 1.0f, 1.0f));
    TEXTAPI_MeasureText(textObj1.font, textObj1.string, textObj1.string_len, &textObj1.width, &textObj1.height);

    GPUTextCreate(&fpsDisplay, &appContext, font, "FPS", 0, &RENDER_COLOR_MAKE(1.0f, 1.0f, 1.0f, 1.0f));

    texture = GPUTexture_create(
        appContext.device,
        &(SDL_GPUTextureCreateInfo){
            .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .width = 400,
            .height = 400,
            .layer_count_or_depth = 1,
            .num_levels = 1,
            .type = SDL_GPU_TEXTURETYPE_2D,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .props = 0,
        });

    sampler = SDL_CreateGPUSampler(
        appContext.device,
        &(SDL_GPUSamplerCreateInfo){
            .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .min_filter = SDL_GPU_FILTER_LINEAR,
            .mag_filter = SDL_GPU_FILTER_LINEAR,
            .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        });

    plutovg_surface_t* surface = plutovg_surface_create(400, 400);
    plutovg_canvas_t* canvas = plutovg_canvas_create(surface);

    plutovg_canvas_set_rgba(canvas, 1, 1, 1, 1);
    plutovg_canvas_fill_rect(canvas, 0, 0, 400, 400);

    plutovg_surface_t* surface2 = plutovg_surface_create(50, 50);
    plutovg_canvas_t* canvas2 = plutovg_canvas_create(surface2);

    plutovg_canvas_set_rgba(canvas2, 1, 0, 0, 1);
    plutovg_canvas_circle(canvas2, 25, 25, 25);
    plutovg_canvas_fill(canvas2);

    plutovg_canvas_set_texture(canvas, surface2, PLUTOVG_TEXTURE_TYPE_PLAIN, 1, NULL);
    plutovg_canvas_paint(canvas);

    plutovg_canvas_destroy(canvas2);
    plutovg_surface_destroy(surface2);

    plutovg_gradient_stop_t stops[] = {
        {.color = {.r = 1, .g = 1, .b = 0, .a = 0.5}, .offset = 0},
        {.color = {.r = 1, .g = 0, .b = 0, .a = 0}, .offset = 1},
    };
    int num_stops = sizeof(stops) / sizeof(stops[0]);
    plutovg_spread_method_t spread_method = PLUTOVG_SPREAD_METHOD_PAD;

    plutovg_matrix_t matrix;
    plutovg_matrix_t rotate;
    plutovg_matrix_t translate;

    plutovg_matrix_init_translate(&matrix, 150, 150);
    plutovg_matrix_rotate(&matrix, -SDL_PI_F / 6.0f);
    plutovg_matrix_shear(&matrix, -10, 0);

    plutovg_canvas_set_matrix(canvas, &matrix);

    plutovg_canvas_set_rgba(canvas, 0, 0, 0, 1);
    plutovg_canvas_rect(canvas, -50, -50, 100, 100);
    plutovg_canvas_fill(canvas);

    TransferContextData new_data = GPUTransferContextAcquireStagingBuffer(&appContext.transferContext, 400 * 400 * 4);

    uint8_t* surface_data = plutovg_surface_get_data(surface);
    uint32_t surface_stride = plutovg_surface_get_stride(surface);
    for (uint32_t i = 0; i < 400; i++) {
        for (uint32_t j = 0; j < 400; j++) {
            ((uint8_t*)new_data.buffer)[(i * 400 * 4) + (j * 4) + 0] = surface_data[(i * surface_stride) + (j * 4) + 2];
            ((uint8_t*)new_data.buffer)[(i * 400 * 4) + (j * 4) + 1] = surface_data[(i * surface_stride) + (j * 4) + 1];
            ((uint8_t*)new_data.buffer)[(i * 400 * 4) + (j * 4) + 2] = surface_data[(i * surface_stride) + (j * 4) + 0];
            ((uint8_t*)new_data.buffer)[(i * 400 * 4) + (j * 4) + 3] = surface_data[(i * surface_stride) + (j * 4) + 3];
        }
    }

    GPUTransferContextUploadTexture(
        &appContext.transferContext,
        texture,
        new_data,
        &(TransferContextTextureUploadInfo){
            .w = 400,
            .h = 400,
            .d = 0,
            .layer = 0,
            .mip_level = 0,
            .src_pixels_per_row = 400,
            .src_rows_per_layer = 400,
            .x = 0,
            .y = 0,
            .z = 0,
        },
        true);

    plutovg_canvas_destroy(canvas);
    plutovg_surface_destroy(surface);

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

    DrawText(&renderContext, &textObj1, (float[2]){250, 250});
    DrawText(
        &renderContext,
        &fpsDisplay,
        (float[2]){
            100,
            100,
        });
    DrawRectangle(&renderContext, (float[2]){250, 250}, (float[2]){textObj1.width, textObj1.height}, &RENDER_COLOR_MAKE(0.0f, 1.0f, 0.0f, 0.7f));

    DrawTextureQuad(&renderContext, (float[2]){400, 400}, (float[2]){400, 400}, texture, sampler);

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

    GPUTexture_unref(texture);
    SDL_ReleaseGPUSampler(appContext.device, sampler);

    TEXTAPI_CloseFont(font);

    AppContextTerminate(&appContext);
}