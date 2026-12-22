#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/core/Mixer.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <limits>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace essekstudio::engine {
namespace {

juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str());
}

juce::File utf8File(const std::string& path)
{
    return juce::File(utf8(path));
}

std::string toUtf8(const juce::String& text)
{
    return text.toStdString();
}

std::string fail(const char* message)
{
    return message;
}

bool parseInt64Text(const std::string& text, std::int64_t& out)
{
    if (text.empty())
        return false;

    const char* const begin = text.data();
    const char* const end = begin + text.size();
    std::int64_t value = 0;
    const auto parsed = std::from_chars(begin, end, value);
    if (parsed.ec != std::errc() || parsed.ptr != end)
        return false;

    out = value;
    return true;
}

bool exactInt64FromDouble(double value, std::int64_t& out)
{
    if (!std::isfinite(value) || value != std::floor(value))
        return false;
    if (value < static_cast<double>(std::numeric_limits<std::int64_t>::min())
        || value > static_cast<double>(std::numeric_limits<std::int64_t>::max()))
    {
        return false;
    }

    const auto converted = static_cast<std::int64_t>(value);
    if (static_cast<double>(converted) != value)
        return false;

    out = converted;
    return true;
}

bool readTicks(const juce::var& value, const char* field, std::int64_t& out, std::string& error)
{
    if (value.isVoid())
    {
        error = std::string("missing ") + field;
        return false;
    }
    if (value.isBool() || value.isArray() || value.isObject())
    {
        error = std::string(field) + " must be a tick string or integer";
        return false;
    }
    if (value.isString())
    {
        if (!parseInt64Text(toUtf8(value.toString()), out))
        {
            error = std::string(field) + " is not an integer tick string";
            return false;
        }
        return true;
    }
    if (value.isInt() || value.isInt64())
    {
        out = static_cast<std::int64_t>(static_cast<juce::int64>(value));
        return true;
    }
    if (value.isDouble())
    {
        if (!exactInt64FromDouble(static_cast<double>(value), out))
        {
            error = std::string(field) + " is not an exact integer";
            return false;
        }
        return true;
    }

    error = std::string(field) + " must be a tick string or integer";
    return false;
}

bool readRequiredInt64(const juce::var& value, const char* field, std::int64_t& out, std::string& error)
{
    if (value.isVoid())
    {
        error = std::string("missing ") + field;
        return false;
    }
    if (value.isBool() || value.isArray() || value.isObject())
    {
        error = std::string(field) + " must be an integer";
        return false;
    }
    if (value.isString())
    {
        if (!parseInt64Text(toUtf8(value.toString()), out))
        {
            error = std::string(field) + " must be an integer";
            return false;
        }
        return true;
    }
    if (value.isInt() || value.isInt64())
    {
        out = static_cast<std::int64_t>(static_cast<juce::int64>(value));
        return true;
    }
    if (value.isDouble())
    {
        if (!exactInt64FromDouble(static_cast<double>(value), out))
        {
            error = std::string(field) + " must be an integer";
            return false;
        }
        return true;
    }

    error = std::string(field) + " must be an integer";
    return false;
}

bool readRequiredString(const juce::DynamicObject& object, const char* field, std::string& out, std::string& error)
{
    if (!object.hasProperty(field))
    {
        error = std::string("missing ") + field;
        return false;
    }

    const auto value = object.getProperty(field);
    if (!value.isString())
    {
        error = std::string(field) + " must be a string";
        return false;
    }

    out = toUtf8(value.toString());
    return true;
}

bool readOptionalString(const juce::DynamicObject& object, const char* field, std::string& out, std::string& error)
{
    if (!object.hasProperty(field))
    {
        out.clear();
        return true;
    }

    const auto value = object.getProperty(field);
    if (!value.isString())
    {
        error = std::string(field) + " must be a string";
        return false;
    }

    out = toUtf8(value.toString());
    return true;
}

bool readSchemaVersion(const juce::var& value, int& out, std::string& error)
{
    if (value.isVoid())
    {
        error = "missing schemaVersion";
        return false;
    }
    if (value.isBool() || value.isString() || value.isArray() || value.isObject())
    {
        error = "schemaVersion must be an integer";
        return false;
    }

    std::int64_t parsed = 0;
    if (value.isInt() || value.isInt64())
        parsed = static_cast<std::int64_t>(static_cast<juce::int64>(value));
    else if (value.isDouble())
    {
        if (!exactInt64FromDouble(static_cast<double>(value), parsed))
        {
            error = "schemaVersion must be an integer";
            return false;
        }
    }
    else
    {
        error = "schemaVersion must be an integer";
        return false;
    }

    if (parsed < std::numeric_limits<int>::min() || parsed > std::numeric_limits<int>::max())
    {
        error = "schemaVersion is out of range";
        return false;
    }

    out = static_cast<int>(parsed);
    return true;
}

bool readNonNegativeDouble(const juce::var& value, const char* field, double& out, std::string& error)
{
    if (value.isVoid())
    {
        out = 0.0;
        return true;
    }
    if (value.isBool() || value.isString() || value.isArray() || value.isObject())
    {
        error = std::string(field) + " must be a number";
        return false;
    }

    const auto parsed = static_cast<double>(value);
    if (!std::isfinite(parsed) || parsed < 0.0)
    {
        error = std::string(field) + " must be finite and >= 0";
        return false;
    }

    out = parsed;
    return true;
}

bool readNonNegativeInt(const juce::var& value, const char* field, int& out, std::string& error)
{
    std::int64_t parsed = 0;
    if (value.isVoid())
    {
        out = 0;
        return true;
    }
    if (value.isString())
    {
        if (!parseInt64Text(toUtf8(value.toString()), parsed))
        {
            error = std::string(field) + " must be an integer";
            return false;
        }
    }
    else if (value.isInt() || value.isInt64())
        parsed = static_cast<std::int64_t>(static_cast<juce::int64>(value));
    else if (value.isDouble())
    {
        if (!exactInt64FromDouble(static_cast<double>(value), parsed))
        {
            error = std::string(field) + " must be an integer";
            return false;
        }
    }
    else
    {
        error = std::string(field) + " must be an integer";
        return false;
    }

    if (parsed < 0 || parsed > std::numeric_limits<int>::max())
    {
        error = std::string(field) + " must be >= 0";
        return false;
    }

    out = static_cast<int>(parsed);
    return true;
}

bool readNonNegativeInt64(const juce::var& value, const char* field, std::int64_t& out, std::string& error)
{
    if (value.isVoid())
    {
        out = 0;
        return true;
    }
    if (!readTicks(value, field, out, error))
        return false;
    if (out < 0)
    {
        error = std::string(field) + " must be >= 0";
        return false;
    }
    return true;
}

