#pragma once

#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/ProjectDocument.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace essekstudio::engine {

enum class MidiImportDestination
{
    PianoRollWorkspace,
    ArrangementPianoRollLane
};

struct MidiImportedNote
{
    core::MusicalTick startTick {0};
    core::MusicalTick lengthTicks {1};
    int pitch {60};
    int velocity {core::defaultNoteVelocity};
};

struct MidiImportedTrack
{
    int sourceTrackIndex {0};
    std::string trackName;
    std::vector<MidiImportedNote> notes;
};

struct MidiImportResult
{
    bool ok {false};
    std::string error;
    std::string warning;
    std::string fileStem;
    std::int64_t filePpq {0};
    int unmatchedNoteOns {0};
    int orphanNoteOffs {0};
    int skippedMalformed {0};
    std::vector<MidiImportedTrack> tracks;
};

struct MidiImportApplyResult
{
    bool ok {false};
    std::string error;
    std::string warning;
    std::string message;
    std::vector<core::EntityId> sequenceIds;
    std::vector<core::EntityId> clipIds;
};

[[nodiscard]] bool isSupportedMidiFileName(std::string_view name) noexcept;
[[nodiscard]] bool isSupportedMidiPath(const std::string& path);

// Parse/convert a Standard MIDI File into a temporary plan. Does not mutate ProjectDocument.
// Positive PPQ time division only. SMPTE/timecode is rejected. Note events only.
[[nodiscard]] MidiImportResult parseMidiFile(const std::string& path);

// Apply a successful parse plan. Atomic: failure restores the document and creates no objects.
[[nodiscard]] MidiImportApplyResult applyMidiImport(core::ProjectDocument& document,
                                                    const MidiImportResult& plan,
                                                    MidiImportDestination destination,
                                                    core::MusicalTick arrangementStartTick);

[[nodiscard]] MidiImportApplyResult importMidiToPianoRoll(core::ProjectDocument& document,
                                                          const std::string& path);
[[nodiscard]] MidiImportApplyResult importMidiToArrangement(core::ProjectDocument& document,
                                                            const std::string& path,
                                                            core::MusicalTick startTick);

// Invalid drop targets. Never mutate the project.
[[nodiscard]] MidiImportApplyResult rejectMidiToChannelRack();
[[nodiscard]] MidiImportApplyResult rejectMidiToArrangementAudio();
[[nodiscard]] MidiImportApplyResult rejectMidiToMixer();

[[nodiscard]] std::string importedSequenceName(const std::string& fileStem,
                                               const MidiImportedTrack& track,
                                               int importedTrackCount);

} // namespace essekstudio::engine
