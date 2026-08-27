#include "WavTestSupport.h"

#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/PianoRollPlayback.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <vector>

#ifdef _MSC_VER
#include <malloc.h>
#endif

using essekstudio::core::defaultMilliBpm;
using essekstudio::core::defaultRootPitch;
using essekstudio::core::makeEntityId;
using essekstudio::core::PianoRollSequence;
using essekstudio::core::ProjectDocument;
using essekstudio::core::sampleForMusicalTick;
using essekstudio::core::sampleForPatternStep;
using essekstudio::core::stepVelocityToGain;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::compilePreparedPianoRoll;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::OfflineRenderConfig;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::phaseIncrementForSemitones;
using essekstudio::engine::phaseOneQ32;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::renderProjectOffline;
using essekstudio::engine::SamplerEngine;

namespace {

struct PreparedFixture
{
    juce::File file;
    ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    essekstudio::core::EntityId assetId;
    int frames {0};
    double sampleRate {48000.0};
};

PreparedFixture makeRampAsset(int frames, const std::string& stem, double sampleRate = 48000.0)
{
    PreparedFixture fixture;
    fixture.frames = frames;
    fixture.sampleRate = sampleRate;
    fixture.file = essekstudio::tests::writeTempWav(stem, sampleRate, 1, frames,
        [frames](int, int frame) { return static_cast<float>(frame) / static_cast<float>(frames); });
    auto decoded = decodeWavFile(fixture.file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = sampleRate;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    fixture.document.addAsset(asset);
    fixture.assetId = asset.id;
    fixture.prepared.emplace(asset.id.value, decoded.asset);
    return fixture;
}

PreparedFixture makeLevelAsset(int frames, float level, const std::string& stem, double sampleRate = 48000.0)
{
    PreparedFixture fixture;
    fixture.frames = frames;
    fixture.sampleRate = sampleRate;
    fixture.file = essekstudio::tests::writeTempWav(stem, sampleRate, 1, frames,
        [level](int, int) { return level; });
    auto decoded = decodeWavFile(fixture.file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = sampleRate;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    fixture.document.addAsset(asset);
    fixture.assetId = asset.id;
    fixture.prepared.emplace(asset.id.value, decoded.asset);
    return fixture;
}

EngineSnapshot compilePiano(const PreparedFixture& fixture, const PianoRollSequence& sequence,
                            std::uint64_t generation = 1, std::int64_t milliBpm = defaultMilliBpm)
{
    PatternCompileInput input;
    input.mode = PlaybackMode::PianoRoll;
    input.milliBpm = milliBpm;
    input.pianoRoll = &sequence;
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, fixture.sampleRate, generation, {}, input);
    REQUIRE(compiled.ok);
    return std::move(compiled.snapshot);
}

void mixGraph(const EngineSnapshot& snapshot, SamplerEngine& sampler, std::int64_t start, int count,
              float* left, float* right)
{
    std::fill(left, left + count, 0.0f);
    std::fill(right, right + count, 0.0f);
    float* channels[2] = { left, right };
    mixPreparedClips(snapshot, start, count, channels, 2);
    sampler.mix(snapshot, start, count, channels, 2);
}

OfflineRenderBuffers renderBlocks(const EngineSnapshot& snapshot, std::int64_t start, std::int64_t frames, int blockSize)
{
    OfflineRenderBuffers out;
    out.left.assign(static_cast<std::size_t>(frames), 0.0f);
    out.right.assign(static_cast<std::size_t>(frames), 0.0f);
    std::vector<float> left(static_cast<std::size_t>(blockSize), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(blockSize), 0.0f);
    SamplerEngine sampler;
    std::int64_t done = 0;
    while (done < frames)
    {
        const auto remaining = frames - done;
        const auto count = remaining < static_cast<std::int64_t>(blockSize) ? static_cast<int>(remaining) : blockSize;
        mixGraph(snapshot, sampler, start + done, count, left.data(), right.data());
        std::copy(left.begin(), left.begin() + count, out.left.begin() + static_cast<std::ptrdiff_t>(done));
        std::copy(right.begin(), right.begin() + count, out.right.begin() + static_cast<std::ptrdiff_t>(done));
        done += count;
    }
    return out;
}

void requireEqual(const std::vector<float>& left, const std::vector<float>& right, float margin = 1.0e-6f)
{
    REQUIRE(left.size() == right.size());
    for (std::size_t i = 0; i < left.size(); ++i)
        REQUIRE(left[i] == Catch::Approx(right[i]).margin(margin));
}

[[nodiscard]] const essekstudio::engine::PreparedBuffer* noteBuffer(const EngineSnapshot& snapshot)
{
    if (snapshot.pianoRoll.notes.empty() || snapshot.samplerSources.empty())
        return nullptr;
    const auto sourceIndex = snapshot.pianoRoll.notes.front().sourceIndex;
    if (sourceIndex < 0 || sourceIndex >= static_cast<int>(snapshot.samplerSources.size()))
        return nullptr;
    const auto bufferIndex = snapshot.samplerSources[static_cast<std::size_t>(sourceIndex)].bufferIndex;
    if (bufferIndex < 0 || bufferIndex >= static_cast<int>(snapshot.buffers.size()))
        return nullptr;
    return &snapshot.buffers[static_cast<std::size_t>(bufferIndex)];
}

[[nodiscard]] float sourceSample(const essekstudio::engine::PreparedBuffer& buffer, std::int64_t index)
{
    const float* source = essekstudio::engine::snapshotChannel(buffer, 0);
    if (source == nullptr || index < 0 || index >= buffer.frameCount)
        return 0.0f;
    return source[index];
}

[[nodiscard]] std::int64_t independentSample(std::int64_t tick, std::int64_t rate, std::int64_t milliBpm)
{
    const double num = static_cast<double>(tick) * static_cast<double>(rate) * 60000.0;
    const double den = 960.0 * static_cast<double>(milliBpm);
    return static_cast<std::int64_t>(std::floor(num / den + 0.5));
}

#ifdef _MSC_VER
std::size_t crtHeapUsedBytes()
{
    _HEAPINFO info {};
    info._pentry = nullptr;
    std::size_t used = 0;
    int status = _HEAPOK;
    while ((status = _heapwalk(&info)) == _HEAPOK)
    {
        if (info._useflag == _USEDENTRY)
            used += info._size;
    }
    return status == _HEAPEND ? used : static_cast<std::size_t>(-1);
}
#endif

} // namespace

TEST_CASE("phase increment is exact for octaves and prepared outside callback")
{
    std::uint64_t increment = 0;
    REQUIRE(phaseIncrementForSemitones(0, increment));
    REQUIRE(increment == phaseOneQ32);
    REQUIRE(phaseIncrementForSemitones(12, increment));
    REQUIRE(increment == (phaseOneQ32 << 1));
    REQUIRE(phaseIncrementForSemitones(-12, increment));
    REQUIRE(increment == (phaseOneQ32 >> 1));
    REQUIRE(phaseIncrementForSemitones(7, increment));
    const auto expected = static_cast<std::uint64_t>(std::llround(std::exp2(7.0 / 12.0) * static_cast<double>(phaseOneQ32)));
    REQUIRE(increment == expected);
}

TEST_CASE("fractional and distant musical ticks match an independent absolute formula")
{
    REQUIRE(sampleForMusicalTick(240, 44100, 120000) == independentSample(240, 44100, 120000));
    REQUIRE(sampleForMusicalTick(960, 44100, 120000) == independentSample(960, 44100, 120000));
    REQUIRE(sampleForMusicalTick(240, 48000, 123456) == independentSample(240, 48000, 123456));
    REQUIRE(sampleForMusicalTick(960, 48000, 123456) == independentSample(960, 48000, 123456));
    REQUIRE(sampleForMusicalTick(96000, 48000, 120000) == independentSample(96000, 48000, 120000));
    REQUIRE(sampleForMusicalTick(960000, 48000, 120000) == independentSample(960000, 48000, 120000));
    REQUIRE(sampleForMusicalTick(960, 48000, 120000) == sampleForPatternStep(4, 48000, 120000));
}

TEST_CASE("unity piano roll pitch copies source until note-off")
{
    auto fixture = makeRampAsset(8000, "essek-4b-unity");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE(sequence.rootPitch() == defaultRootPitch);
    REQUIRE_FALSE(sequence.addNote(0, 240, 60, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    REQUIRE(snapshot.pianoRoll.notes.size() == 1);
    REQUIRE(snapshot.pianoRoll.notes.front().phaseIncrementQ32 == phaseOneQ32);
    REQUIRE(snapshot.pianoRoll.notes.front().noteOnSample == 0);
    REQUIRE(snapshot.pianoRoll.notes.front().noteOffSample == 6000);
    REQUIRE(snapshot.pianoRoll.notes.front().gain == 1.0f);

    auto rendered = renderBlocks(snapshot, 0, 7000, 64);
    const auto* buffer = noteBuffer(snapshot);
    REQUIRE(buffer != nullptr);
    for (int i = 0; i < 6000; ++i)
        REQUIRE(rendered.left[static_cast<std::size_t>(i)]
                == Catch::Approx(sourceSample(*buffer, i)).margin(1.0e-6f));
    REQUIRE(rendered.left[6000] == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("octave up consumes source at 2x and shortens natural lifetime")
{
    auto fixture = makeRampAsset(8000, "essek-4b-oct-up");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 3840, 72, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    REQUIRE(snapshot.pianoRoll.notes.front().phaseIncrementQ32 == (phaseOneQ32 << 1));
    auto rendered = renderBlocks(snapshot, 0, 5000, 128);
    const auto* buffer = noteBuffer(snapshot);
    REQUIRE(buffer != nullptr);
    const auto natural = buffer->frameCount / 2;
    for (int i = 0; i < static_cast<int>(natural); ++i)
        REQUIRE(rendered.left[static_cast<std::size_t>(i)]
                == Catch::Approx(sourceSample(*buffer, static_cast<std::int64_t>(i) * 2)).margin(1.0e-6f));
    REQUIRE(rendered.left[static_cast<std::size_t>(natural)] == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("octave down interpolates half-frames and doubles natural lifetime")
{
    auto fixture = makeRampAsset(200, "essek-4b-oct-down");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 3840, 48, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    REQUIRE(snapshot.pianoRoll.notes.front().phaseIncrementQ32 == (phaseOneQ32 >> 1));
    auto rendered = renderBlocks(snapshot, 0, 500, 33);
    const auto* buffer = noteBuffer(snapshot);
    REQUIRE(buffer != nullptr);
    REQUIRE(rendered.left[0] == Catch::Approx(sourceSample(*buffer, 0)).margin(1.0e-6f));
    REQUIRE(rendered.left[1]
            == Catch::Approx((sourceSample(*buffer, 0) + sourceSample(*buffer, 1)) * 0.5f).margin(1.0e-5f));
    REQUIRE(rendered.left[2] == Catch::Approx(sourceSample(*buffer, 1)).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("non-octave plus seven uses prepared increment against an independent ratio")
{
    auto fixture = makeRampAsset(400, "essek-4b-plus7");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 960, 67, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    const double ratio = std::exp2(7.0 / 12.0);
    auto rendered = renderBlocks(snapshot, 0, 80, 17);
    const auto* buffer = noteBuffer(snapshot);
    REQUIRE(buffer != nullptr);
    for (int i = 0; i < 40; ++i)
    {
        const double pos = static_cast<double>(i) * ratio;
        const auto index = static_cast<int>(std::floor(pos));
        const float frac = static_cast<float>(pos - static_cast<double>(index));
        const float first = sourceSample(*buffer, index);
        const float second = sourceSample(*buffer, index + 1);
        const float expected = first + (second - first) * frac;
        REQUIRE(rendered.left[static_cast<std::size_t>(i)] == Catch::Approx(expected).margin(2.0e-4f));
    }
    fixture.file.deleteFile();
}

TEST_CASE("piano roll velocity uses existing 1..127 gain")
{
    auto fixture = makeLevelAsset(4000, 1.0f, "essek-4b-vel");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 240, 60, 64).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    REQUIRE(snapshot.pianoRoll.notes.front().gain == Catch::Approx(stepVelocityToGain(64)));
    auto rendered = renderBlocks(snapshot, 0, 16, 16);
    const auto* buffer = noteBuffer(snapshot);
    REQUIRE(buffer != nullptr);
    REQUIRE(rendered.left[0]
            == Catch::Approx(sourceSample(*buffer, 0) * stepVelocityToGain(64)).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("note start offset is silent before on and exact at off")
{
    auto fixture = makeLevelAsset(20000, 0.5f, "essek-4b-offset");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(240, 240, 60, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    REQUIRE(snapshot.pianoRoll.notes.front().noteOnSample == 6000);
    REQUIRE(snapshot.pianoRoll.notes.front().noteOffSample == 12000);
    auto rendered = renderBlocks(snapshot, 0, 13000, 256);
    REQUIRE(rendered.left[5999] == Catch::Approx(0.0f).margin(1.0e-7f));
    REQUIRE(rendered.left[6000] == Catch::Approx(0.5f).margin(1.0e-6f));
    REQUIRE(rendered.left[11999] == Catch::Approx(0.5f).margin(1.0e-6f));
    REQUIRE(rendered.left[12000] == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("same-pitch overlapping notes have independent note-off")
{
    auto fixture = makeLevelAsset(30000, 0.25f, "essek-4b-same-pitch");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 960, 60, 127).empty());
    REQUIRE_FALSE(sequence.addNote(480, 1440, 60, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    REQUIRE(snapshot.pianoRoll.notes.size() == 2);
    auto rendered = renderBlocks(snapshot, 0, 50000, 128);
    const auto* buffer = noteBuffer(snapshot);
    REQUIRE(buffer != nullptr);
    const auto peak = sourceSample(*buffer, 0);
    REQUIRE(rendered.left[0] == Catch::Approx(peak).margin(1.0e-6f));
    REQUIRE(rendered.left[12000] == Catch::Approx(peak * 2.0f).margin(1.0e-5f));
    REQUIRE(rendered.left[24000] == Catch::Approx(peak).margin(1.0e-6f));
    REQUIRE(rendered.left[36000] == Catch::Approx(peak).margin(1.0e-6f));
    REQUIRE(rendered.left[48000] == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("overlapping different pitches sum independent voices")
{
    auto fixture = makeLevelAsset(20000, 0.2f, "essek-4b-chord");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 960, 60, 127).empty());
    REQUIRE_FALSE(sequence.addNote(0, 960, 64, 127).empty());
    REQUIRE_FALSE(sequence.addNote(0, 960, 67, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    REQUIRE(snapshot.pianoRoll.notes.size() == 3);
    auto rendered = renderBlocks(snapshot, 0, 16, 16);
    const auto* buffer = noteBuffer(snapshot);
    REQUIRE(buffer != nullptr);
    REQUIRE(rendered.left[0] == Catch::Approx(sourceSample(*buffer, 0) * 3.0f).margin(1.0e-5f));
    fixture.file.deleteFile();
}

TEST_CASE("source end stops a high-pitch note before musical note-off")
{
    auto fixture = makeLevelAsset(100, 0.8f, "essek-4b-src-end");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 3840, 72, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    auto rendered = renderBlocks(snapshot, 0, 200, 32);
    const auto* buffer = noteBuffer(snapshot);
    REQUIRE(buffer != nullptr);
    REQUIRE(rendered.left[0] == Catch::Approx(sourceSample(*buffer, 0)).margin(1.0e-6f));
    REQUIRE(rendered.left[50] == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("block size does not change piano roll output")
{
    auto fixture = makeRampAsset(8000, "essek-4b-blocks");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 960, 60, 100).empty());
    REQUIRE_FALSE(sequence.addNote(240, 480, 67, 80).empty());
    REQUIRE_FALSE(sequence.addNote(480, 960, 60, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    const auto reference = renderBlocks(snapshot, 0, 30000, 64);
    for (int block : {1, 17, 33, 64, 128, 256, 512})
        requireEqual(reference.left, renderBlocks(snapshot, 0, 30000, block).left, 1.0e-5f);
    fixture.file.deleteFile();
}

TEST_CASE("callback boundaries do not duplicate or miss note-on or note-off")
{
    auto fixture = makeLevelAsset(20000, 1.0f, "essek-4b-boundary");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(240, 240, 60, 127).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    const auto on = snapshot.pianoRoll.notes.front().noteOnSample;
    const auto off = snapshot.pianoRoll.notes.front().noteOffSample;
    auto rendered = renderBlocks(snapshot, 0, off + 8, 1);
    const auto* buffer = noteBuffer(snapshot);
    REQUIRE(buffer != nullptr);
    const auto peak = sourceSample(*buffer, 0);
    REQUIRE(rendered.left[static_cast<std::size_t>(on - 1)] == Catch::Approx(0.0f).margin(1.0e-7f));
    REQUIRE(rendered.left[static_cast<std::size_t>(on)] == Catch::Approx(peak).margin(1.0e-6f));
    REQUIRE(rendered.left[static_cast<std::size_t>(off - 1)] == Catch::Approx(peak).margin(1.0e-6f));
    REQUIRE(rendered.left[static_cast<std::size_t>(off)] == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("seek reconstructs sounding pitched notes and not exhausted sources")
{
    auto fixture = makeRampAsset(8000, "essek-4b-seek");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 1920, 60, 80).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    const auto reference = renderBlocks(snapshot, 0, 20000, 64);

    OfflineRenderBuffers fromSeek;
    fromSeek.left.assign(10000, 0.0f);
    fromSeek.right.assign(10000, 0.0f);
    SamplerEngine sampler;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    std::int64_t done = 0;
    const std::int64_t seek = 3000;
    while (done < 10000)
    {
        const auto count = static_cast<int>(std::min<std::int64_t>(64, 10000 - done));
        mixGraph(snapshot, sampler, seek + done, count, left.data(), right.data());
        std::copy(left.begin(), left.begin() + count, fromSeek.left.begin() + static_cast<std::ptrdiff_t>(done));
        done += count;
    }
    for (int i = 0; i < 10000; ++i)
        REQUIRE(fromSeek.left[static_cast<std::size_t>(i)]
                == Catch::Approx(reference.left[static_cast<std::size_t>(seek + i)]).margin(1.0e-5f));

    PianoRollSequence high;
    high.setAssetId(fixture.assetId);
    REQUIRE_FALSE(high.addNote(0, 3840, 72, 127).empty());
    const auto highSnap = compilePiano(fixture, high, 2);
    SamplerEngine exhausted;
    std::vector<float> silent(64, 0.0f);
    std::vector<float> silentR(64, 0.0f);
    mixGraph(highSnap, exhausted, 5000, 64, silent.data(), silentR.data());
    REQUIRE(silent[0] == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("live edits do not retro-fire and keep captured pitch gain and note-off")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4b-live");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 1920, 60, 127).empty());
    auto first = compilePiano(fixture, sequence, 1);
    SamplerEngine sampler;
    std::vector<float> left(100, 0.0f);
    std::vector<float> right(100, 0.0f);
    mixGraph(first, sampler, 0, 100, left.data(), right.data());
    const auto* buffer = noteBuffer(first);
    REQUIRE(buffer != nullptr);
    const auto peak = sourceSample(*buffer, 0);
    REQUIRE(left[0] == Catch::Approx(peak).margin(1.0e-6f));

    sequence.setRootPitch(48);
    REQUIRE(sequence.resizeNote(sequence.notes().front().id, 240));
    REQUIRE(sequence.setNoteVelocity(sequence.notes().front().id, 1));
    REQUIRE(sequence.moveNote(sequence.notes().front().id, 0, 72));
    auto edited = compilePiano(fixture, sequence, 2);
    mixGraph(edited, sampler, 100, 100, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(peak).margin(1.0e-6f));

    REQUIRE_FALSE(sequence.addNote(0, 240, 60, 127).empty());
    auto withPast = compilePiano(fixture, sequence, 3);
    mixGraph(withPast, sampler, 200, 100, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(peak).margin(1.0e-6f));

    SamplerEngine seeker;
    mixGraph(withPast, seeker, 50, 16, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(peak + peak / 127.0f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("playback modes isolate pattern song and piano roll sequencers")
{
    auto fixture = makeLevelAsset(8000, 0.5f, "essek-4b-modes");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());

    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 240, 60, 127).empty());

    PatternCompileInput patternInput;
    patternInput.pattern = pattern;
    patternInput.mode = PlaybackMode::Pattern;
    patternInput.pianoRoll = &sequence;
    auto patternSnap = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 1, {}, patternInput);
    REQUIRE(patternSnap.ok);
    REQUIRE(patternSnap.snapshot.pianoRoll.notes.empty());
    REQUIRE_FALSE(patternSnap.snapshot.preparedPattern.events.empty());

    PatternCompileInput songInput;
    songInput.mode = PlaybackMode::Song;
    songInput.pianoRoll = &sequence;
    auto songSnap = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 2, {}, songInput);
    REQUIRE(songSnap.ok);
    REQUIRE(songSnap.snapshot.pianoRoll.notes.empty());
    REQUIRE_FALSE(songSnap.snapshot.arrangement.clips.empty());
    REQUIRE(songSnap.snapshot.preparedPattern.stepCount == 0);

    const auto pianoSnap = compilePiano(fixture, sequence, 3);
    REQUIRE_FALSE(pianoSnap.pianoRoll.notes.empty());
    REQUIRE(pianoSnap.preparedPattern.stepCount == 0);
    REQUIRE(pianoSnap.arrangement.clips.empty());
    fixture.file.deleteFile();
}

TEST_CASE("realtime-style and offline piano roll rendering are equivalent")
{
    auto fixture = makeRampAsset(6000, "essek-4b-offline", 48000.0);
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 960, 60, 127).empty());
    REQUIRE_FALSE(sequence.addNote(240, 480, 64, 64).empty());
    REQUIRE_FALSE(sequence.addNote(0, 480, 67, 100).empty());
    REQUIRE_FALSE(sequence.addNote(480, 1440, 60, 80).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    const auto realtime = renderBlocks(snapshot, 0, 40000, 17);
    OfflineRenderBuffers offline;
    REQUIRE(renderOfflineToBuffers(snapshot, 0, 40000, 64, offline).ok);
    requireEqual(realtime.left, offline.left, 1.0e-5f);

    auto fixture44 = makeRampAsset(4000, "essek-4b-offline-44", 44100.0);
    PianoRollSequence sequence44;
    sequence44.setAssetId(fixture44.assetId);
    REQUIRE_FALSE(sequence44.addNote(0, 960, 61, 90).empty());
    const auto snap44 = compilePiano(fixture44, sequence44);
    const auto realtime44 = renderBlocks(snap44, 0, 20000, 33);
    OfflineRenderBuffers offline44;
    REQUIRE(renderOfflineToBuffers(snap44, 0, 20000, 128, offline44).ok);
    requireEqual(realtime44.left, offline44.left, 1.0e-5f);

    OfflineRenderConfig config;
    config.startTicks = 0;
    config.endTicks = essekstudio::core::musicalTickToTimelineTicks(1920, defaultMilliBpm);
    config.sampleRate = 48000.0;
    config.mode = PlaybackMode::PianoRoll;
    config.pianoRoll = sequence;
    OfflineRenderBuffers projectBuffers;
    REQUIRE(renderProjectOffline(fixture.document, fixture.prepared, config, projectBuffers).ok);

    fixture.file.deleteFile();
    fixture44.file.deleteFile();
}

#ifdef _MSC_VER
TEST_CASE("piano roll mix path does not grow the CRT heap")
{
    auto fixture = makeRampAsset(4000, "essek-4b-heap");
    PianoRollSequence sequence;
    sequence.setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence.addNote(0, 960, 60, 127).empty());
    REQUIRE_FALSE(sequence.addNote(240, 480, 67, 80).empty());
    const auto snapshot = compilePiano(fixture, sequence);
    SamplerEngine sampler;
    std::vector<float> left(256, 0.0f);
    std::vector<float> right(256, 0.0f);
    mixGraph(snapshot, sampler, 0, 256, left.data(), right.data());
    const auto before = crtHeapUsedBytes();
    REQUIRE(before != static_cast<std::size_t>(-1));
    for (int i = 1; i < 40; ++i)
        mixGraph(snapshot, sampler, static_cast<std::int64_t>(i) * 256, 256, left.data(), right.data());
    const auto after = crtHeapUsedBytes();
    REQUIRE(after == before);
    fixture.file.deleteFile();
}
#endif