bool readFiniteDouble(const juce::var& value, const char* field, double& out, std::string& error)
{
    if (value.isVoid())
    {
        error = std::string("missing ") + field;
        return false;
    }
    if (value.isBool() || value.isString() || value.isArray() || value.isObject())
    {
        error = std::string(field) + " must be a number";
        return false;
    }

    const auto parsed = static_cast<double>(value);
    if (!std::isfinite(parsed))
    {
        error = std::string(field) + " must be finite";
        return false;
    }

    out = parsed;
    return true;
}

bool readRequiredBool(const juce::var& value, const char* field, bool& out, std::string& error)
{
    if (value.isVoid())
    {
        error = std::string("missing ") + field;
        return false;
    }
    if (!value.isBool())
    {
        error = std::string(field) + " must be a boolean";
        return false;
    }

    out = static_cast<bool>(value);
    return true;
}

bool requireArray(const juce::DynamicObject& object, const char* field, juce::var& array, std::string& error)
{
    if (!object.hasProperty(field))
    {
        error = std::string("missing ") + field;
        return false;
    }

    array = object.getProperty(field);
    if (!array.isArray())
    {
        error = std::string(field) + " must be an array";
        return false;
    }
    return true;
}

bool parseAsset(const juce::var& value, core::AudioAsset& asset, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "asset must be an object";
        return false;
    }

    std::string id;
    if (!readRequiredString(*object, "id", id, error))
        return false;
    asset.id.value = std::move(id);
    if (!readOptionalString(*object, "sourcePath", asset.sourcePath, error))
        return false;
    if (!readOptionalString(*object, "originalFileName", asset.originalFileName, error))
        return false;
    if (!readNonNegativeDouble(object->getProperty("sourceSampleRate"), "sourceSampleRate",
                               asset.sourceSampleRate, error))
    {
        return false;
    }
    if (!readNonNegativeInt(object->getProperty("sourceChannelCount"), "sourceChannelCount",
                            asset.sourceChannelCount, error))
    {
        return false;
    }
    if (!readNonNegativeInt64(object->getProperty("sourceFrameCount"), "sourceFrameCount",
                              asset.sourceFrameCount, error))
    {
        return false;
    }

    asset.missing = false;
    return true;
}

bool parseClip(const juce::var& value, core::AudioClip& clip, int schemaVersion, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "clip must be an object";
        return false;
    }

    std::string id;
    std::string assetId;
    std::string trackId;
    if (!readRequiredString(*object, "id", id, error)
        || !readRequiredString(*object, "assetId", assetId, error)
        || !readRequiredString(*object, "trackId", trackId, error)
        || !readTicks(object->getProperty("timelineStartTicks"), "timelineStartTicks",
                      clip.timelineStartTicks, error)
        || !readTicks(object->getProperty("sourceOffsetTicks"), "sourceOffsetTicks",
                      clip.sourceOffsetTicks, error)
        || !readTicks(object->getProperty("durationTicks"), "durationTicks", clip.durationTicks, error))
    {
        return false;
    }

    clip.id.value = std::move(id);
    clip.assetId.value = std::move(assetId);
    clip.trackId.value = std::move(trackId);
    clip.gainDb = 0.0;
    clip.pan = 0.0;
    clip.loopEnabled = false;
    clip.loopLengthTicks = 0;

    if (schemaVersion < 2)
        return true;

    if (!readFiniteDouble(object->getProperty("gainDb"), "gainDb", clip.gainDb, error)
        || !readFiniteDouble(object->getProperty("pan"), "pan", clip.pan, error)
        || !readRequiredBool(object->getProperty("loopEnabled"), "loopEnabled", clip.loopEnabled, error)
        || !readTicks(object->getProperty("loopLengthTicks"), "loopLengthTicks", clip.loopLengthTicks, error))
    {
        return false;
    }

    if (schemaVersion >= 7)
    {
        std::string mixerId;
        if (!readRequiredString(*object, "mixerChannelId", mixerId, error))
            return false;
        clip.mixerChannelId.value = std::move(mixerId);
    }

    return true;
}

bool parseTrack(const juce::var& value, core::AudioTrack& track, int schemaVersion, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "track must be an object";
        return false;
    }

    if (object->hasProperty("type"))
    {
        const auto typeValue = object->getProperty("type");
        if (!typeValue.isString() || typeValue.toString() != "audio")
        {
            error = "unsupported track type";
            return false;
        }
    }

    std::string id;
    if (!readRequiredString(*object, "id", id, error))
        return false;
    track.id.value = std::move(id);
    if (!readOptionalString(*object, "name", track.name, error))
        return false;
    if (track.name.empty())
        track.name = "Audio 1";

    juce::var clips;
    if (!requireArray(*object, "clips", clips, error))
        return false;

    for (int i = 0; i < clips.size(); ++i)
    {
        core::AudioClip clip;
        if (!parseClip(clips[i], clip, schemaVersion, error))
            return false;
        track.clips.push_back(std::move(clip));
    }

    return true;
}

bool parseStep(const juce::var& value, core::PatternStep& step, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "step must be an object";
        return false;
    }

    if (!readRequiredBool(object->getProperty("active"), "active", step.active, error))
        return false;

    int velocity = 0;
    if (!readNonNegativeInt(object->getProperty("velocity"), "velocity", velocity, error))
        return false;
    if (!core::isValidStepVelocity(velocity))
    {
        error = "invalid velocity";
        return false;
    }
    step.velocity = velocity;
    return true;
}

bool parsePatternChannel(const juce::var& value, core::PatternChannel& channel, int schemaVersion, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "channel must be an object";
        return false;
    }

    std::string id;
    std::string assetId;
    if (!readRequiredString(*object, "id", id, error)
        || !readRequiredString(*object, "assetId", assetId, error))
    {
        return false;
    }
    channel.id.value = std::move(id);
    channel.assetId.value = std::move(assetId);

    if (schemaVersion >= 7)
    {
        std::string mixerId;
        if (!readRequiredString(*object, "mixerChannelId", mixerId, error))
            return false;
        channel.mixerChannelId.value = std::move(mixerId);
    }

    juce::var steps;
    if (!requireArray(*object, "steps", steps, error))
        return false;
    if (steps.size() > core::maxPatternStepCount)
    {
        error = "too many steps";
        return false;
    }

    channel.steps.clear();
    channel.steps.reserve(static_cast<std::size_t>(steps.size()));
    for (int i = 0; i < steps.size(); ++i)
    {
        core::PatternStep step;
        if (!parseStep(steps[i], step, error))
            return false;
        channel.steps.push_back(step);
    }
    return true;
}

