add_library(essekstudio_engine STATIC
    src/AudioStatus.cpp
    src/DevicePreferences.cpp
    src/TestToneRenderer.cpp
    src/TransportClock.cpp
    src/WavDecoder.cpp
    src/SnapshotCompiler.cpp
    src/ClipMixer.cpp
    src/MixerEngine.cpp
    src/Sampler.cpp
    src/PatternPlayback.cpp
    src/PianoRollPlayback.cpp
    src/SnapshotMailbox.cpp
    src/ProjectIo.cpp
    src/AudioEngine.cpp
    src/OfflineRenderer.cpp
    src/SampleWorkflow.cpp
    src/MidiImport.cpp
    src/LiveMidi.cpp
    src/MidiRecording.cpp
    src/HostedProcessor.cpp
    src/PluginRuntimeHost.cpp
    src/PluginCatalog.cpp
    src/Vst3HostedProcessor.cpp
)

target_include_directories(essekstudio_engine
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_definitions(essekstudio_engine
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_ASIO=0
        JUCE_WASAPI=1
        JUCE_DIRECTSOUND=1
        JUCE_PLUGINHOST_VST=0
        JUCE_PLUGINHOST_VST3=1
        JUCE_PLUGINHOST_AU=0
        JUCE_PLUGINHOST_LADSPA=0
        JUCE_PLUGINHOST_LV2=0
)

target_link_libraries(essekstudio_engine
    PUBLIC
        essekstudio_core
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_basics
        juce::juce_audio_processors
        juce::juce_recommended_config_flags
)

essekstudio_configure_target(essekstudio_engine)
