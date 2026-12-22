juce_add_gui_app(essekstudio_app
    PRODUCT_NAME "essekstudio_app"
    COMPANY_NAME "essekstudio"
    BUNDLE_ID "com.essekstudio.app"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
    VERSION 0.1.0
)

target_sources(essekstudio_app
    PRIVATE
        Main.cpp
        MainWindow.cpp
        MainWindow.h
        AudioFoundationComponent.cpp
        AudioFoundationComponent.h
        AudioFoundationProject.cpp
        Diagnostics.cpp
        Diagnostics.h
        ChannelRackComponent.cpp
        ChannelRackComponent.h
        PlaylistComponent.cpp
        PlaylistComponent.h
        PianoRollComponent.cpp
        PianoRollComponent.h
        MixerComponent.cpp
        MixerComponent.h
        BrowserComponent.cpp
        BrowserComponent.h
        SampleDrag.h
)

target_compile_definitions(essekstudio_app
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_PLUGINHOST_VST=0
        JUCE_PLUGINHOST_VST3=1
        JUCE_PLUGINHOST_AU=0
        JUCE_PLUGINHOST_LADSPA=0
        JUCE_PLUGINHOST_LV2=0
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:essekstudio_app,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:essekstudio_app,JUCE_VERSION>"
)

target_link_libraries(essekstudio_app
    PRIVATE
        essekstudio_core
        essekstudio_engine
        juce::juce_audio_utils
        juce::juce_gui_basics
        juce::juce_recommended_config_flags
)

if(WIN32)
    target_link_libraries(essekstudio_app PRIVATE dbghelp)
endif()

essekstudio_configure_target(essekstudio_app)