bool parsePattern(const juce::var& value, core::Pattern& pattern, int schemaVersion, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "pattern must be an object";
        return false;
    }

    std::string id;
    std::string name;
    int stepCount = 0;
    if (!readRequiredString(*object, "id", id, error)
        || !readRequiredString(*object, "name", name, error)
        || !readNonNegativeInt(object->getProperty("stepCount"), "stepCount", stepCount, error))
    {
        return false;
    }

    juce::var channels;
    if (!requireArray(*object, "channels", channels, error))
        return false;
    if (channels.size() > core::maxChannelsPerPattern)
    {
        error = "too many pattern channels";
        return false;
    }

    std::vector<core::PatternChannel> parsedChannels;
    parsedChannels.reserve(static_cast<std::size_t>(channels.size()));
    for (int i = 0; i < channels.size(); ++i)
    {
        core::PatternChannel channel;
        if (!parsePatternChannel(channels[i], channel, schemaVersion, error))
            return false;
        parsedChannels.push_back(std::move(channel));
    }

    core::EntityId patternId;
    patternId.value = std::move(id);
    return pattern.adoptPersisted(std::move(patternId), std::move(name), stepCount, std::move(parsedChannels), error);
}

bool parseSequencer(const juce::DynamicObject& root, core::SequencerContents& sequencer, int schemaVersion, std::string& error)
{
    if (!root.hasProperty("sequencer"))
    {
        error = "missing sequencer";
        return false;
    }

    auto* object = root.getProperty("sequencer").getDynamicObject();
    if (object == nullptr)
    {
        error = "sequencer must be an object";
        return false;
    }

    if (!readRequiredInt64(object->getProperty("tempoMilliBpm"), "tempoMilliBpm", sequencer.milliBpm, error)
        || !readRequiredInt64(object->getProperty("swingMilliPercent"), "swingMilliPercent",
                              sequencer.milliPercent, error))
    {
        return false;
    }

    std::string selected;
    if (!readRequiredString(*object, "selectedPatternId", selected, error))
        return false;
    sequencer.selectedPatternId.value = std::move(selected);

    juce::var patterns;
    if (!requireArray(*object, "patterns", patterns, error))
        return false;
    if (patterns.size() > core::maxProjectPatterns)
    {
        error = "too many patterns";
        return false;
    }

    sequencer.patterns.clear();
    sequencer.patterns.reserve(static_cast<std::size_t>(patterns.size()));
    for (int i = 0; i < patterns.size(); ++i)
    {
        core::Pattern pattern;
        if (!parsePattern(patterns[i], pattern, schemaVersion, error))
            return false;
        sequencer.patterns.push_back(std::move(pattern));
    }
    return true;
}

bool parsePatternClip(const juce::var& value, core::PatternClip& clip, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "pattern clip must be an object";
        return false;
    }

    std::string id;
    std::string patternId;
    if (!readRequiredString(*object, "id", id, error)
        || !readRequiredString(*object, "patternId", patternId, error)
        || !readRequiredInt64(object->getProperty("startStep"), "startStep", clip.startStep, error)
        || !readRequiredInt64(object->getProperty("lengthSteps"), "lengthSteps", clip.lengthSteps, error))
    {
        return false;
    }

    clip.id.value = std::move(id);
    clip.patternId.value = std::move(patternId);
    return true;
}

bool parsePlaylist(const juce::DynamicObject& root, core::PlaylistContents& playlist, std::string& error)
{
    if (!root.hasProperty("playlist"))
    {
        error = "missing playlist";
        return false;
    }

    auto* object = root.getProperty("playlist").getDynamicObject();
    if (object == nullptr)
    {
        error = "playlist must be an object";
        return false;
    }

    juce::var clips;
    if (!requireArray(*object, "patternClips", clips, error))
        return false;
    if (clips.size() > core::maxPatternClips)
    {
        error = "too many pattern clips";
        return false;
    }

    playlist.patternClips.clear();
    playlist.patternClips.reserve(static_cast<std::size_t>(clips.size()));
    for (int i = 0; i < clips.size(); ++i)
    {
        core::PatternClip clip;
        if (!parsePatternClip(clips[i], clip, error))
            return false;
        playlist.patternClips.push_back(std::move(clip));
    }
    return true;
}

bool parsePianoRollClip(const juce::var& value, core::PianoRollClip& clip, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "piano roll clip must be an object";
        return false;
    }

    std::string id;
    std::string sequenceId;
    if (!readRequiredString(*object, "id", id, error)
        || !readRequiredString(*object, "sequenceId", sequenceId, error)
        || !readRequiredInt64(object->getProperty("startTick"), "startTick", clip.startTick, error)
        || !readRequiredInt64(object->getProperty("lengthTicks"), "lengthTicks", clip.lengthTicks, error))
    {
        return false;
    }

    clip.id.value = std::move(id);
    clip.sequenceId.value = std::move(sequenceId);
    return true;
}

bool parsePianoRollClips(const juce::DynamicObject& root, core::PlaylistContents& playlist, std::string& error)
{
    auto* object = root.getProperty("playlist").getDynamicObject();
    if (object == nullptr)
    {
        error = "playlist must be an object";
        return false;
    }

    juce::var clips;
    if (!requireArray(*object, "pianoRollClips", clips, error))
        return false;
    if (clips.size() > core::maxPianoRollClips)
    {
        error = "too many piano roll clips";
        return false;
    }

    playlist.pianoRollClips.clear();
    playlist.pianoRollClips.reserve(static_cast<std::size_t>(clips.size()));
    for (int i = 0; i < clips.size(); ++i)
    {
        core::PianoRollClip clip;
        if (!parsePianoRollClip(clips[i], clip, error))
            return false;
        playlist.pianoRollClips.push_back(std::move(clip));
    }
    return true;
}

bool parsePianoRollNote(const juce::var& value, core::PianoRollNote& note, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "piano roll note must be an object";
        return false;
    }

    std::string id;
    std::int64_t startTick = 0;
    std::int64_t lengthTicks = 0;
    std::int64_t pitch = 0;
    std::int64_t velocity = 0;
    if (!readRequiredString(*object, "id", id, error)
        || !readRequiredInt64(object->getProperty("startTick"), "startTick", startTick, error)
        || !readRequiredInt64(object->getProperty("lengthTicks"), "lengthTicks", lengthTicks, error)
        || !readRequiredInt64(object->getProperty("pitch"), "pitch", pitch, error)
        || !readRequiredInt64(object->getProperty("velocity"), "velocity", velocity, error))
    {
        return false;
    }

    if (pitch < core::minNotePitch || pitch > core::maxNotePitch)
    {
        error = "invalid pitch";
        return false;
    }
    if (velocity < core::minNoteVelocity || velocity > core::maxNoteVelocity)
    {
        error = "invalid velocity";
        return false;
    }

    note.id.value = std::move(id);
    note.startTick = startTick;
    note.lengthTicks = lengthTicks;
    note.pitch = static_cast<int>(pitch);
    note.velocity = static_cast<int>(velocity);
    return true;
}

bool parseFxSlots(const juce::DynamicObject&, std::vector<core::MixerFxSlot>&, int, std::string&);

