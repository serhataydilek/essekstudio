#include <essekstudio/core/PianoRollSequence.h>

#include <algorithm>
#include <cctype>
#include <utility>

namespace essekstudio::core {
namespace {

std::string trimName(std::string name)
{
    auto isSpace = [](unsigned char ch) { return std::isspace(ch) != 0; };
    while (!name.empty() && isSpace(static_cast<unsigned char>(name.front())))
        name.erase(name.begin());
    while (!name.empty() && isSpace(static_cast<unsigned char>(name.back())))
        name.pop_back();
    return name;
}

} // namespace

PianoRollSequence::PianoRollSequence()
    : sequenceId(makeEntityId())
{
}

const PianoRollNote* PianoRollSequence::findNote(const EntityId& noteId) const noexcept
{
    if (noteId.empty())
        return nullptr;
    for (const auto& note : noteList)
    {
        if (note.id == noteId)
            return &note;
    }
    return nullptr;
}

PianoRollNote* PianoRollSequence::findNote(const EntityId& noteId) noexcept
{
    return const_cast<PianoRollNote*>(std::as_const(*this).findNote(noteId));
}

std::vector<PianoRollNote> PianoRollSequence::notesInMusicalOrder() const
{
    auto ordered = noteList;
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const PianoRollNote& left, const PianoRollNote& right)
                     {
                         if (left.startTick != right.startTick)
                             return left.startTick < right.startTick;
                         if (left.pitch != right.pitch)
                             return left.pitch < right.pitch;
                         return left.insertionOrder < right.insertionOrder;
                     });
    return ordered;
}

bool PianoRollSequence::setName(std::string name)
{
    name = trimName(std::move(name));
    if (name.empty() || name.size() > static_cast<std::size_t>(maxSequenceNameBytes))
        return false;
    sequenceName = std::move(name);
    return true;
}

void PianoRollSequence::setAssetId(EntityId assetId)
{
    sourceAssetId = std::move(assetId);
}

bool PianoRollSequence::setRootPitch(int pitch)
{
    if (!isValidNotePitch(pitch))
        return false;
    root = pitch;
    return true;
}

MusicalTick PianoRollSequence::endTick() const noexcept
{
    MusicalTick end = 0;
    for (const auto& note : noteList)
    {
        if (!isValidNoteSpan(note.startTick, note.lengthTicks))
            continue;
        const auto noteEnd = note.startTick + note.lengthTicks;
        if (noteEnd > end)
            end = noteEnd;
    }
    return end;
}

EntityId PianoRollSequence::addNote(MusicalTick startTick, MusicalTick lengthTicks, int pitch, int velocity)
{
    if (static_cast<int>(noteList.size()) >= maxNotesPerSequence)
        return {};
    if (!isValidNoteSpan(startTick, lengthTicks) || !isValidNotePitch(pitch) || !isValidNoteVelocity(velocity))
        return {};

    PianoRollNote note;
    note.id = makeEntityId();
    note.startTick = startTick;
    note.lengthTicks = lengthTicks;
    note.pitch = pitch;
    note.velocity = velocity;
    note.insertionOrder = nextInsertion++;
    noteList.push_back(std::move(note));
    return noteList.back().id;
}

bool PianoRollSequence::removeNote(const EntityId& noteId)
{
    for (auto it = noteList.begin(); it != noteList.end(); ++it)
    {
        if (it->id == noteId)
        {
            noteList.erase(it);
            return true;
        }
    }
    return false;
}

bool PianoRollSequence::moveNote(const EntityId& noteId, MusicalTick newStartTick, int newPitch)
{
    auto* note = findNote(noteId);
    if (note == nullptr)
        return false;
    if (!isValidNoteSpan(newStartTick, note->lengthTicks) || !isValidNotePitch(newPitch))
        return false;
    note->startTick = newStartTick;
    note->pitch = newPitch;
    return true;
}

bool PianoRollSequence::resizeNote(const EntityId& noteId, MusicalTick newLengthTicks)
{
    auto* note = findNote(noteId);
    if (note == nullptr)
        return false;
    if (!isValidNoteSpan(note->startTick, newLengthTicks))
        return false;
    note->lengthTicks = newLengthTicks;
    return true;
}

bool PianoRollSequence::setNoteVelocity(const EntityId& noteId, int velocity)
{
    auto* note = findNote(noteId);
    if (note == nullptr || !isValidNoteVelocity(velocity))
        return false;
    note->velocity = velocity;
    return true;
}

bool PianoRollSequence::editNote(const EntityId& noteId,
                                 MusicalTick newStartTick,
                                 MusicalTick newLengthTicks,
                                 int newPitch,
                                 int newVelocity)
{
    auto* note = findNote(noteId);
    if (note == nullptr)
        return false;
    if (!isValidNoteSpan(newStartTick, newLengthTicks)
        || !isValidNotePitch(newPitch)
        || !isValidNoteVelocity(newVelocity))
        return false;
    note->startTick = newStartTick;
    note->lengthTicks = newLengthTicks;
    note->pitch = newPitch;
    note->velocity = newVelocity;
    return true;
}

const PianoRollNote* PianoRollEditor::selectedNote() const noexcept
{
    return sequence.findNote(selectedId);
}

void PianoRollEditor::resetSession()
{
    sequence = PianoRollSequence {};
    selectedId = {};
}

void PianoRollEditor::setSnapTicks(MusicalTick ticks) noexcept
{
    if (ticks == ticksPerQuarter || ticks == ticksPerEighth
        || ticks == ticksPerSixteenth || ticks == ticksPerThirtySecond)
        snap = ticks;
}

bool PianoRollEditor::selectNote(const EntityId& noteId)
{
    if (sequence.findNote(noteId) == nullptr)
        return false;
    selectedId = noteId;
    return true;
}

void PianoRollEditor::clearSelection() noexcept
{
    selectedId = {};
}

EntityId PianoRollEditor::addNoteAt(MusicalTick unsnappedStart, int pitch)
{
    const auto start = snapMusicalTick(unsnappedStart < 0 ? 0 : unsnappedStart, snap);
    const auto length = snap > 0 ? snap : defaultNoteLengthTicks;
    const auto id = sequence.addNote(start, length, pitch, defaultNoteVelocity);
    if (!id.empty())
        selectedId = id;
    return id;
}

bool PianoRollEditor::moveSelected(MusicalTick newStartTick, int newPitch)
{
    if (!sequence.moveNote(selectedId, newStartTick, newPitch))
        return false;
    return true;
}

bool PianoRollEditor::resizeSelected(MusicalTick newLengthTicks)
{
    return sequence.resizeNote(selectedId, newLengthTicks);
}

bool PianoRollEditor::setSelectedVelocity(int velocity)
{
    return sequence.setNoteVelocity(selectedId, velocity);
}

bool PianoRollEditor::editSelected(MusicalTick newStartTick, MusicalTick newLengthTicks, int newPitch, int newVelocity)
{
    return sequence.editNote(selectedId, newStartTick, newLengthTicks, newPitch, newVelocity);
}

bool PianoRollEditor::removeSelected()
{
    if (!sequence.removeNote(selectedId))
        return false;
    selectedId = {};
    return true;
}

void PianoRollEditor::setAssetId(EntityId assetId)
{
    sequence.setAssetId(std::move(assetId));
}

bool PianoRollEditor::setRootPitch(int pitch)
{
    return sequence.setRootPitch(pitch);
}

}
