#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/engine/HostedProcessor.h>
#include <essekstudio/engine/PluginCatalog.h>
#include <essekstudio/engine/PluginRuntimeHost.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <array>
#include <cstring>
#include <thread>

using namespace essekstudio;
namespace {
struct Probe { int created = 0, destroyed = 0, resets = 0; std::thread::id destructionThread; };
class Instrument final : public engine::HostedProcessor
{
public:
    explicit Instrument(Probe& p) : probe(p) { ++probe.created; }
    ~Instrument() override { ++probe.destroyed; probe.destructionThread = std::this_thread::get_id(); }
    void prepare(double, int) override { resetNotes(); }
    void releaseResources() override { resetNotes(); }
    void processStereo(float*, float*, int, const engine::HostPlayHeadState&) noexcept override {}
    void resetNotes() noexcept override { voices.fill(0); ++probe.resets; }
    void processInstrument(float* left, float* right, int frames, const engine::HostPlayHeadState& head,
        std::span<const engine::HostedNoteEvent> events, std::span<const engine::HostedNoteEvent> live) noexcept override
    {
        std::size_t scheduled = 0, audition = 0;
        for (int i = 0; i < frames; ++i)
        {
            auto consume = [&](auto batch, auto& cursor)
            {
                while (cursor < batch.size() && batch[cursor].sample == head.samplePosition + i)
                {
                    const auto& event = batch[cursor++];
                    if (event.pitch >= 0 && event.pitch < 128)
                        voices[event.pitch] = event.velocity / 127.0f * (event.pitch + 1) / 128.0f;
                }
            };
            consume(events, scheduled); consume(live, audition);
            float value = 0;
            for (float voice : voices) value += voice;
            left[i] = right[i] = value * gain;
        }
    }
    bool getState(std::vector<std::uint8_t>& out) override
    { out.resize(sizeof(gain)); std::memcpy(out.data(), &gain, sizeof(gain)); return true; }
    bool setState(const std::vector<std::uint8_t>& state) override
    { if (state.size() != sizeof(gain)) return false; std::memcpy(&gain, state.data(), sizeof(gain)); return std::isfinite(gain); }
    int latencySamples() const noexcept override { return 0; }
    float gain = 1;
private:
    Probe& probe;
    std::array<float, 128> voices {};
};
struct Factory : engine::HostedProcessorFactory
{
    Probe probe;
    bool available = true;
    Instrument* latest = nullptr;
    bool isAvailable(const core::MixerFxPluginDescriptor& d) const override
    { return available && d.role == core::PluginRole::Instrument; }
    std::unique_ptr<engine::HostedProcessor> create(const core::MixerFxPluginDescriptor& d,
        const std::vector<std::uint8_t>& state, double rate, int block, std::string& error) override
    {
        if (!isAvailable(d)) return {};
        auto instrument = std::make_unique<Instrument>(probe);
        instrument->prepare(rate, block);
        if (!state.empty() && !instrument->setState(state)) { error = "bad instrument state"; return {}; }
        latest = instrument.get(); return instrument;
    }
};
core::MixerFxPluginDescriptor descriptor()
{
    auto d = engine::makeMockPluginDescriptor("phase5h-instrument", "Test Instrument");
    d.role = core::PluginRole::Instrument; return d;
}
struct Fixture
{
    core::ProjectDocument doc;
    Factory factory;
    engine::PluginRuntimeHost host;
    engine::MixerEngine mixer;
    engine::SamplerEngine sampler;
    Fixture() { REQUIRE(doc.selectedPianoRollSequence()->assignInstrument(descriptor())); }
    core::EntityId id() { return doc.selectedPianoRollSequence()->instrument()->slot.id; }
    engine::EngineSnapshot compile(engine::PlaybackMode mode = engine::PlaybackMode::PianoRoll, std::uint64_t generation = 1)
    {
        host.reconcile(doc, factory, 48000, 512); host.applyPending();
        engine::PatternCompileInput input;
        input.mode = mode; input.milliBpm = doc.tempo().milliBpm();
        input.milliPercent = doc.swing().milliPercent(); input.pianoRoll = doc.selectedPianoRollSequence();
        auto compiled = engine::compileSnapshot(doc, {}, 48000, generation, {}, input, &host);
        REQUIRE(compiled.ok); return std::move(compiled.snapshot);
    }
    std::vector<float> render(const engine::EngineSnapshot& snapshot, int start, int frames, bool playing = true)
    {
        std::vector<float> left(frames), right(frames); float* output[] {left.data(), right.data()};
        mixer.mix(snapshot, sampler, start, frames, output, 2, playing, &host); return left;
    }
};
}