bool parsePianoRollSequence(const juce::var& value, core::PianoRollSequence& sequence, int schemaVersion, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "piano roll sequence must be an object";
        return false;
    }

    std::string id;
    std::string name;
    std::string assetId;
    std::int64_t rootPitch = 0;
    if (!readRequiredString(*object, "id", id, error)
        || !readRequiredString(*object, "name", name, error)
        || !readRequiredString(*object, "assetId", assetId, error)
        || !readRequiredInt64(object->getProperty("rootPitch"), "rootPitch", rootPitch, error))
    {
        return false;
    }

    if (rootPitch < core::minNotePitch || rootPitch > core::maxNotePitch)
    {
        error = "invalid root pitch";
        return false;
    }

    std::string mixerId;
    if (schemaVersion >= 7)
    {
        if (!readRequiredString(*object, "mixerChannelId", mixerId, error))
            return false;
    }

    juce::var notes;
    if (!requireArray(*object, "notes", notes, error))
        return false;
    if (notes.size() > core::maxNotesPerSequence)
    {
        error = "too many notes";
        return false;
    }

    std::vector<core::PianoRollNote> parsedNotes;
    parsedNotes.reserve(static_cast<std::size_t>(notes.size()));
    for (int i = 0; i < notes.size(); ++i)
    {
        core::PianoRollNote note;
        if (!parsePianoRollNote(notes[i], note, error))
            return false;
        parsedNotes.push_back(std::move(note));
    }

    if (schemaVersion >= 10 && object->hasProperty("instrument"))
    {
        auto* instrument = object->getProperty("instrument").getDynamicObject();
        std::vector<core::MixerFxSlot> slots;
        bool missing = false;
        if (instrument == nullptr) { error = "instrument must be an object"; return false; }
        if (!parseFxSlots(*instrument, slots, schemaVersion, error)) return false;
        if (slots.size() != 1 || slots[0].plugin.role != core::PluginRole::Instrument
            || slots[0].type != core::MixerFxType::ExternalPlugin)
        { error = "instrument requires one instrument plugin slot"; return false; }
        if (!readRequiredBool(instrument->getProperty("missing"), "missing", missing, error)) return false;
        sequence.instrument() = core::InstrumentInstance {std::move(slots[0]), missing};
    }
    core::EntityId sequenceId;
    sequenceId.value = std::move(id);
    core::EntityId sourceId;
    sourceId.value = std::move(assetId);
    core::EntityId mixerChannelId;
    mixerChannelId.value = std::move(mixerId);
    return sequence.adoptPersisted(std::move(sequenceId),
                                   std::move(name),
                                   std::move(sourceId),
                                   std::move(mixerChannelId),
                                   static_cast<int>(rootPitch),
                                   std::move(parsedNotes),
                                   error);
}

bool parsePianoRoll(const juce::DynamicObject& root, core::PianoRollContents& pianoRoll, int schemaVersion, std::string& error)
{
    if (!root.hasProperty("pianoRoll"))
    {
        error = "missing pianoRoll";
        return false;
    }

    auto* object = root.getProperty("pianoRoll").getDynamicObject();
    if (object == nullptr)
    {
        error = "pianoRoll must be an object";
        return false;
    }

    std::string selected;
    if (!readRequiredString(*object, "selectedSequenceId", selected, error))
        return false;
    pianoRoll.selectedSequenceId.value = std::move(selected);

    juce::var sequences;
    if (!requireArray(*object, "sequences", sequences, error))
        return false;
    if (sequences.size() > core::maxProjectPianoRollSequences)
    {
        error = "too many piano roll sequences";
        return false;
    }

    pianoRoll.sequences.clear();
    pianoRoll.sequences.reserve(static_cast<std::size_t>(sequences.size()));
    for (int i = 0; i < sequences.size(); ++i)
    {
        core::PianoRollSequence sequence;
        if (!parsePianoRollSequence(sequences[i], sequence, schemaVersion, error))
            return false;
        pianoRoll.sequences.push_back(std::move(sequence));
    }
    return true;
}

bool parseFxSlots(const juce::DynamicObject& object, std::vector<core::MixerFxSlot>& slots, int schemaVersion, std::string& error)
{
    juce::var array;
    if (!requireArray(object, "fxSlots", array, error))
        return false;
    if (array.size() > core::maxMixerFxSlots)
    {
        error = "too many mixer fx slots";
        return false;
    }

    slots.clear();
    slots.reserve(static_cast<std::size_t>(array.size()));
    for (int i = 0; i < array.size(); ++i)
    {
        auto* slotObject = array[i].getDynamicObject();
        if (slotObject == nullptr)
        {
            error = "fx slot must be an object";
            return false;
        }

        std::string id;
        std::string typeName;
        core::MixerFxSlot slot;
        if (!readRequiredString(*slotObject, "id", id, error)
            || !readRequiredString(*slotObject, "type", typeName, error)
            || !readRequiredBool(slotObject->getProperty("bypass"), "bypass", slot.bypass, error))
        {
            return false;
        }
        if (!core::mixerFxTypeFromName(typeName, slot.type))
        {
            error = "unknown mixer fx type";
            return false;
        }
        if (slot.type == core::MixerFxType::ExternalPlugin && schemaVersion < 9)
        {
            error = "unknown mixer fx type";
            return false;
        }

        auto* parameters = slotObject->getProperty("parameters").getDynamicObject();
        if (parameters == nullptr)
        {
            error = "fx parameters must be an object";
            return false;
        }

        if (slot.type == core::MixerFxType::UtilityGain)
        {
            if (parameters->hasProperty("thresholdMilli") || parameters->hasProperty("format")
                || parameters->hasProperty("state"))
            {
                error = "utilityGain parameters must not include thresholdMilli";
                return false;
            }
            std::int64_t gain = 0;
            if (!readRequiredInt64(parameters->getProperty("gainMilliDb"), "gainMilliDb", gain, error))
                return false;
            if (gain < std::numeric_limits<std::int32_t>::min()
                || gain > std::numeric_limits<std::int32_t>::max())
            {
                error = "gainMilliDb is out of range";
                return false;
            }
            slot.gainMilliDb = static_cast<std::int32_t>(gain);
        }
        else if (slot.type == core::MixerFxType::HardClip)
        {
            if (parameters->hasProperty("gainMilliDb") || parameters->hasProperty("format")
                || parameters->hasProperty("state"))
            {
                error = "hardClip parameters must not include gainMilliDb";
                return false;
            }
            std::int64_t threshold = 0;
            if (!readRequiredInt64(parameters->getProperty("thresholdMilli"), "thresholdMilli", threshold, error))
                return false;
            if (threshold < std::numeric_limits<int>::min() || threshold > std::numeric_limits<int>::max())
            {
                error = "thresholdMilli is out of range";
                return false;
            }
            slot.thresholdMilli = static_cast<int>(threshold);
        }
        else
        {
            if (parameters->hasProperty("gainMilliDb") || parameters->hasProperty("thresholdMilli"))
            {
                error = "externalPlugin parameters must not include built-in fields";
                return false;
            }
            if (!readRequiredString(*parameters, "format", slot.plugin.format, error)
                || !readRequiredString(*parameters, "name", slot.plugin.name, error)
                || !readRequiredString(*parameters, "manufacturer", slot.plugin.manufacturer, error)
                || !readRequiredString(*parameters, "uniqueId", slot.plugin.uniqueId, error)
                || !readRequiredString(*parameters, "fileOrIdentifier", slot.plugin.fileOrIdentifier, error))
            {
                return false;
            }
            if (!readOptionalString(*parameters, "identifierString", slot.plugin.identifierString, error)
                || !readOptionalString(*parameters, "version", slot.plugin.version, error)
                || !readOptionalString(*parameters, "descriptiveName", slot.plugin.descriptiveName, error))
            {
                return false;
            }
            if (slot.plugin.format != core::pluginFormatVst3)
            {
                error = "unsupported plugin format";
                return false;
            }
            if (!core::isValidMixerFxPluginDescriptor(slot.plugin))
            {
                error = "malformed plugin descriptor";
                return false;
            }

            std::string stateText;
            if (!readOptionalString(*parameters, "state", stateText, error))
                return false;
            if (!stateText.empty())
            {
                if (stateText.size() > core::maxPluginStateBytes * 2u)
                {
                    error = "plugin state exceeds 16 MiB limit";
                    return false;
                }
                juce::MemoryOutputStream decoded;
                if (!juce::Base64::convertFromBase64(decoded, juce::String::fromUTF8(stateText.c_str())))
                {
                    error = "invalid plugin state encoding";
                    return false;
                }
                if (decoded.getDataSize() > core::maxPluginStateBytes)
                {
                    error = "plugin state exceeds 16 MiB limit";
                    return false;
                }
                const auto* data = static_cast<const std::uint8_t*>(decoded.getData());
                slot.pluginState.assign(data, data + decoded.getDataSize());
            }
        }

        if (schemaVersion >= 10 && slotObject->hasProperty("role"))
        {
            std::string role;
            if (!readRequiredString(*slotObject, "role", role, error)) return false;
            if (role == "instrument") slot.plugin.role = core::PluginRole::Instrument;
            else if (role != "audioEffect") { error = "unknown plugin role"; return false; }
        }
        slot.id.value = std::move(id);
        slots.push_back(std::move(slot));
    }
    return true;
}

