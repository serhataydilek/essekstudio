#include <essekstudio/engine/PianoRollPlayback.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/Tempo.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace essekstudio::engine {

bool phaseIncrementForSemitones(int semitones, std::uint64_t& out) noexcept
{
    out = 0;
    if (semitones == 0)
    {
        out = phaseOneQ32;
        return true;
    }

    if (semitones % 12 == 0)
    {
        const int octaves = semitones / 12;
        if (octaves > 0)
        {
            if (octaves >= 32)
                return false;
            out = phaseOneQ32 << static_cast<unsigned>(octaves);
            return true;
        }
        const int down = -octaves;
        if (down >= 32)
            return false;
        out = phaseOneQ32 >> static_cast<unsigned>(down);
        return out > 0;
    }

    const double ratio = std::exp2(static_cast<double>(semitones) / 12.0);
    if (!std::isfinite(ratio) || ratio <= 0.0)
        return false;
    const double scaled = ratio * static_cast<double>(phaseOneQ32);
    if (!(scaled >= 1.0) || scaled > static_cast<double>(std::numeric_limits<std::uint64_t>::max()))
        return false;
    const auto rounded = std::llround(scaled);
    if (rounded <= 0)
        return false;
    out = static_cast<std::uint64_t>(rounded);
    return true;
}

void compilePreparedPianoRoll(const core::PianoRollSequence& sequence,
                              std::int64_t milliBpm,
                              std::int64_t sampleRate,
                              const std::unordered_map<std::string, int>& samplerIndexByAsset,
                              int mixerChannelIndex,
                              PreparedPianoRoll& out,
                              std::string& warning)
{
    out = PreparedPianoRoll {};
    out.milliBpm = milliBpm;
    out.sampleRate = sampleRate;
    out.rootPitch = sequence.rootPitch();

    if (!core::isValidMilliBpm(milliBpm) || sampleRate <= 0 || !core::isValidNotePitch(out.rootPitch))
    {
        out.milliBpm = 0;
        out.sampleRate = 0;
        out.rootPitch = core::defaultRootPitch;
        return;
    }

    if (sequence.instrument() || sequence.assetId().empty())
        return;

    const auto sourceIt = samplerIndexByAsset.find(sequence.assetId().value);
    if (sourceIt == samplerIndexByAsset.end())
    {
        warning = "Piano Roll source is silent because the asset is unavailable.";
        return;
    }

    const auto ordered = sequence.notesInMusicalOrder();
    out.notes.reserve(ordered.size());
    std::uint64_t order = 0;
    for (const auto& note : ordered)
    {
        if (static_cast<int>(out.notes.size()) >= core::maxNotesPerSequence)
        {
            warning = "Piano Roll note list exceeded the compile-time bound.";
            break;
        }

        const auto on = core::sampleForMusicalTick(note.startTick, sampleRate, milliBpm);
        if (note.lengthTicks > std::numeric_limits<core::MusicalTick>::max() - note.startTick)
            continue;
        const auto endTick = note.startTick + note.lengthTicks;
        const auto off = core::sampleForMusicalTick(endTick, sampleRate, milliBpm);
        if (off <= on)
            continue;

        std::uint64_t increment = 0;
        if (!phaseIncrementForSemitones(note.pitch - out.rootPitch, increment))
        {
            warning = "Piano Roll note pitch increment could not be prepared.";
            continue;
        }

        PreparedPianoRollNote prepared;
        prepared.startTick = note.startTick;
        prepared.lengthTicks = note.lengthTicks;
        prepared.noteOnSample = on;
        prepared.noteOffSample = off;
        prepared.sourceIndex = sourceIt->second;
        prepared.orderIndex = order++;
        prepared.phaseIncrementQ32 = increment;
        prepared.gain = core::stepVelocityToGain(note.velocity);
        prepared.mixerChannelIndex = mixerChannelIndex;
        out.notes.push_back(prepared);
    }

    std::sort(out.notes.begin(), out.notes.end(),
              [](const PreparedPianoRollNote& left, const PreparedPianoRollNote& right)
              {
                  if (left.noteOnSample != right.noteOnSample)
                      return left.noteOnSample < right.noteOnSample;
                  if (left.orderIndex != right.orderIndex)
                      return left.orderIndex < right.orderIndex;
                  return left.sourceIndex < right.sourceIndex;
              });
}

bool pianoRollArrangementOccurrence(core::MusicalTick clipStartTick,
                                     core::MusicalTick clipLengthTicks,
                                     const PreparedPianoRollNote& note,
                                     std::int64_t sampleRate,
                                     std::int64_t milliBpm,
                                     std::int64_t& onSample,
                                     std::int64_t& offSample) noexcept
{
    onSample = 0;
    offSample = 0;
    if (clipLengthTicks < 1 || note.startTick < 0 || note.startTick >= clipLengthTicks)
        return false;
    if (clipStartTick < 0 || clipStartTick > std::numeric_limits<core::MusicalTick>::max() - note.startTick)
        return false;
    const auto globalOn = clipStartTick + note.startTick;
    if (note.lengthTicks < 1 || note.lengthTicks > std::numeric_limits<core::MusicalTick>::max() - globalOn)
        return false;
    const auto unclippedOff = globalOn + note.lengthTicks;
    if (clipLengthTicks > std::numeric_limits<core::MusicalTick>::max() - clipStartTick)
        return false;
    const auto clipEnd = clipStartTick + clipLengthTicks;
    const auto globalOff = unclippedOff < clipEnd ? unclippedOff : clipEnd;
    onSample = core::sampleForMusicalTick(globalOn, sampleRate, milliBpm);
    offSample = core::sampleForMusicalTick(globalOff, sampleRate, milliBpm);
    return offSample > onSample;
}

void compilePreparedLiveMidiInstrument(const core::PianoRollSequence* sequence,
                                       const std::unordered_map<std::string, int>& samplerIndexByAsset,
                                       int mixerChannelIndex,
                                       PreparedLiveMidiInstrument& out)
{
    out = PreparedLiveMidiInstrument {};
    out.mixerChannelIndex = mixerChannelIndex < 0 ? 0 : mixerChannelIndex;

    for (int velocity = 0; velocity < liveMidiVelocityCount; ++velocity)
        out.velocityGain[velocity] = core::stepVelocityToGain(velocity);

    if (sequence == nullptr || sequence->instrument() || sequence->assetId().empty() || !core::isValidNotePitch(sequence->rootPitch()))
        return;

    const auto sourceIt = samplerIndexByAsset.find(sequence->assetId().value);
    if (sourceIt == samplerIndexByAsset.end())
        return;

    const int root = sequence->rootPitch();
    for (int pitch = 0; pitch < liveMidiPitchCount; ++pitch)
    {
        std::uint64_t increment = 0;
        if (phaseIncrementForSemitones(pitch - root, increment))
            out.phaseIncrementQ32[static_cast<std::size_t>(pitch)] = increment;
    }

    out.sourceIndex = sourceIt->second;
    out.mixerChannelIndex = mixerChannelIndex < 0 ? 0 : mixerChannelIndex;
    out.playable = out.sourceIndex >= 0 && out.phaseIncrementQ32[static_cast<std::size_t>(root)] == phaseOneQ32;
}

}
