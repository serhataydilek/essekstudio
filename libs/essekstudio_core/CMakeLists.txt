add_library(essekstudio_core STATIC
    src/Version.cpp
    src/EntityId.cpp
    src/TimelineTime.cpp
    src/ProjectDocument.cpp
    src/Pattern.cpp
    src/Tempo.cpp
    src/Swing.cpp
    src/MusicalTime.cpp
    src/PianoRollSequence.cpp
    src/Mixer.cpp
    src/ProjectHistory.cpp
    src/ShortcutRouter.cpp
)

target_include_directories(essekstudio_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

essekstudio_configure_target(essekstudio_core)