bool parseMixerChannel(const juce::var& value, core::MixerChannel& channel, int schemaVersion, std::string& error)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
    {
        error = "mixer channel must be an object";
        return false;
    }

    std::string id;
    std::string name;
    std::int64_t volume = 0;
    std::int64_t pan = 0;
    if (!readRequiredString(*object, "id", id, error)
        || !readRequiredString(*object, "name", name, error)
        || !readRequiredInt64(object->getProperty("volumeMilliDb"), "volumeMilliDb", volume, error)
        || !readRequiredInt64(object->getProperty("pan"), "pan", pan, error)
        || !readRequiredBool(object->getProperty("mute"), "mute", channel.mute, error)
        || !readRequiredBool(object->getProperty("solo"), "solo", channel.solo, error))
    {
        return false;
    }

    if (volume < std::numeric_limits<std::int32_t>::min() || volume > std::numeric_limits<std::int32_t>::max())
    {
        error = "volumeMilliDb is out of range";
        return false;
    }
    if (pan < std::numeric_limits<int>::min() || pan > std::numeric_limits<int>::max())
    {
        error = "pan is out of range";
        return false;
    }

    channel.id.value = std::move(id);
    channel.name = std::move(name);
    channel.volumeMilliDb = static_cast<std::int32_t>(volume);
    channel.panMilli = static_cast<int>(pan);
    if (schemaVersion >= 8 && !parseFxSlots(*object, channel.fxSlots, schemaVersion, error))
        return false;
    return true;
}

bool parseMixer(const juce::DynamicObject& root, core::MixerContents& mixer, int schemaVersion, std::string& error)
{
    if (!root.hasProperty("mixer"))
    {
        error = "missing mixer";
        return false;
    }

    auto* object = root.getProperty("mixer").getDynamicObject();
    if (object == nullptr)
    {
        error = "mixer must be an object";
        return false;
    }

    auto* masterObject = object->getProperty("master").getDynamicObject();
    if (masterObject == nullptr)
    {
        error = "mixer master must be an object";
        return false;
    }

    std::int64_t masterVolume = 0;
    if (!readRequiredInt64(masterObject->getProperty("volumeMilliDb"), "volumeMilliDb", masterVolume, error)
        || !readRequiredBool(masterObject->getProperty("mute"), "mute", mixer.master.mute, error))
    {
        return false;
    }
    if (masterVolume < std::numeric_limits<std::int32_t>::min()
        || masterVolume > std::numeric_limits<std::int32_t>::max())
    {
        error = "volumeMilliDb is out of range";
        return false;
    }
    mixer.master.volumeMilliDb = static_cast<std::int32_t>(masterVolume);
    if (schemaVersion >= 8 && !parseFxSlots(*masterObject, mixer.master.fxSlots, schemaVersion, error))
        return false;

    juce::var channels;
    if (!requireArray(*object, "channels", channels, error))
        return false;
    if (channels.size() > core::maxMixerChannels)
    {
        error = "too many mixer channels";
        return false;
    }

    mixer.channels.clear();
    mixer.channels.reserve(static_cast<std::size_t>(channels.size()));
    for (int i = 0; i < channels.size(); ++i)
    {
        core::MixerChannel channel;
        if (!parseMixerChannel(channels[i], channel, schemaVersion, error))
            return false;
        mixer.channels.push_back(std::move(channel));
    }
    return true;
}

void applyMissingFlags(core::ProjectDocument& document, const std::string& projectDirectory)
{
    for (const auto& asset : document.assets())
    {
        const auto resolved = resolveAssetPath(projectDirectory, asset.sourcePath);
        const bool missing = resolved.empty() || !utf8File(resolved).existsAsFile();
        document.markAssetMissing(asset.id, missing);
    }
}

bool writeTextFile(const juce::File& file, const std::string& text, std::string& error)
{
    if (file.exists())
    {
        if (file.isDirectory() || !file.deleteFile())
        {
            error = "could not replace temporary project file";
            return false;
        }
    }

    juce::FileOutputStream stream(file);
    if (!stream.openedOk())
    {
        error = "could not write temporary project file";
        return false;
    }

    if (!stream.write(text.data(), text.size()))
    {
        error = "could not write temporary project file";
        return false;
    }

    stream.flush();
    if (stream.getStatus().failed())
    {
        error = "could not flush temporary project file";
        return false;
    }

    return true;
}