TEST_CASE("5H plugin metadata classifies roles and identity includes role")
{
    juce::PluginDescription d; d.pluginFormatName = "VST3"; d.isInstrument = true;
    REQUIRE(engine::descriptorFromDescription(d).role == core::PluginRole::Instrument);
    REQUIRE_FALSE(engine::isCompatibleVst3AudioEffect(d));
    d.isInstrument = false;
    REQUIRE(engine::descriptorFromDescription(d).role == core::PluginRole::AudioEffect);
    REQUIRE(engine::isCompatibleVst3AudioEffect(d));
    auto instrument = descriptor(), effect = instrument; effect.role = core::PluginRole::AudioEffect;
    REQUIRE_FALSE(core::pluginDescriptorsMatch(instrument, effect));
}
TEST_CASE("5H instrument rejects effect assignment")
{
    core::PianoRollSequence seq;
    REQUIRE_FALSE(seq.assignInstrument(engine::makeMockPluginDescriptor()));
    REQUIRE_FALSE(seq.instrument());
}
TEST_CASE("5H schema 10 instrument identity state routing and flags round trip")
{
    Fixture f; auto& instance = *f.doc.selectedPianoRollSequence()->instrument();
    instance.slot.pluginState = {0, 255, 42, 0}; instance.slot.bypass = true; instance.missing = true;
    const auto json = engine::serializeProjectJson(f.doc);
    REQUIRE(json.find("\"schemaVersion\": 10") != std::string::npos);
    auto loaded = engine::parseProjectJson(json, {}); REQUIRE(loaded.ok);
    const auto& sequence = *loaded.document.selectedPianoRollSequence();
    REQUIRE(sequence.instrument());
    REQUIRE(sequence.instrument()->slot.id == instance.slot.id);
    REQUIRE(sequence.instrument()->slot.pluginState == instance.slot.pluginState);
    REQUIRE(sequence.instrument()->slot.bypass); REQUIRE(sequence.instrument()->missing);
    REQUIRE(sequence.mixerChannelId() == f.doc.defaultMixerChannelId());
    REQUIRE(engine::serializeProjectJson(loaded.document) == json);
}
TEST_CASE("5H schema 9 migration is deterministic and adds no instruments")
{
    core::ProjectDocument document;
    auto json = juce::String(engine::serializeProjectJson(document)).replace("\"schemaVersion\": 10", "\"schemaVersion\": 9").toStdString();
    auto a = engine::parseProjectJson(json, {}), b = engine::parseProjectJson(json, {});
    REQUIRE(a.ok); REQUIRE(b.ok);
    REQUIRE_FALSE(a.document.selectedPianoRollSequence()->instrument());
    REQUIRE(engine::serializeProjectJson(a.document) == engine::serializeProjectJson(b.document));
    REQUIRE(engine::serializeProjectJson(a.document) == engine::serializeProjectJson(document));
}
TEST_CASE("5H duplicate sequence creates a distinct instrument identity")
{
    Fixture f; const auto original = f.id();
    auto duplicate = f.doc.duplicatePianoRollSequence(f.doc.selectedPianoRollSequenceId());
    REQUIRE_FALSE(duplicate.empty());
    REQUIRE(f.doc.findPianoRollSequence(duplicate)->instrument()->slot.id != original);
}
TEST_CASE("5H duplicate hosted slot identities are rejected")
{
    Fixture f; auto content = f.doc.contents();
    auto duplicate = content.pianoRoll.sequences.front(); duplicate.assignFreshIdentities();
    duplicate.instrument()->slot.id = f.id(); content.pianoRoll.sequences.push_back(duplicate);
    REQUIRE_FALSE(core::validateProjectContents(content).empty());
}
TEST_CASE("5H invalid instrument role and state encoding are rejected")
{
    Fixture f;
    auto json = juce::String(engine::serializeProjectJson(f.doc));
    SECTION("role") { json = json.replace("\"role\": \"instrument\"", "\"role\": \"other\""); }
    SECTION("base64") { json = json.replace("\"state\": \"\"", "\"state\": \"%bad%\""); }
    REQUIRE_FALSE(engine::parseProjectJson(json.toStdString(), {}).ok);
}
TEST_CASE("5H runtime constructs once and restores saved instrument state")
{
    Fixture f; f.compile(); REQUIRE(f.factory.probe.created == 1);
    f.factory.latest->gain = 0.375f;
    std::unordered_map<std::string, std::vector<std::uint8_t>> captured; std::string error;
    REQUIRE(f.host.captureAll(engine::externalPluginSlotIds(f.doc), captured, error));
    REQUIRE(f.doc.setMixerFxPluginState(f.id(), captured.at(f.id().value)));
    auto loaded = engine::parseProjectJson(engine::serializeProjectJson(f.doc), {}); REQUIRE(loaded.ok);
    f.host.replaceProject(); REQUIRE(f.factory.probe.destroyed == 1);
    f.doc = loaded.document; f.compile(); REQUIRE(f.factory.latest->gain == 0.375f);
    f.compile(); REQUIRE(f.factory.probe.created == 2);
}
TEST_CASE("5H restoration failure preserves project metadata and becomes silent")
{
    Fixture f; f.doc.selectedPianoRollSequence()->instrument()->slot.pluginState = {1};
    auto snapshot = f.compile(); REQUIRE(f.host.isMissing(f.id()));
    auto output = f.render(snapshot, 0, 128); REQUIRE(std::all_of(output.begin(), output.end(), [](float x) { return x == 0; }));
    REQUIRE(f.doc.selectedPianoRollSequence()->instrument()->slot.pluginState == std::vector<std::uint8_t>{1});
}
TEST_CASE("5H sample offset note on and off are exact")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(1, 1, 63, 127); // 25 samples per tick at 120 BPM
    auto snapshot = f.compile(); REQUIRE(snapshot.instruments[0].events[0].sample == 25);
    auto audio = f.render(snapshot, 0, 80);
    for (int i = 0; i < 80; ++i) REQUIRE(audio[i] == (i >= 25 && i < 50 ? 0.5f : 0.0f));
}
TEST_CASE("5H multiple notes retain deterministic same sample ordering")
{
    Fixture f; auto* s = f.doc.selectedPianoRollSequence();
    s->addNote(0, 1, 63, 127); s->addNote(1, 1, 63, 127); s->addNote(1, 1, 31, 127);
    auto snapshot = f.compile(); auto audio = f.render(snapshot, 0, 75);
    REQUIRE(audio[0] == 0.5f); REQUIRE(audio[24] == 0.5f);
    REQUIRE(audio[25] == 0.75f); REQUIRE(audio[49] == 0.75f); REQUIRE(audio[50] == 0);
}
TEST_CASE("5H exact block boundary notes are neither skipped nor duplicated")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(1, 1, 63, 127); auto snapshot = f.compile();
    auto a = f.render(snapshot, 0, 25), b = f.render(snapshot, 25, 25), c = f.render(snapshot, 50, 25);
    REQUIRE(a.back() == 0); REQUIRE(b.front() == 0.5f); REQUIRE(b.back() == 0.5f); REQUIRE(c.front() == 0);
}
TEST_CASE("5H stop clears playing instrument voices")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(0, 960, 63, 127); auto snapshot = f.compile();
    REQUIRE(f.render(snapshot, 0, 128)[0] == 0.5f);
    REQUIRE(f.render(snapshot, 128, 128, false)[0] == 0);
}
TEST_CASE("5H seek loop discontinuity resets before retrigger")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(0, 960, 63, 127); auto snapshot = f.compile();
    f.render(snapshot, 0, 128); int before = f.factory.probe.resets;
    REQUIRE(f.render(snapshot, 0, 128)[0] == 0.5f); REQUIRE(f.factory.probe.resets > before);
    REQUIRE(f.render(snapshot, 1000, 128)[0] == 0); // no stale held note after seek
}
TEST_CASE("5H explicit reset at unchanged stopped position clears audition")
{
    Fixture f; auto snapshot = f.compile();
    REQUIRE(f.sampler.pushLiveMidi({engine::LiveMidiKind::NoteOn, 1, 63, 127, 1}));
    REQUIRE(f.render(snapshot, 0, 128, false)[0] == 0.5f);
    f.mixer.requestInstrumentReset(); REQUIRE(f.render(snapshot, 0, 128, false)[0] == 0);
}
TEST_CASE("5H live audition note off and panic release instrument")
{
    Fixture f; auto snapshot = f.compile();
    REQUIRE(f.sampler.pushLiveMidi({engine::LiveMidiKind::NoteOn, 1, 63, 127, 1}));
    REQUIRE(f.render(snapshot, 0, 64, false)[0] == 0.5f);
    SECTION("note off") { REQUIRE(f.sampler.pushLiveMidi({engine::LiveMidiKind::NoteOff, 1, 63, 0, 2})); }
    SECTION("panic") { f.sampler.requestLiveMidiPanic(); }
    REQUIRE(f.render(snapshot, 0, 64, false)[0] == 0);
}
TEST_CASE("5H hosted output enters existing insert effect and master gain path")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(0, 10, 63, 127);
    auto slot = core::makeDefaultMixerFxSlot(core::MixerFxType::HardClip); slot.thresholdMilli = 100;
    REQUIRE_FALSE(f.doc.addMixerFxSlot(f.doc.defaultMixerChannelId(), slot).empty());
    REQUIRE(f.doc.setMasterVolume(-6000)); auto snapshot = f.compile(); auto audio = f.render(snapshot, 0, 128);
    REQUIRE(audio[0] == Catch::Approx(0.1f * core::mixerMilliDbToLinear(-6000)));
}
TEST_CASE("5H hosted output respects mute")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(0, 10, 63, 127);
    f.doc.setMixerMute(f.doc.defaultMixerChannelId(), true); auto snapshot = f.compile();
    REQUIRE(f.render(snapshot, 0, 128)[0] == 0);
}
TEST_CASE("5H hosted output respects solo and source routing")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(0, 10, 63, 127);
    auto other = f.doc.createMixerChannel(); f.doc.setMixerSolo(other, true);
    REQUIRE(f.render(f.compile(), 0, 128)[0] == 0);
    REQUIRE(f.doc.setPianoRollSequenceMixerChannel(f.doc.selectedPianoRollSequenceId(), other));
    REQUIRE(f.render(f.compile(engine::PlaybackMode::PianoRoll, 2), 0, 128)[0] == 0.5f);
}
TEST_CASE("5H bypass resets held voices and produces silence")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(0, 960, 63, 127);
    REQUIRE(f.render(f.compile(), 0, 128)[0] == 0.5f);
    f.doc.selectedPianoRollSequence()->instrument()->slot.bypass = true;
    REQUIRE(f.render(f.compile(engine::PlaybackMode::PianoRoll, 2), 128, 128)[0] == 0);
}
TEST_CASE("5H unavailable instrument is retained silent and recoverable")
{
    Fixture f; f.factory.available = false; f.doc.selectedPianoRollSequence()->addNote(0, 960, 63, 127);
    REQUIRE(f.render(f.compile(), 0, 128)[0] == 0); REQUIRE(f.host.isMissing(f.id()));
    auto loaded = engine::parseProjectJson(engine::serializeProjectJson(f.doc), {}); REQUIRE(loaded.ok);
    REQUIRE(loaded.document.selectedPianoRollSequence()->instrument()->slot.id == f.id());
    f.factory.available = true; REQUIRE(f.render(f.compile(engine::PlaybackMode::PianoRoll, 2), 0, 128)[0] == 0.5f);
}
TEST_CASE("5H project replacement retires processors on control thread")
{
    Fixture f; f.compile(); f.host.setAudioThreadId(std::thread::id{});
    f.host.replaceProject(); REQUIRE(f.factory.probe.destroyed == 1);
    REQUIRE(f.factory.probe.destructionThread == std::this_thread::get_id());
    REQUIRE(f.host.controlProcessor(f.id()) == nullptr);
    f.compile(); REQUIRE(f.factory.probe.created == 2);
}
TEST_CASE("5H removing source retires its instrument runtime")
{
    Fixture f; f.compile(); auto id = f.id(); f.doc.selectedPianoRollSequence()->clearInstrument();
    f.compile(); REQUIRE(f.host.indexOf(id) == -1); REQUIRE(f.factory.probe.destroyed == 1);
}
TEST_CASE("5H arrangement clip offsets and clip end gating use musical scheduler")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(0, 960, 63, 127);
    f.doc.addPianoRollClip(f.doc.selectedPianoRollSequenceId(), 2, 2);
    auto snapshot = f.compile(engine::PlaybackMode::Song); auto audio = f.render(snapshot, 0, 125);
    REQUIRE(audio[49] == 0); REQUIRE(audio[50] == 0.5f); REQUIRE(audio[99] == 0.5f); REQUIRE(audio[100] == 0);
}
TEST_CASE("5H offline instrument audio equals live mixer across block sizes")
{
    Fixture f; auto* sequence = f.doc.selectedPianoRollSequence();
    sequence->addNote(1, 3, 63, 127); sequence->addNote(3, 4, 31, 64);
    auto snapshot = f.compile(); auto live = f.render(snapshot, 0, 1000);
    engine::OfflineRenderConfig config; config.mode = engine::PlaybackMode::PianoRoll;
    config.endTicks = core::samplesToTicks(1000, 48000.0); config.blockSize = 37;
    engine::OfflineRenderBuffers offline;
    auto result = engine::renderProjectOffline(f.doc, {}, config, offline, nullptr, {}, &f.factory);
    REQUIRE(result.ok); REQUIRE(offline.left == live); REQUIRE(offline.right == live);
    config.blockSize = 512; engine::OfflineRenderBuffers second;
    REQUIRE(engine::renderProjectOffline(f.doc, {}, config, second, nullptr, {}, &f.factory).ok);
    REQUIRE(second.left == live);
}

