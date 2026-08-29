#include <essekstudio/engine/MidiImport.h>
#include <essekstudio/core/PianoRollSequence.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <unordered_set>
#include <utility>

namespace essekstudio::engine {
namespace {

[[nodiscard]] bool equalsIgnoreCase(std::string_view text, std::string_view expected) noexcept
{
    if (text.size() != expected.size())
        return false;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        const auto left = static_cast<unsigned char>(text[i]);
        const auto right = static_cast<unsigned char>(expected[i]);
        if (std::tolower(left) != std::tolower(right))
            return false;
    }
    return true;
}

[[nodiscard]] std::string_view extensionOf(std::string_view name) noexcept
{
    const auto dot = name.rfind('.');
    if (dot == std::string_view::npos || dot + 1 >= name.size())
        return {};
    return name.substr(dot);
}

[[nodiscard]] std::string trimCopy(std::string name)
{
    auto isSpace = [](unsigned char ch) { return std::isspace(ch) != 0; };
    while (!name.empty() && isSpace(static_cast<unsigned char>(name.front())))
        name.erase(name.begin());
    while (!name.empty() && isSpace(static_cast<unsigned char>(name.back())))
        name.pop_back();
    return name;
}

[[nodiscard]] std::string truncateUtf8(std::string_view text, std::size_t maxBytes)
{
    if (text.size() <= maxBytes)
        return std::string(text);

    std::size_t i = 0;
    while (i < text.size())
    {
        const auto lead = static_cast<unsigned char>(text[i]);
        std::size_t width = 1;
        if ((lead & 0x80) == 0)
            width = 1;
        else if ((lead & 0xE0) == 0xC0)
            width = 2;
        else if ((lead & 0xF0) == 0xE0)
            width = 3;
        else if ((lead & 0xF8) == 0xF0)
            width = 4;
        else
        {
            ++i;
            continue;
        }
        if (i + width > text.size() || i + width > maxBytes)
            break;
        i += width;
    }
    return std::string(text.substr(0, i));
}

[[nodiscard]] std::string fitSequenceName(std::string name)
{
    name = trimCopy(std::move(name));
    if (core::isValidSequenceName(name))
        return name;
    name = trimCopy(truncateUtf8(name, static_cast<std::size_t>(core::maxSequenceNameBytes)));
    if (core::isValidSequenceName(name))
        return name;
    return "MIDI";
}

[[nodiscard]] MidiImportResult failParse(std::string error)
{
    MidiImportResult result;
    result.error = std::move(error);
    return result;
}

[[nodiscard]] MidiImportApplyResult failApply(std::string error, std::string warning = {})
{
    MidiImportApplyResult result;
    result.error = std::move(error);
    result.warning = std::move(warning);
    result.message = result.error;
    return result;
}

[[nodiscard]] std::int64_t fileTickFromStamp(double stamp) noexcept
{
    if (!(stamp >= 0.0) || !std::isfinite(stamp))
        return -1;
    if (stamp > static_cast<double>(std::numeric_limits<std::int64_t>::max()))
        return -1;
    return std::llround(stamp);
}

[[nodiscard]] std::string buildWarning(const MidiImportResult& plan)
{
    std::string warning;
    auto append = [&](const std::string& part)
    {
        if (part.empty())
            return;
        if (!warning.empty())
            warning += "; ";
        warning += part;
    };
    if (plan.unmatchedNoteOns > 0)
        append(std::to_string(plan.unmatchedNoteOns) + " unmatched note-on event(s) skipped");
    if (plan.orphanNoteOffs > 0)
        append(std::to_string(plan.orphanNoteOffs) + " orphan note-off event(s) ignored");
    if (plan.skippedMalformed > 0)
        append(std::to_string(plan.skippedMalformed) + " malformed note(s) skipped");
    if (!plan.warning.empty())
        append(plan.warning);
    return warning;
}

[[nodiscard]] bool convertPairedNote(std::int64_t onFileTick,
                                     std::int64_t offFileTick,
                                     std::int64_t filePpq,
                                     MidiImportedNote& note,
                                     std::string& error)
{
    if (offFileTick <= onFileTick)
        return false;

    core::MusicalTick onTick = 0;
    core::MusicalTick offTick = 0;
    if (!core::convertMidiTickToInternal(onFileTick, filePpq, onTick)
        || !core::convertMidiTickToInternal(offFileTick, filePpq, offTick))
    {
        error = "MIDI note timing overflowed the internal tick domain";
        return false;
    }

    core::MusicalTick length = 0;
    if (offTick <= onTick)
        length = 1;
    else
        length = offTick - onTick;

    if (!core::isValidNoteSpan(onTick, length))
    {
        error = "converted MIDI note exceeds supported project timing bounds";
        return false;
    }

    note.startTick = onTick;
    note.lengthTicks = length;
    return true;
}

} // namespace