bool replaceFileAtomically(const juce::File& from, const juce::File& to, std::string& error)
{
#ifdef _WIN32
    const auto replaced = ::MoveFileExW(from.getFullPathName().toWideCharPointer(),
                                        to.getFullPathName().toWideCharPointer(),
                                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (replaced == FALSE)
    {
        error = "could not replace project.json";
        return false;
    }
    return true;
#else
    // POSIX rename() replaces the destination atomically.
    if (std::rename(from.getFullPathName().toRawUTF8(), to.getFullPathName().toRawUTF8()) != 0)
    {
        error = "could not replace project.json";
        return false;
    }
    return true;
#endif
}

constexpr const char* versionPrefix = "project-";

// Copies the project file that is about to be replaced. A failure here must not block saving.
void keepPreviousVersion(const juce::File& projectFile, const std::string& nextJson)
{
    if (!projectFile.existsAsFile() || toUtf8(projectFile.loadFileAsString()) == nextJson)
        return;

    const auto directory = projectFile.getParentDirectory();
    const auto folder = directory.getChildFile(projectVersionsFolder);
    if (!folder.createDirectory().wasOk())
        return;

    auto versions = listProjectVersions(toUtf8(directory.getFullPathName()));
    auto savedAt = projectFile.getLastModificationTime();
    if (!versions.empty() && savedAt <= versions.front().savedAt)
        savedAt = versions.front().savedAt + juce::RelativeTime::milliseconds(1);

    const auto copy = folder.getChildFile(versionPrefix + savedAt.toISO8601(false) + ".json");
    if (!projectFile.copyFileTo(copy))
        return;

    for (std::size_t i = static_cast<std::size_t>(maxProjectVersions) - 1; i < versions.size(); ++i)
        versions[i].file.deleteFile();
}

} // namespace

std::string resolveAssetPath(const std::string& projectDirectory, const std::string& storedPath)
{
    if (storedPath.empty())
        return {};

    const auto stored = utf8(storedPath);
    if (juce::File::isAbsolutePath(stored))
        return toUtf8(juce::File(stored).getFullPathName());

    if (projectDirectory.empty())
        return storedPath;

    return toUtf8(utf8File(projectDirectory).getChildFile(stored).getFullPathName());
}

std::string storedAssetPath(const std::string& projectDirectory, const std::string& sourcePath)
{
    if (sourcePath.empty())
        return {};

    auto normalized = utf8(sourcePath).replaceCharacter('\\', '/');
    if (!juce::File::isAbsolutePath(normalized))
        return toUtf8(normalized);

    if (projectDirectory.empty())
        return sourcePath;

    const auto directory = utf8File(projectDirectory);
    const auto asset = juce::File(utf8(sourcePath));
    if (asset.isAChildOf(directory))
        return toUtf8(asset.getRelativePathFrom(directory).replaceCharacter('\\', '/'));

    return toUtf8(asset.getFullPathName());
}