#include <essekstudio/engine/Vst3HostedProcessor.h>
namespace {
// JUCE boundary fake: real MidiBuffer conversion and editor lifecycle without a VST installation.
class MidiObservingPlugin final : public juce::AudioPluginInstance
{
public:
    explicit MidiObservingPlugin(int& destructionCount) : destroyed(destructionCount) {}
    ~MidiObservingPlugin() override { ++destroyed; }
    const juce::String getName() const override { return "MIDI observer"; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d.isInstrument = true; d.name = getName(); d.pluginFormatName = "VST3"; }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor(*this); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}
    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        count = 0; auto event = midi.begin();
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            while (event != midi.end() && (*event).samplePosition == i)
            {
                const auto message = (*event).getMessage();
                if (message.isAllSoundOff()) active = false;
                if (message.isNoteOn()) { active = true; level = message.getFloatVelocity(); }
                if (message.isNoteOff()) active = false;
                if ((message.isNoteOn() || message.isNoteOff()) && count < 8)
                { positions[count] = i; pitches[count] = message.getNoteNumber(); ++count; }
                ++event;
            }
            for (int c = 0; c < audio.getNumChannels(); ++c) audio.setSample(c, i, active ? level : 0);
        }
    }
    int count = 0; int positions[8] {}; int pitches[8] {};
