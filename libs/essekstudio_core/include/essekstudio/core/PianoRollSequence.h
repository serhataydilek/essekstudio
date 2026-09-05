#pragma once

#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/MusicalTime.h>

#include <essekstudio/core/Mixer.h>
#include <optional>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace essekstudio::core {

inline constexpr int maxNotesPerSequence = 65536;
inline constexpr int maxSequenceNameBytes = 64;
inline constexpr int maxProjectPianoRollSequences = 128;

[[nodiscard]] bool isValidSequenceName(std::string_view name) noexcept;

struct PianoRollNote
{
    EntityId id;
    MusicalTick startTick {0};
    MusicalTick lengthTicks {defaultNoteLengthTicks};
    int pitch {60};
    int velocity {defaultNoteVelocity};
    std::uint64_t insertionOrder {0};
};

// Persistent instrument identity and state reuse the hosted slot serialization contract.
// The enclosing sequence owns note targeting and mixer routing; no runtime pointers.
struct InstrumentInstance
{
    MixerFxSlot slot;
    bool missing {false};
};

// Project-owned pitched-note sequence. Identity is EntityId, not name or index.
class PianoRollSequence
{
public:
    PianoRollSequence();

    [[nodiscard]] const EntityId& id() const noexcept { return sequenceId; }
    [[nodiscard]] const std::string& name() const noexcept { return sequenceName; }
    [[nodiscard]] const EntityId& assetId() const noexcept { return sourceAssetId; }
    [[nodiscard]] const EntityId& mixerChannelId() const noexcept { return mixerId; }
    [[nodiscard]] int rootPitch() const noexcept { return root; }
    [[nodiscard]] MusicalTick endTick() const noexcept;
    [[nodiscard]] const std::vector<PianoRollNote>& notes() const noexcept { return noteList; }
    [[nodiscard]] const PianoRollNote* findNote(const EntityId& noteId) const noexcept;
    [[nodiscard]] PianoRollNote* findNote(const EntityId& noteId) noexcept;
    [[nodiscard]] std::vector<PianoRollNote> notesInMusicalOrder() const;

    [[nodiscard]] const std::optional<InstrumentInstance>& instrument() const noexcept { return hostedInstrument; }
    [[nodiscard]] std::optional<InstrumentInstance>& instrument() noexcept { return hostedInstrument; }
    bool assignInstrument(MixerFxPluginDescriptor descriptor, std::vector<std::uint8_t> state = {});
    void clearInstrument() noexcept { hostedInstrument.reset(); }
    bool setName(std::string name);
    void setAssetId(EntityId assetId);
    void setMixerChannelId(EntityId mixerChannelId);
    bool setRootPitch(int pitch);

    EntityId addNote(MusicalTick startTick, MusicalTick lengthTicks, int pitch, int velocity);
    bool removeNote(const EntityId& noteId);
    bool moveNote(const EntityId& noteId, MusicalTick newStartTick, int newPitch);
    bool resizeNote(const EntityId& noteId, MusicalTick newLengthTicks);
    bool setNoteVelocity(const EntityId& noteId, int velocity);
    bool editNote(const EntityId& noteId,
                  MusicalTick newStartTick,
                  MusicalTick newLengthTicks,
                  int newPitch,
                  int newVelocity);

    // Load helper. Storage order becomes insertionOrder 0..n-1.
    bool adoptPersisted(EntityId id,
                        std::string name,
                        EntityId assetId,
                        EntityId mixerChannelId,
                        int rootPitch,
                        std::vector<PianoRollNote> notes,
                        std::string& error);
    void assignFreshIdentities();

private:
    std::optional<InstrumentInstance> hostedInstrument;
    EntityId sequenceId;
    std::string sequenceName {"Piano Roll"};
    EntityId sourceAssetId;
    EntityId mixerId;
    int root {defaultRootPitch};
    std::vector<PianoRollNote> noteList;
    std::uint64_t nextInsertion {0};
};

// UI/editor helper. Snap and selected note are session state. Musical data lives on ProjectDocument
// when bound; otherwise a local sequence is used for domain tests.
class ProjectDocument;

class PianoRollEditor
{
public:
    PianoRollEditor() = default;
    explicit PianoRollEditor(ProjectDocument& document);

    void bind(ProjectDocument& document);
    [[nodiscard]] PianoRollSequence& sequence();
    [[nodiscard]] const PianoRollSequence& sequence() const;

    [[nodiscard]] const EntityId& selectedNoteId() const noexcept { return selectedId; }
    [[nodiscard]] MusicalTick snapTicks() const noexcept { return snap; }
    [[nodiscard]] const PianoRollNote* selectedNote() const;

    void resetEditorState();
    void resetSession();
    void setSnapTicks(MusicalTick ticks) noexcept;
    bool selectNote(const EntityId& noteId);
    void clearSelection() noexcept;

    EntityId addNoteAt(MusicalTick unsnappedStart, int pitch);
    bool moveSelected(MusicalTick newStartTick, int newPitch);
    bool resizeSelected(MusicalTick newLengthTicks);
    bool setSelectedVelocity(int velocity);
    bool editSelected(MusicalTick newStartTick, MusicalTick newLengthTicks, int newPitch, int newVelocity);
    bool removeSelected();
    void setAssetId(EntityId assetId);
    bool setRootPitch(int pitch);

private:
    ProjectDocument* document {nullptr};
    PianoRollSequence owned;
    EntityId selectedId;
    MusicalTick snap {ticksPerSixteenth};
};

}