std::string serializeProjectJson(const core::ProjectDocument& document, const std::string& projectDirectory)
{
    auto* root = new juce::DynamicObject();
    root->setProperty("schemaVersion", core::currentProjectSchemaVersion);
    root->setProperty("id", utf8(document.id().value));
    root->setProperty("name", utf8(document.name()));

    juce::Array<juce::var> assets;
    for (const auto& asset : document.assets())
    {
        auto* object = new juce::DynamicObject();
        object->setProperty("id", utf8(asset.id.value));
        object->setProperty("sourcePath", utf8(storedAssetPath(projectDirectory, asset.sourcePath)));
        object->setProperty("originalFileName", utf8(asset.originalFileName));
        object->setProperty("sourceSampleRate", asset.sourceSampleRate);
        object->setProperty("sourceChannelCount", asset.sourceChannelCount);
        object->setProperty("sourceFrameCount", static_cast<juce::int64>(asset.sourceFrameCount));
        assets.add(juce::var(object));
    }
    root->setProperty("assets", assets);

    juce::Array<juce::var> tracks;
    for (const auto& track : document.tracks())
    {
        auto* object = new juce::DynamicObject();
        object->setProperty("id", utf8(track.id.value));
        object->setProperty("name", utf8(track.name));
        object->setProperty("type", "audio");

        juce::Array<juce::var> clips;
        for (const auto& clip : track.clips)
        {
            auto* clipObject = new juce::DynamicObject();
            clipObject->setProperty("id", utf8(clip.id.value));
            clipObject->setProperty("assetId", utf8(clip.assetId.value));
            clipObject->setProperty("trackId", utf8(clip.trackId.value));
            clipObject->setProperty("timelineStartTicks", juce::String(clip.timelineStartTicks));
            clipObject->setProperty("sourceOffsetTicks", juce::String(clip.sourceOffsetTicks));
            clipObject->setProperty("durationTicks", juce::String(clip.durationTicks));
            clipObject->setProperty("gainDb", clip.gainDb);
            clipObject->setProperty("pan", clip.pan);
            clipObject->setProperty("loopEnabled", clip.loopEnabled);
            clipObject->setProperty("loopLengthTicks", juce::String(clip.loopLengthTicks));
            const auto mixerId = clip.mixerChannelId.empty()
                                     ? document.defaultMixerChannelId()
                                     : clip.mixerChannelId;
            clipObject->setProperty("mixerChannelId", utf8(mixerId.value));
            clips.add(juce::var(clipObject));
        }
        object->setProperty("clips", clips);
        tracks.add(juce::var(object));
    }
    root->setProperty("tracks", tracks);

    auto* sequencer = new juce::DynamicObject();
    sequencer->setProperty("tempoMilliBpm", static_cast<juce::int64>(document.tempo().milliBpm()));
    sequencer->setProperty("swingMilliPercent", static_cast<juce::int64>(document.swing().milliPercent()));
    sequencer->setProperty("selectedPatternId", utf8(document.selectedPatternId().value));

    juce::Array<juce::var> patterns;
    for (const auto& pattern : document.patterns())
    {
        auto* patternObject = new juce::DynamicObject();
        patternObject->setProperty("id", utf8(pattern.id().value));
        patternObject->setProperty("name", utf8(pattern.name()));
        patternObject->setProperty("stepCount", pattern.stepCount());

        juce::Array<juce::var> channels;
        for (const auto& channel : pattern.channels())
        {
            auto* channelObject = new juce::DynamicObject();
            channelObject->setProperty("id", utf8(channel.id.value));
            channelObject->setProperty("assetId", utf8(channel.assetId.value));
            const auto mixerId = channel.mixerChannelId.empty()
                                     ? document.defaultMixerChannelId()
                                     : channel.mixerChannelId;
            channelObject->setProperty("mixerChannelId", utf8(mixerId.value));

            juce::Array<juce::var> steps;
            for (const auto& step : channel.steps)
            {
                auto* stepObject = new juce::DynamicObject();
                stepObject->setProperty("active", step.active);
                stepObject->setProperty("velocity", step.velocity);
                steps.add(juce::var(stepObject));
            }
            channelObject->setProperty("steps", steps);
            channels.add(juce::var(channelObject));
        }
        patternObject->setProperty("channels", channels);
        patterns.add(juce::var(patternObject));
    }
    sequencer->setProperty("patterns", patterns);
    root->setProperty("sequencer", juce::var(sequencer));

    auto* playlist = new juce::DynamicObject();
    juce::Array<juce::var> patternClips;
    for (const auto& clip : document.patternClips())
    {
        auto* clipObject = new juce::DynamicObject();
        clipObject->setProperty("id", utf8(clip.id.value));
        clipObject->setProperty("patternId", utf8(clip.patternId.value));
        clipObject->setProperty("startStep", static_cast<juce::int64>(clip.startStep));
        clipObject->setProperty("lengthSteps", static_cast<juce::int64>(clip.lengthSteps));
        patternClips.add(juce::var(clipObject));
    }
    playlist->setProperty("patternClips", patternClips);

    juce::Array<juce::var> pianoRollClips;
    for (const auto& clip : document.pianoRollClips())
    {
        auto* clipObject = new juce::DynamicObject();
        clipObject->setProperty("id", utf8(clip.id.value));
        clipObject->setProperty("sequenceId", utf8(clip.sequenceId.value));
        clipObject->setProperty("startTick", static_cast<juce::int64>(clip.startTick));
        clipObject->setProperty("lengthTicks", static_cast<juce::int64>(clip.lengthTicks));
        pianoRollClips.add(juce::var(clipObject));
    }
    playlist->setProperty("pianoRollClips", pianoRollClips);
    root->setProperty("playlist", juce::var(playlist));

    auto* pianoRoll = new juce::DynamicObject();
    pianoRoll->setProperty("selectedSequenceId", utf8(document.selectedPianoRollSequenceId().value));
    auto serializeFxSlots = [](const std::vector<core::MixerFxSlot>& slots)
    {
        juce::Array<juce::var> array;
        for (const auto& slot : slots)
        {
            auto* slotObject = new juce::DynamicObject();
            slotObject->setProperty("id", utf8(slot.id.value));
            slotObject->setProperty("type", utf8(core::mixerFxTypeName(slot.type)));
            slotObject->setProperty("bypass", slot.bypass);
            slotObject->setProperty("role", slot.plugin.role == core::PluginRole::Instrument ? "instrument" : "audioEffect");
            auto* parameters = new juce::DynamicObject();
            if (slot.type == core::MixerFxType::UtilityGain)
            {
                parameters->setProperty("gainMilliDb", static_cast<juce::int64>(slot.gainMilliDb));
            }
            else if (slot.type == core::MixerFxType::HardClip)
            {
                parameters->setProperty("thresholdMilli", slot.thresholdMilli);
            }
            else
            {
                parameters->setProperty("format", utf8(slot.plugin.format));
                parameters->setProperty("name", utf8(slot.plugin.name));
                parameters->setProperty("manufacturer", utf8(slot.plugin.manufacturer));
                parameters->setProperty("uniqueId", utf8(slot.plugin.uniqueId));
                parameters->setProperty("fileOrIdentifier", utf8(slot.plugin.fileOrIdentifier));
                parameters->setProperty("identifierString", utf8(slot.plugin.identifierString));
                parameters->setProperty("version", utf8(slot.plugin.version));
                parameters->setProperty("descriptiveName", utf8(slot.plugin.descriptiveName));
                if (!slot.pluginState.empty())
                {
                    const auto encoded = juce::Base64::toBase64(slot.pluginState.data(), slot.pluginState.size());
                    parameters->setProperty("state", encoded);
                }
                else
                {
                    parameters->setProperty("state", "");
                }
            }
            slotObject->setProperty("parameters", juce::var(parameters));
            array.add(juce::var(slotObject));
        }
        return array;
    };

    juce::Array<juce::var> sequences;
    for (const auto& sequence : document.pianoRollSequences())
    {
        auto* sequenceObject = new juce::DynamicObject();
        sequenceObject->setProperty("id", utf8(sequence.id().value));
        sequenceObject->setProperty("name", utf8(sequence.name()));
        sequenceObject->setProperty("assetId", utf8(sequence.assetId().value));
        const auto mixerId = sequence.mixerChannelId().empty()
                                 ? document.defaultMixerChannelId()
                                 : sequence.mixerChannelId();
        sequenceObject->setProperty("mixerChannelId", utf8(mixerId.value));
        sequenceObject->setProperty("rootPitch", sequence.rootPitch());

        juce::Array<juce::var> notes;
        for (const auto& note : sequence.notes())
        {
            auto* noteObject = new juce::DynamicObject();
            noteObject->setProperty("id", utf8(note.id.value));
            noteObject->setProperty("startTick", static_cast<juce::int64>(note.startTick));
            noteObject->setProperty("lengthTicks", static_cast<juce::int64>(note.lengthTicks));
            noteObject->setProperty("pitch", note.pitch);
            noteObject->setProperty("velocity", note.velocity);
            notes.add(juce::var(noteObject));
        }
        if (sequence.instrument())
        {
            const auto& instance = *sequence.instrument();
            auto* instrument = new juce::DynamicObject();
            instrument->setProperty("fxSlots", serializeFxSlots({instance.slot}));
            instrument->setProperty("missing", instance.missing);
            sequenceObject->setProperty("instrument", juce::var(instrument));
        }
        sequenceObject->setProperty("notes", notes);
        sequences.add(juce::var(sequenceObject));
    }
    pianoRoll->setProperty("sequences", sequences);
    root->setProperty("pianoRoll", juce::var(pianoRoll));

    auto* mixer = new juce::DynamicObject();
    auto* master = new juce::DynamicObject();
    master->setProperty("volumeMilliDb", static_cast<juce::int64>(document.mixerMaster().volumeMilliDb));
    master->setProperty("mute", document.mixerMaster().mute);
    master->setProperty("fxSlots", serializeFxSlots(document.mixerMaster().fxSlots));
    mixer->setProperty("master", juce::var(master));
    juce::Array<juce::var> mixerChannels;
    for (const auto& channel : document.mixerChannels())
    {
        auto* channelObject = new juce::DynamicObject();
        channelObject->setProperty("id", utf8(channel.id.value));
        channelObject->setProperty("name", utf8(channel.name));
        channelObject->setProperty("volumeMilliDb", static_cast<juce::int64>(channel.volumeMilliDb));
        channelObject->setProperty("pan", channel.panMilli);
        channelObject->setProperty("mute", channel.mute);
        channelObject->setProperty("solo", channel.solo);
        channelObject->setProperty("fxSlots", serializeFxSlots(channel.fxSlots));
        mixerChannels.add(juce::var(channelObject));
    }
    mixer->setProperty("channels", mixerChannels);
    root->setProperty("mixer", juce::var(mixer));

    return toUtf8(juce::JSON::toString(juce::var(root), false));
}