private:
    int& destroyed; bool active = false; float level = 0;
};
}
TEST_CASE("5H JUCE boundary converts absolute note positions to MIDI sample offsets")
{
    int destroyed = 0; auto plugin = std::make_unique<MidiObservingPlugin>(destroyed); auto* observer = plugin.get();
    engine::Vst3HostedProcessor wrapper(std::move(plugin), {}); wrapper.prepare(48000, 512);
    float left[64] {}, right[64] {}; engine::HostedNoteEvent events[] {{1007, 72, 127}, {1031, 72, 0}};
    wrapper.processInstrument(left, right, 64, engine::makeHostPlayHead(true, 1000, 48000, 120000), events);
    REQUIRE(observer->count == 2); REQUIRE(observer->positions[0] == 7); REQUIRE(observer->positions[1] == 31);
    REQUIRE(observer->pitches[0] == 72); REQUIRE(left[6] == 0); REQUIRE(left[7] == 1); REQUIRE(left[30] == 1); REQUIRE(left[31] == 0);
}
TEST_CASE("5H hosted editor close and reopen preserve processor and held audio")
{
    juce::ScopedJuceInitialiser_GUI gui;
    int destroyed = 0;
    {
        engine::Vst3HostedProcessor wrapper(std::make_unique<MidiObservingPlugin>(destroyed), {});
        wrapper.prepare(48000, 512);
        {
            std::unique_ptr<juce::AudioProcessorEditor, engine::HostedEditorDeleter> editor(wrapper.instance()->createEditorAndMakeActive());
            REQUIRE(editor != nullptr); REQUIRE(destroyed == 0);
        }
        REQUIRE(destroyed == 0);
        float left[16] {}, right[16] {}; engine::HostedNoteEvent on[] {{0, 60, 127}};
        wrapper.processInstrument(left, right, 16, engine::makeHostPlayHead(false, 0, 48000, 120000), on);
        REQUIRE(left[0] == 1);
        { std::unique_ptr<juce::AudioProcessorEditor, engine::HostedEditorDeleter> editor(wrapper.instance()->createEditorAndMakeActive()); REQUIRE(editor != nullptr); }
        wrapper.processInstrument(left, right, 16, engine::makeHostPlayHead(false, 16, 48000, 120000), {});
        REQUIRE(left[0] == 1);
        wrapper.resetNotes();
        wrapper.processInstrument(left, right, 16, engine::makeHostPlayHead(false, 32, 48000, 120000), {});
        REQUIRE(left[0] == 0);
    }
    REQUIRE(destroyed == 1);
}
TEST_CASE("5H bounded instrument timeline rejects expansion before audio publication")
{
    Fixture f; auto* seq = f.doc.selectedPianoRollSequence();
    for (int i = 0; i < 33; ++i) seq->addNote(i, 1, 60, 127);
    for (int i = 0; i < 2048; ++i) f.doc.addPianoRollClip(seq->id(), i * 100, 100);
    engine::PatternCompileInput input; input.mode = engine::PlaybackMode::Song; input.milliBpm = 120000;
    const auto compiled = engine::compileSnapshot(f.doc, {}, 48000, 1, {}, input, &f.host);
    REQUIRE_FALSE(compiled.ok); REQUIRE(compiled.error.find("65536") != std::string::npos);
}
TEST_CASE("5H hosted instruments and hosted effect inserts share one runtime safely")
{
    struct CombinedFactory : engine::HostedProcessorFactory
    {
        Factory instrument;
        engine::MockHostedProcessorFactory effect;
        bool isAvailable(const core::MixerFxPluginDescriptor& d) const override
        { return d.role == core::PluginRole::Instrument ? instrument.isAvailable(d) : effect.isAvailable(d); }
        std::unique_ptr<engine::HostedProcessor> create(const core::MixerFxPluginDescriptor& d,
            const std::vector<std::uint8_t>& state, double rate, int block, std::string& error) override
        { return d.role == core::PluginRole::Instrument ? instrument.create(d, state, rate, block, error) : effect.create(d, state, rate, block, error); }
    } factory;
    core::ProjectDocument doc; doc.selectedPianoRollSequence()->assignInstrument(descriptor());
    doc.selectedPianoRollSequence()->addNote(0, 10, 63, 127);
    auto gain = engine::makeMockPluginDescriptor(); factory.effect.setAvailable(gain, true);
    doc.addMixerFxSlot(doc.defaultMixerChannelId(), core::makeExternalPluginFxSlot(gain));
    engine::PluginRuntimeHost host; host.reconcile(doc, factory, 48000, 512);
    engine::PatternCompileInput input; input.mode = engine::PlaybackMode::PianoRoll; input.milliBpm = 120000;
    auto compiled = engine::compileSnapshot(doc, {}, 48000, 1, {}, input, &host); REQUIRE(compiled.ok);
    engine::MixerEngine mixer; engine::SamplerEngine sampler; float l[64] {}, r[64] {}; float* out[] {l, r};
    mixer.mix(compiled.snapshot, sampler, 0, 64, out, 2, true, &host); REQUIRE(l[0] == 1.0f);
    REQUIRE(factory.effect.lastCreated->processCallCount() == 1);
}
TEST_CASE("5H runtime activation and retirement survive more than one command ring")
{
    Factory factory; engine::PluginRuntimeHost host;
    std::vector<core::EntityId> ids;
    for (int i = 0; i < 300; ++i)
    {
        ids.push_back(core::makeEntityId());
        REQUIRE(host.activate(ids.back(), std::make_unique<Instrument>(factory.probe), false) >= 0);
    }
    host.applyPending(); host.replaceProject();
    REQUIRE(factory.probe.created == 300); REQUIRE(factory.probe.destroyed == 300);
}
TEST_CASE("5H stale snapshot cannot play a replacement instrument at a reused index")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(0, 10, 63, 127); auto old = f.compile();
    f.host.replaceProject(); auto current = f.compile(engine::PlaybackMode::PianoRoll, 2);
    REQUIRE(old.instruments[0].hostedIndex == current.instruments[0].hostedIndex);
    REQUIRE(old.instruments[0].runtimeToken != current.instruments[0].runtimeToken);
    REQUIRE(f.render(old, 0, 128)[0] == 0);
    REQUIRE(f.render(current, 0, 128)[0] == 0.5f);
}
TEST_CASE("5H instrument state survives actual project save load and reconstruction")
{
    Fixture f; f.compile(); f.factory.latest->gain = 0.25f;
    std::unordered_map<std::string, std::vector<std::uint8_t>> states; std::string error;
    REQUIRE(f.host.captureAll(engine::externalPluginSlotIds(f.doc), states, error));
    REQUIRE(f.doc.setMixerFxPluginState(f.id(), states.at(f.id().value)));
    const auto parent = juce::File::getSpecialLocation(juce::File::tempDirectory);
    const auto directory = parent.getChildFile("essek-5h-" + juce::Uuid().toString() + ".essekstudio");
    REQUIRE(directory.createDirectory().wasOk());
    REQUIRE(engine::saveProject(directory.getFullPathName().toStdString(), f.doc).ok);
    auto loaded = engine::loadProject(directory.getFullPathName().toStdString()); REQUIRE(loaded.ok);
    f.host.replaceProject(); f.doc = loaded.document; f.compile(); REQUIRE(f.factory.latest->gain == 0.25f);
    REQUIRE(directory.isAChildOf(parent)); REQUIRE(directory.deleteRecursively());
}
TEST_CASE("5H state capture suspension cannot lose a note off and hang a voice")
{
    Fixture f; f.doc.selectedPianoRollSequence()->addNote(0, 1, 63, 127); auto snapshot = f.compile();
    REQUIRE(f.render(snapshot, 0, 20)[0] == 0.5f);
    REQUIRE(f.host.suspendForCapture());
    REQUIRE(f.render(snapshot, 20, 20)[0] == 0); // off at sample 25 occurs while suspended
    f.host.resumeAfterCapture();
    REQUIRE(f.render(snapshot, 40, 20)[0] == 0);
}