bool isSupportedMidiFileName(std::string_view name) noexcept
{
    const auto ext = extensionOf(name);
    return equalsIgnoreCase(ext, ".mid") || equalsIgnoreCase(ext, ".midi");
}

bool isSupportedMidiPath(const std::string& path)
{
    if (path.empty())
        return false;
    return juce::File(path).hasFileExtension(".mid;.midi");
}

std::string importedSequenceName(const std::string& fileStem,
                                 const MidiImportedTrack& track,
                                 int importedTrackCount)
{
    auto stem = fitSequenceName(fileStem.empty() ? "MIDI" : fileStem);
    const auto usefulTrack = trimCopy(track.trackName);

    if (importedTrackCount <= 1)
        return stem;

    if (!usefulTrack.empty())
        return fitSequenceName(stem + " - " + usefulTrack);
    return fitSequenceName(stem + " - Track " + std::to_string(track.sourceTrackIndex + 1));
}

MidiImportResult parseMidiFile(const std::string& path)
{
    if (!isSupportedMidiPath(path))
        return failParse("unsupported MIDI file");

    const juce::File file(path);
    if (!file.existsAsFile())
        return failParse("malformed MIDI file");

    auto stream = file.createInputStream();
    if (stream == nullptr)
        return failParse("malformed MIDI file");

    juce::MidiFile midi;
    int midiType = -1;
    if (!midi.readFrom(*stream, true, &midiType))
        return failParse("malformed MIDI file");

    const auto timeFormat = midi.getTimeFormat();
    if (timeFormat <= 0)
        return failParse("unsupported MIDI timing format");

    MidiImportResult result;
    result.ok = true;
    result.filePpq = timeFormat;
    result.fileStem = file.getFileNameWithoutExtension().toStdString();

    for (int trackIndex = 0; trackIndex < midi.getNumTracks(); ++trackIndex)
    {
        const auto* sequence = midi.getTrack(trackIndex);
        if (sequence == nullptr)
            continue;

        MidiImportedTrack imported;
        imported.sourceTrackIndex = trackIndex;
        std::unordered_set<const juce::MidiMessageSequence::MidiEventHolder*> usedOffs;

        for (int eventIndex = 0; eventIndex < sequence->getNumEvents(); ++eventIndex)
        {
            auto* holder = sequence->getEventPointer(eventIndex);
            if (holder == nullptr)
                continue;
            const auto& message = holder->message;

            if (message.isTrackNameEvent() && imported.trackName.empty())
                imported.trackName = trimCopy(message.getTextFromTextMetaEvent().toStdString());

            if (message.isNoteOn())
            {
                if (holder->noteOffObject == nullptr)
                {
                    ++result.unmatchedNoteOns;
                    continue;
                }

                const auto onFile = fileTickFromStamp(message.getTimeStamp());
                const auto offFile = fileTickFromStamp(holder->noteOffObject->message.getTimeStamp());
                if (onFile < 0 || offFile < 0)
                    return failParse("malformed MIDI file");

                usedOffs.insert(holder->noteOffObject);

                if (offFile <= onFile)
                {
                    ++result.skippedMalformed;
                    continue;
                }

                MidiImportedNote note;
                note.pitch = message.getNoteNumber();
                note.velocity = static_cast<int>(message.getVelocity());
                if (!core::isValidNotePitch(note.pitch) || !core::isValidNoteVelocity(note.velocity))
                    return failParse("MIDI note pitch or velocity is out of range");

                std::string spanError;
                if (!convertPairedNote(onFile, offFile, result.filePpq, note, spanError))
                {
                    if (spanError.empty())
                    {
                        ++result.skippedMalformed;
                        continue;
                    }
                    return failParse(std::move(spanError));
                }

                imported.notes.push_back(note);
                if (static_cast<int>(imported.notes.size()) > core::maxNotesPerSequence)
                    return failParse("too many notes in a MIDI track");
            }
        }

        for (int eventIndex = 0; eventIndex < sequence->getNumEvents(); ++eventIndex)
        {
            auto* holder = sequence->getEventPointer(eventIndex);
            if (holder == nullptr)
                continue;
            if (holder->message.isNoteOff() && usedOffs.count(holder) == 0)
                ++result.orphanNoteOffs;
        }

        if (imported.notes.empty())
            continue;
        result.tracks.push_back(std::move(imported));
    }

    result.warning = buildWarning(result);
    return result;
}