ProjectIoResult parseProjectJson(const std::string& jsonText, const std::string& projectDirectory)
{
    ProjectIoResult result;
    const auto parsed = juce::JSON::parse(utf8(jsonText));
    auto* root = parsed.getDynamicObject();
    if (root == nullptr)
    {
        result.error = fail("malformed JSON");
        return result;
    }

    int schemaVersion = 0;
    if (!readSchemaVersion(root->getProperty("schemaVersion"), schemaVersion, result.error))
        return result;
    if (schemaVersion < core::minimumProjectSchemaVersion
        || schemaVersion > core::currentProjectSchemaVersion)
    {
        result.error = schemaVersion > core::currentProjectSchemaVersion
                           ? "unsupported future schemaVersion"
                           : "unsupported schemaVersion";
        return result;
    }

    core::ProjectContents contents;
    std::string id;
    if (!readRequiredString(*root, "id", id, result.error))
        return result;
    contents.id.value = std::move(id);
    if (!readOptionalString(*root, "name", contents.name, result.error))
        return result;

    juce::var assets;
    juce::var tracks;
    if (!requireArray(*root, "assets", assets, result.error)
        || !requireArray(*root, "tracks", tracks, result.error))
    {
        return result;
    }

    for (int i = 0; i < assets.size(); ++i)
    {
        core::AudioAsset asset;
        if (!parseAsset(assets[i], asset, result.error))
            return result;
        contents.assets.push_back(std::move(asset));
    }

    for (int i = 0; i < tracks.size(); ++i)
    {
        core::AudioTrack track;
        if (!parseTrack(tracks[i], track, schemaVersion, result.error))
            return result;
        contents.tracks.push_back(std::move(track));
    }

    if (schemaVersion < 3)
        contents.sequencer = core::makeDefaultSequencerContents();
    else if (!parseSequencer(*root, contents.sequencer, schemaVersion, result.error))
        return result;

    if (schemaVersion < 4)
        contents.playlist = {};
    else if (!parsePlaylist(*root, contents.playlist, result.error))
        return result;

    if (schemaVersion < 7)
    {
        contents.mixer = core::makeDefaultMixerContents();
        const auto defaultMixer = contents.mixer.channels.front().id;
        if (schemaVersion < 5)
            contents.pianoRoll = core::makeDefaultPianoRollContents(defaultMixer);
        else if (!parsePianoRoll(*root, contents.pianoRoll, schemaVersion, result.error))
            return result;

        if (schemaVersion >= 6 && !parsePianoRollClips(*root, contents.playlist, result.error))
            return result;

        core::routeLegacySourcesToMixer(contents, defaultMixer);
    }
    else
    {
        if (!parsePianoRoll(*root, contents.pianoRoll, schemaVersion, result.error))
            return result;
        if (!parsePianoRollClips(*root, contents.playlist, result.error))
            return result;
        if (!parseMixer(*root, contents.mixer, schemaVersion, result.error))
            return result;
    }

    if (!result.document.replaceValidated(std::move(contents), result.error))
        return result;

    applyMissingFlags(result.document, projectDirectory);
    result.ok = true;
    result.error.clear();
    return result;
}

ProjectIoResult loadProject(const std::string& projectDirectory)
{
    ProjectIoResult result;
    const auto directory = utf8File(projectDirectory);
    if (!directory.isDirectory())
    {
        result.error = "project directory does not exist";
        return result;
    }

    return loadProjectFile(directory.getChildFile(core::projectFileName), toUtf8(directory.getFullPathName()));
}

ProjectIoResult loadProjectFile(const juce::File& file, const std::string& projectDirectory)
{
    ProjectIoResult result;
    if (!file.existsAsFile())
    {
        result.error = "project.json is missing";
        return result;
    }

    const auto text = file.loadFileAsString();
    if (text.isEmpty() && file.getSize() > 0)
    {
        result.error = "could not read project.json";
        return result;
    }

    return parseProjectJson(toUtf8(text), projectDirectory);
}

bool writeFileAtomically(const juce::File& destination, const std::string& text, std::string& error)
{
    const auto temporary = destination.getSiblingFile(destination.getFileName() + ".tmp");
    return writeTextFile(temporary, text, error) && replaceFileAtomically(temporary, destination, error);
}

std::vector<ProjectVersion> listProjectVersions(const std::string& projectDirectory)
{
    std::vector<ProjectVersion> versions;
    const auto folder = utf8File(projectDirectory).getChildFile(projectVersionsFolder);
    for (const auto& file : folder.findChildFiles(juce::File::findFiles, false, juce::String(versionPrefix) + "*.json"))
    {
        const auto stamp = file.getFileNameWithoutExtension().fromFirstOccurrenceOf(versionPrefix, false, false);
        const auto savedAt = juce::Time::fromISO8601(stamp);
        if (savedAt.toMilliseconds() > 0)
            versions.push_back({file, savedAt});
    }
    std::sort(versions.begin(), versions.end(),
              [](const ProjectVersion& left, const ProjectVersion& right) { return left.savedAt > right.savedAt; });
    return versions;
}

ProjectIoResult loadProjectVersion(const std::string& projectDirectory, const ProjectVersion& version)
{
    return loadProjectFile(version.file, projectDirectory);
}

juce::File projectFolderFromChoice(const juce::File& chosen)
{
    for (auto folder = chosen;; folder = folder.getParentDirectory())
    {
        if (folder.getFileName().endsWithIgnoreCase(core::projectDirectoryExtension))
            return folder;
        if (folder.isRoot() || folder == folder.getParentDirectory())
            break;
    }
    return chosen.getSiblingFile(chosen.getFileName() + core::projectDirectoryExtension);
}

ProjectIoResult saveProject(const std::string& projectDirectory, const core::ProjectDocument& document)
{
    ProjectIoResult result;
    result.error = core::validateProjectContents(document.contents());
    if (!result.error.empty())
        return result;

    if (projectDirectory.empty())
    {
        result.error = "project directory is empty";
        return result;
    }

    auto directory = utf8File(projectDirectory);
    if (!directory.exists())
    {
        if (!directory.createDirectory())
        {
            result.error = "could not create project directory";
            return result;
        }
    }
    else if (!directory.isDirectory())
    {
        result.error = "project path is not a directory";
        return result;
    }

    const auto json = serializeProjectJson(document, toUtf8(directory.getFullPathName()));
    const auto destination = directory.getChildFile(core::projectFileName);
    const auto temporary = directory.getChildFile(core::projectTempFileName);

    if (!writeTextFile(temporary, json, result.error))
        return result;

    keepPreviousVersion(destination, json);

    if (!replaceFileAtomically(temporary, destination, result.error))
        return result;

    result.ok = true;
    result.error.clear();
    result.document = document;
    applyMissingFlags(result.document, toUtf8(directory.getFullPathName()));
    return result;
}

}
