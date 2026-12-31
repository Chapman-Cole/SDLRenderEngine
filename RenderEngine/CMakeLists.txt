add_library(RenderEngine STATIC
    src/AppContext.c 
    src/RenderContext.c 
    src/Shaders.c 
    src/GPUTransferContext.c 
    src/DrawFunctions.c 
    src/GPUText.c
    src/FontRegistry.c
    src/InputContext.c
    src/MemoryArena.c
    src/MemoryHeap.c
    src/HashMap.c
    src/TextAPI.c
 )

if (ENABLE_ASAN)
    if(WIN32)
        target_compile_options(RenderEngine PRIVATE /fsanitize=address)
        target_link_options(RenderEngine PRIVATE /INCREMENTAL:NO)
    elseif(UNIX)
        target_compile_options(RenderEngine PRIVATE -fsanitize=address -fno-omit-frame-pointer -g)
        target_link_options(RenderEngine PRIVATE -fsanitize=address)
    endif()
endif()

find_package(SDL3 REQUIRED)

# Vulkan is only required to get the macro for making the api version
find_package(Vulkan REQUIRED)

find_package(Freetype REQUIRED)

find_package(harfbuzz REQUIRED)

find_package(plutosvg REQUIRED)

find_package(plutovg REQUIRED)

target_include_directories(RenderEngine PUBLIC "include/" ${CMAKE_SOURCE_DIR})

if(UNIX)
    target_link_libraries(RenderEngine PRIVATE m)
endif()

target_link_libraries(RenderEngine PUBLIC SDL3::SDL3 PRIVATE Vulkan::Vulkan utf8proc::utf8proc Freetype::Freetype harfbuzz::harfbuzz plutosvg::plutosvg plutovg::plutovg)

add_dependencies(RenderEngine BuiltinShaders CompiledShaders)

