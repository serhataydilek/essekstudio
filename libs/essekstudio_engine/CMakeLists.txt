add_library(essekstudio_engine STATIC
    src/AudioStatus.cpp
    src/TestToneRenderer.cpp
)

target_include_directories(essekstudio_engine
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

essekstudio_configure_target(essekstudio_engine)
