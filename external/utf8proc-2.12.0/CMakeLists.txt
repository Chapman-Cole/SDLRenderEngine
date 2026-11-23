add_library(utf8proc STATIC
    utf8proc.c
)

target_include_directories(utf8proc PUBLIC ${CMAKE_SOURCE_DIR}/external/utf8proc-2.12.0)