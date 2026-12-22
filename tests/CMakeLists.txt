add_executable(essekstudio_tests
    CoreSmokeTests.cpp
    AudioStatusTests.cpp
    DevicePreferencesTests.cpp
    TestToneRendererTests.cpp
    TransportClockTests.cpp
    ProjectDocumentTests.cpp
    ClipPlaybackTests.cpp
    ProjectPersistenceTests.cpp
    ClipGainPanLoopTests.cpp
    OfflineExportTests.cpp
    SamplerTests.cpp
    PatternTests.cpp
    PatternPlaybackTests.cpp
    PatternPersistenceTests.cpp
    ArrangementTests.cpp
    VelocitySwingTests.cpp
    PianoRollTests.cpp
    PianoRollPlaybackTests.cpp
    PianoRollPersistenceTests.cpp
    PianoRollArrangementTests.cpp
    MixerTests.cpp
    MixerFxTests.cpp
    SampleWorkflowTests.cpp
    MidiImportTests.cpp
    LiveMidiTests.cpp
    MidiRecordingTests.cpp
    HostedPluginTests.cpp
    HostedInstrumentTests.cpp
    ProjectHistoryTests.cpp
    WorkSafetyTests.cpp
)

target_link_libraries(essekstudio_tests
    PRIVATE
        essekstudio_core
        essekstudio_engine
        Catch2::Catch2WithMain
)

essekstudio_configure_target(essekstudio_tests)

include(Catch)
catch_discover_tests(essekstudio_tests DISCOVERY_MODE PRE_TEST)