MidiImportApplyResult applyMidiImport(core::ProjectDocument& document,
                                      const MidiImportResult& plan,
                                      MidiImportDestination destination,
                                      core::MusicalTick arrangementStartTick)
{
    if (!plan.ok)
        return failApply(plan.error.empty() ? "MIDI import failed" : plan.error, plan.warning);
    if (plan.tracks.empty())
        return failApply("no note-bearing tracks", plan.warning);

    const auto currentSequences = static_cast<int>(document.pianoRollSequences().size());
    const auto importedCount = static_cast<int>(plan.tracks.size());
    if (currentSequences > core::maxProjectPianoRollSequences
        || importedCount > core::maxProjectPianoRollSequences - currentSequences)
        return failApply("too many sequences", plan.warning);

    for (const auto& track : plan.tracks)
    {
        if (static_cast<int>(track.notes.size()) > core::maxNotesPerSequence)
            return failApply("too many notes in a MIDI track", plan.warning);
    }

    if (destination == MidiImportDestination::ArrangementPianoRollLane)
    {
        if (!core::isValidPianoRollClipPlacement(arrangementStartTick, core::ticksPerSixteenth))
            return failApply("invalid arrangement drop position", plan.warning);
        const auto currentClips = static_cast<int>(document.pianoRollClips().size());
        if (currentClips > core::maxPianoRollClips
            || importedCount > core::maxPianoRollClips - currentClips)
            return failApply("too many Piano Roll clips", plan.warning);
    }

    auto before = document.contents();
    const auto restore = [&]()
    {
        std::string restoreError;
        document.replaceValidated(before, restoreError);
    };

    MidiImportApplyResult result;
    result.warning = plan.warning;
    core::EntityId firstId;

    for (const auto& track : plan.tracks)
    {
        const auto sequenceId = document.createPianoRollSequence();
        auto* sequence = document.findPianoRollSequence(sequenceId);
        if (sequenceId.empty() || sequence == nullptr)
        {
            restore();
            return failApply("Piano Roll sequence could not be created", plan.warning);
        }

        const auto name = importedSequenceName(plan.fileStem, track, importedCount);
        if (!sequence->setName(name))
        {
            restore();
            return failApply("imported sequence name is invalid", plan.warning);
        }
        sequence->setAssetId({});
        if (!sequence->setRootPitch(core::defaultRootPitch))
        {
            restore();
            return failApply("imported sequence root pitch is invalid", plan.warning);
        }
        sequence->setMixerChannelId(document.defaultMixerChannelId());

        for (const auto& note : track.notes)
        {
            const auto noteId = sequence->addNote(note.startTick, note.lengthTicks, note.pitch, note.velocity);
            if (noteId.empty())
            {
                restore();
                return failApply("imported MIDI note could not be stored", plan.warning);
            }
        }

        if (firstId.empty())
            firstId = sequenceId;
        result.sequenceIds.push_back(sequenceId);

        if (destination == MidiImportDestination::ArrangementPianoRollLane)
        {
            const auto length = std::max(sequence->endTick(), core::ticksPerSixteenth);
            const auto clipId = document.addPianoRollClip(sequenceId, arrangementStartTick, length);
            if (clipId.empty())
            {
                restore();
                return failApply("Piano Roll clip could not be created", plan.warning);
            }
            result.clipIds.push_back(clipId);
        }
    }

    if (!firstId.empty() && !document.selectPianoRollSequence(firstId))
    {
        restore();
        return failApply("imported sequence could not be selected", plan.warning);
    }

    result.ok = true;
    if (destination == MidiImportDestination::ArrangementPianoRollLane)
        result.message = "Imported MIDI to Arrangement (" + std::to_string(importedCount) + " sequence(s))";
    else
        result.message = "Imported MIDI to Piano Roll (" + std::to_string(importedCount) + " sequence(s))";
    if (!result.warning.empty())
        result.message += " — " + result.warning;
    return result;
}

MidiImportApplyResult importMidiToPianoRoll(core::ProjectDocument& document, const std::string& path)
{
    const auto plan = parseMidiFile(path);
    if (!plan.ok)
        return failApply(plan.error.empty() ? "malformed MIDI file" : plan.error);
    return applyMidiImport(document, plan, MidiImportDestination::PianoRollWorkspace, 0);
}

MidiImportApplyResult importMidiToArrangement(core::ProjectDocument& document,
                                              const std::string& path,
                                              core::MusicalTick startTick)
{
    const auto plan = parseMidiFile(path);
    if (!plan.ok)
        return failApply(plan.error.empty() ? "malformed MIDI file" : plan.error);
    return applyMidiImport(document, plan, MidiImportDestination::ArrangementPianoRollLane, startTick);
}

MidiImportApplyResult rejectMidiToChannelRack()
{
    return failApply("Channel Rack does not accept MIDI files");
}

MidiImportApplyResult rejectMidiToArrangementAudio()
{
    return failApply("audio Arrangement lane does not accept MIDI files");
}

MidiImportApplyResult rejectMidiToMixer()
{
    return failApply("Mixer does not accept MIDI files");
}

} // namespace essekstudio::engine
