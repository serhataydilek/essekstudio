#include <essekstudio/engine/MidiRecording.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <limits>

using namespace essekstudio;
namespace {
engine::LiveMidiEvent on(int pitch = 60, int velocity = 100, int channel = 1)
{ return {engine::LiveMidiKind::NoteOn, static_cast<std::uint8_t>(channel), static_cast<std::uint8_t>(pitch), static_cast<std::uint8_t>(velocity)}; }
engine::LiveMidiEvent off(int pitch = 60, int channel = 1)
{ return {engine::LiveMidiKind::NoteOff, static_cast<std::uint8_t>(channel), static_cast<std::uint8_t>(pitch), 0}; }
struct Take
{
    core::ProjectDocument document;
    core::ProjectHistory history;
    engine::MidiRecording recorder;
    std::string error;
    void begin(std::int64_t start = 0, core::MusicalTick loop = 0, std::int64_t rate = 48000, std::int64_t bpm = 120000)
    {
        REQUIRE(recorder.arm(document, document.selectedPianoRollSequenceId()));
        REQUIRE(recorder.requestStart(rate, bpm, loop));
        recorder.processTransport(start, 0, true, 100.0);
        REQUIRE(recorder.state() == engine::RecordingState::Recording);
    }
    void finish(std::int64_t sample)
    {
        recorder.processTransport(sample, 0, false, 100.0);
        REQUIRE(recorder.state() == engine::RecordingState::TakeReady);
        REQUIRE(recorder.commit(document, history, error));
    }
    const std::vector<core::PianoRollNote>& notes() const { return document.selectedPianoRollSequence()->notes(); }
};
}
TEST_CASE("5I explicit transport armed pending and recording states")
{
    Take t; REQUIRE(t.recorder.state() == engine::RecordingState::Stopped);
    t.recorder.processTransport(0, 64, true, 100); REQUIRE(t.recorder.state() == engine::RecordingState::Playing);
    REQUIRE(t.recorder.arm(t.document, t.document.selectedPianoRollSequenceId()));
    REQUIRE(t.recorder.state() == engine::RecordingState::Armed);
    REQUIRE(t.recorder.requestStart(48000, 120000)); REQUIRE(t.recorder.state() == engine::RecordingState::Pending);
    t.recorder.processTransport(64, 64, true, 100); REQUIRE(t.recorder.state() == engine::RecordingState::Recording);
}
TEST_CASE("5I unarmed or invalid target cannot start recording")
{
    Take t; REQUIRE_FALSE(t.recorder.requestStart(48000, 120000));
    REQUIRE_FALSE(t.recorder.arm(t.document, core::makeEntityId()));
    REQUIRE_FALSE(t.recorder.captureAtSample(on(), 0)); REQUIRE(t.notes().empty());
}
TEST_CASE("5I recording begins only after transport play boundary")
{
    Take t; REQUIRE(t.recorder.arm(t.document, t.document.selectedPianoRollSequenceId()));
    REQUIRE(t.recorder.requestStart(48000, 120000));
    t.recorder.processTransport(0, 512, false, 100);
    REQUIRE(t.recorder.state() == engine::RecordingState::Pending); REQUIRE_FALSE(t.recorder.captureAtSample(on(), 0));
    t.recorder.processTransport(500, 0, true, 101); REQUIRE_FALSE(t.recorder.captureAtSample(on(), 499));
    REQUIRE(t.recorder.captureAtSample(on(), 500)); t.finish(750);
    REQUIRE(t.notes()[0].startTick == 20); REQUIRE(t.notes()[0].lengthTicks == 10);
}
TEST_CASE("5I single note preserves pitch velocity position and duration")
{
    Take t; t.begin(); REQUIRE(t.recorder.captureAtSample(on(72, 81), 175)); REQUIRE(t.recorder.captureAtSample(off(72), 550));
    REQUIRE(t.notes().empty()); t.finish(600); REQUIRE(t.notes().size() == 1);
    const auto& n = t.notes()[0]; REQUIRE(n.pitch == 72); REQUIRE(n.velocity == 81);
    REQUIRE(n.startTick == 7); REQUIRE(n.lengthTicks == 15); REQUIRE_FALSE(n.id.empty());
}
TEST_CASE("5I multiple sequential notes create canonical sequence notes")
{
    Take t; t.begin();
    for (int i = 0; i < 25; ++i) { REQUIRE(t.recorder.captureAtSample(on(40+i), i*100)); REQUIRE(t.recorder.captureAtSample(off(40+i), i*100+50)); }
    t.finish(2500); REQUIRE(t.notes().size() == 25); REQUIRE(t.history.undoCount() == 1);
}
TEST_CASE("5I simultaneous chords retain every pitch")
{
    Take t; t.begin(); for (int p : {60,64,67}) REQUIRE(t.recorder.captureAtSample(on(p), 25));
    for (int p : {60,64,67}) REQUIRE(t.recorder.captureAtSample(off(p), 250));
    t.finish(300); REQUIRE(t.notes().size() == 3);
    for (const auto& n : t.notes()) { REQUIRE(n.startTick == 1); REQUIRE(n.lengthTicks == 9); }
}
TEST_CASE("5I overlapping different pitches retain independent durations")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(60), 0); t.recorder.captureAtSample(on(64), 50);
    t.recorder.captureAtSample(off(60), 100); t.recorder.captureAtSample(off(64), 200); t.finish(250);
    REQUIRE(t.notes()[0].lengthTicks == 4); REQUIRE(t.notes()[1].startTick == 2); REQUIRE(t.notes()[1].lengthTicks == 6);
}
TEST_CASE("5I repeated same pitch note ons pair FIFO without overwriting")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(60,30), 0); t.recorder.captureAtSample(on(60,90), 25);
    t.recorder.captureAtSample(off(), 100); t.recorder.captureAtSample(off(), 200); t.finish(250);
    REQUIRE(t.notes().size() == 2); REQUIRE(t.notes()[0].velocity == 30); REQUIRE(t.notes()[0].lengthTicks == 4);
    REQUIRE(t.notes()[1].velocity == 90); REQUIRE(t.notes()[1].startTick == 1); REQUIRE(t.notes()[1].lengthTicks == 7);
}
TEST_CASE("5I pairing isolates MIDI channels for the same pitch")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(60,30,1), 0); t.recorder.captureAtSample(on(60,90,2), 25);
    t.recorder.captureAtSample(off(60,2), 100); t.recorder.captureAtSample(off(60,1), 200); t.finish(250);
    REQUIRE(t.notes()[0].lengthTicks == 8); REQUIRE(t.notes()[1].lengthTicks == 3);
}
TEST_CASE("5I note on velocity zero closes the matching note")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(), 0); t.recorder.captureAtSample(on(60,0), 100); t.finish(250);
    REQUIRE(t.notes().size() == 1); REQUIRE(t.notes()[0].lengthTicks == 4);
}
TEST_CASE("5I JUCE zero velocity classification feeds canonical recording")
{
    Take t; t.begin(); engine::LiveMidiEvent event;
    REQUIRE(engine::tryMakeLiveMidiEvent(juce::MidiMessage::noteOn(1,60,static_cast<juce::uint8>(0)), event));
    REQUIRE(event.kind == engine::LiveMidiKind::NoteOff);
    t.recorder.captureAtSample(on(), 0); t.recorder.captureAtSample(event,100); t.finish(200); REQUIRE(t.notes()[0].lengthTicks == 4);
}
TEST_CASE("5I unmatched and duplicate note offs do not create phantom notes")
{
    Take t; t.begin(); t.recorder.captureAtSample(off(),0); t.recorder.captureAtSample(on(),25);
    t.recorder.captureAtSample(off(),100); t.recorder.captureAtSample(off(),150); t.finish(200);
    REQUIRE(t.notes().size() == 1); REQUIRE(t.notes()[0].lengthTicks == 3);
}
TEST_CASE("5I malformed input cannot corrupt a take")
{
    Take t; t.begin(); REQUIRE_FALSE(t.recorder.captureAtSample(on(255),0)); REQUIRE_FALSE(t.recorder.captureAtSample(on(60,255),0));
    REQUIRE_FALSE(t.recorder.captureAtSample(on(60,100,0),0)); REQUIRE_FALSE(t.recorder.captureAtSample(on(),-1));
    auto event = on(); event.kind = static_cast<engine::LiveMidiKind>(99); REQUIRE_FALSE(t.recorder.captureAtSample(event,0));
    t.finish(100); REQUIRE(t.notes().empty()); REQUIRE(t.history.undoCount() == 0);
}
TEST_CASE("5I stop finalizes every held repeated note at the stop position")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),25); t.recorder.captureAtSample(on(),50); t.finish(200);
    REQUIRE(t.notes().size() == 2); REQUIRE(t.notes()[0].lengthTicks == 7); REQUIRE(t.notes()[1].lengthTicks == 6);
    REQUIRE_FALSE(t.recorder.busy()); REQUIRE(t.recorder.isArmed());
}
TEST_CASE("5I disarming finalizes held notes and clears arm state")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),0); t.recorder.disarm();
    t.recorder.processTransport(100,64,true,100.0); REQUIRE(t.recorder.state() == engine::RecordingState::TakeReady);
    REQUIRE(t.recorder.commit(t.document,t.history,t.error)); REQUIRE(t.notes()[0].lengthTicks == 4);
    REQUIRE_FALSE(t.recorder.isArmed()); REQUIRE(t.recorder.state() == engine::RecordingState::Playing);
}
TEST_CASE("5I disarm before first audio block cancels the pending empty take")
{
    Take t; t.recorder.arm(t.document,t.document.selectedPianoRollSequenceId()); t.recorder.requestStart(48000,120000);
    t.recorder.disarm(); t.recorder.processTransport(0,64,true,100); REQUIRE_FALSE(t.recorder.busy()); REQUIRE(t.notes().empty());
}
TEST_CASE("5I explicit record disable ends take while transport continues")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),0); t.recorder.requestFinish();
    t.recorder.processTransport(125,64,true,100); REQUIRE(t.recorder.commit(t.document,t.history,t.error));
    REQUIRE(t.notes()[0].lengthTicks == 5); REQUIRE_FALSE(t.recorder.captureAtSample(on(),200));
}
TEST_CASE("5I nonzero transport position is retained rather than rebased to record click")
{
    Take t; t.begin(24000); t.recorder.captureAtSample(on(),24025); t.recorder.captureAtSample(off(),24250); t.finish(25000);
    REQUIRE(t.notes()[0].startTick == 961); REQUIRE(t.notes()[0].lengthTicks == 9);
}
TEST_CASE("5I sample to musical conversion respects tempo rate and half-up rounding")
{
    core::MusicalTick tick = 0;
    REQUIRE(core::musicalTickForSample(12000,48000,120000,tick)); REQUIRE(tick == 480);
    REQUIRE(core::musicalTickForSample(12000,48000,60000,tick)); REQUIRE(tick == 240);
    REQUIRE(core::musicalTickForSample(24000,96000,120000,tick)); REQUIRE(tick == 480);
    REQUIRE(core::musicalTickForSample(12,48000,120000,tick)); REQUIRE(tick == 0);
    REQUIRE(core::musicalTickForSample(13,48000,120000,tick)); REQUIRE(tick == 1);
    REQUIRE_FALSE(core::musicalTickForSample(std::numeric_limits<std::int64_t>::max(),48000,120000,tick));
}
TEST_CASE("5I timestamps preserve non-block-aligned timing across block sizes")
{
    auto record = [](int block)
    {
        Take t; t.begin(); t.recorder.captureAtSample(on(62,77),137); t.recorder.captureAtSample(off(62),719);
        for(int sample=0; sample<1024; sample+=block) t.recorder.processTransport(sample,std::min(block,1024-sample),true,100+sample/48000.0);
        t.finish(1024); return t.notes();
    };
    const auto a=record(64), b=record(512); REQUIRE(a[0].startTick == 5); REQUIRE(a[0].lengthTicks == 24);
    REQUIRE(a[0].startTick == b[0].startTick); REQUIRE(a[0].lengthTicks == b[0].lengthTicks);
}
TEST_CASE("5I exact block-boundary input is captured once")
{
    Take t; t.begin(); t.recorder.processTransport(0,128,true,100);
    t.recorder.captureAtSample(on(),128); t.recorder.processTransport(128,128,true,100);
    t.recorder.captureAtSample(off(),256); t.finish(256); REQUIRE(t.notes().size() == 1); REQUIRE(t.notes()[0].lengthTicks == 5);
}
TEST_CASE("5I timestamped input uses a fixed transport correlation without wall clock reads")
{
    Take t; t.begin(24000); REQUIRE(t.recorder.captureAtTime(on(),100.01)); REQUIRE(t.recorder.captureAtTime(off(),100.02));
    REQUIRE_FALSE(t.recorder.captureAtTime(on(),99)); REQUIRE_FALSE(t.recorder.captureAtTime(on(),std::numeric_limits<double>::quiet_NaN()));
    t.finish(26000); REQUIRE(t.notes()[0].startTick == 979); REQUIRE(t.notes()[0].lengthTicks == 19);
}
TEST_CASE("5I short same-sample notes receive a positive canonical duration")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),10); t.recorder.captureAtSample(off(),10); t.finish(20);
    REQUIRE(t.notes()[0].lengthTicks == 1);
}
TEST_CASE("5I loop crossing splits held notes at cycle boundaries")
{
    Take t; t.begin(0,960); t.recorder.captureAtSample(on(),950*25); t.recorder.captureAtSample(off(),970*25); t.finish(1000*25);
    REQUIRE(t.notes().size()==2); REQUIRE(t.notes()[0].startTick==0); REQUIRE(t.notes()[0].lengthTicks==10);
    REQUIRE(t.notes()[1].startTick==950); REQUIRE(t.notes()[1].lengthTicks==10);
}
TEST_CASE("5I repeated loop passes append independent notes without overwrite or deduplication")
{
    Take t; t.begin(0,960);
    for(int cycle=0;cycle<3;++cycle) { t.recorder.captureAtSample(on(),(cycle*960+10)*25); t.recorder.captureAtSample(off(),(cycle*960+20)*25); }
    t.finish(3000*25); REQUIRE(t.notes().size()==3);
    for(const auto& n:t.notes()) { REQUIRE(n.startTick==10); REQUIRE(n.lengthTicks==10); }
    REQUIRE(t.notes()[0].id != t.notes()[1].id);
}
TEST_CASE("5I exact loop edge creates no zero length fragments")
{
    Take t; t.begin(0,960); t.recorder.captureAtSample(on(),950*25); t.recorder.captureAtSample(off(),960*25); t.finish(970*25);
    REQUIRE(t.notes().size()==1); REQUIRE(t.notes()[0].lengthTicks==10);
}
TEST_CASE("5I transport return finalizes at pre-seek absolute end")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),0); t.recorder.processTransport(0,512,true,100);
    t.recorder.processTransport(0,512,true,101); REQUIRE(t.recorder.commit(t.document,t.history,t.error));
    REQUIRE(t.notes()[0].lengthTicks==20);
}
TEST_CASE("5I arming a new destination during capture is rejected")
{
    Take t; const auto target=t.document.selectedPianoRollSequenceId(); const auto other=t.document.createPianoRollSequence();
    t.document.selectPianoRollSequence(target); t.begin(); REQUIRE_FALSE(t.recorder.arm(t.document,other));
    t.recorder.captureAtSample(on(),0); t.finish(100); REQUIRE(t.document.findPianoRollSequence(other)->notes().empty());
}
TEST_CASE("5I selected destination identity remains explicit through control selection changes")
{
    Take t; const auto target=t.document.selectedPianoRollSequenceId(); t.begin();
    const auto other=t.document.createPianoRollSequence(); t.recorder.captureAtSample(on(),0); t.finish(100);
    REQUIRE(t.document.findPianoRollSequence(target)->notes().size()==1); REQUIRE(t.document.findPianoRollSequence(other)->notes().empty());
}
TEST_CASE("5I completed take is exactly one undo and redo restores note identities")
{
    Take t; auto existing=t.document.selectedPianoRollSequence()->addNote(100,10,30,40); t.begin();
    for(int i=0;i<25;++i) { t.recorder.captureAtSample(on(40+i),i*100); t.recorder.captureAtSample(off(40+i),i*100+50); }
    t.finish(2600); auto saved=engine::serializeProjectJson(t.document); REQUIRE(t.history.undoCount()==1);
    REQUIRE(t.history.undo(t.document)); REQUIRE(t.notes().size()==1); REQUIRE(t.notes()[0].id==existing);
    REQUIRE(t.history.redo(t.document)); REQUIRE(engine::serializeProjectJson(t.document)==saved);
}
TEST_CASE("5I incomplete take never mutates project or history")
{
    Take t; const auto before=engine::serializeProjectJson(t.document); t.begin(); t.recorder.captureAtSample(on(),25);
    REQUIRE(engine::serializeProjectJson(t.document)==before); REQUIRE(t.history.undoCount()==0);
}
TEST_CASE("5I empty take makes no undo entry")
{
    Take t; t.begin(); t.finish(100); REQUIRE(t.history.undoCount()==0); REQUIRE_FALSE(t.history.isDirty());
}
TEST_CASE("5I quantize off retains captured positions outside the editor grid")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),175); t.recorder.captureAtSample(off(),550); t.finish(600);
    REQUIRE(t.notes()[0].startTick==7); REQUIRE(t.notes()[0].lengthTicks==15);
    REQUIRE(t.notes()[0].startTick != core::snapMusicalTick(t.notes()[0].startTick,core::ticksPerSixteenth));
}
TEST_CASE("5I event buffer overflow discards entire take without partial commit")
{
    Take t; const auto before=engine::serializeProjectJson(t.document); t.begin();
    for(std::uint32_t i=0;i<engine::recordingEventCapacity;++i) REQUIRE(t.recorder.captureAtSample((i%2)==0?on():off(),i));
    REQUIRE_FALSE(t.recorder.captureAtSample(on(),engine::recordingEventCapacity)); REQUIRE(t.recorder.overflowed());
    t.recorder.processTransport(20000,64,true,100); REQUIRE(t.recorder.state()==engine::RecordingState::TakeReady);
    REQUIRE_FALSE(t.recorder.commit(t.document,t.history,t.error)); REQUIRE(t.error.find("overflow")!=std::string::npos);
    REQUIRE(engine::serializeProjectJson(t.document)==before); REQUIRE(t.history.undoCount()==0);
}
TEST_CASE("5I project replacement clears inactive recording ownership")
{
    Take t; t.recorder.arm(t.document,t.document.selectedPianoRollSequenceId()); t.recorder.cancelForProject();
    REQUIRE_FALSE(t.recorder.isArmed()); REQUIRE(t.recorder.target().empty()); REQUIRE_FALSE(t.recorder.busy());
}
TEST_CASE("5I active take is discarded by explicit project replacement")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),0); t.recorder.cancelForProject();
    t.document=core::ProjectDocument{}; t.recorder.processTransport(100,64,true,100);
    REQUIRE_FALSE(t.recorder.captureAtSample(off(),100)); REQUIRE_FALSE(t.recorder.commit(t.document,t.history,t.error)); REQUIRE(t.notes().empty());
}
TEST_CASE("5I wrong project cannot receive an already finalized take")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),0); t.recorder.processTransport(100,0,false,100);
    core::ProjectDocument other; REQUIRE_FALSE(t.recorder.commit(other,t.history,t.error)); REQUIRE(other.selectedPianoRollSequence()->notes().empty());
}
TEST_CASE("5I deleted destination rejects the whole completed take")
{
    Take t; auto id=t.document.selectedPianoRollSequenceId(); t.document.createPianoRollSequence(); t.document.selectPianoRollSequence(id);
    t.begin(); t.recorder.captureAtSample(on(),0); t.recorder.processTransport(100,0,false,100); REQUIRE(t.document.removePianoRollSequence(id));
    REQUIRE_FALSE(t.recorder.commit(t.document,t.history,t.error)); REQUIRE(t.history.undoCount()==0);
}
TEST_CASE("5I active history gesture cannot absorb a recording take")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),0); t.recorder.processTransport(100,0,false,100);
    t.history.beginGesture(t.document,"Edit"); REQUIRE_FALSE(t.recorder.commit(t.document,t.history,t.error)); REQUIRE(t.recorder.busy());
    t.history.cancelGesture(t.document); REQUIRE(t.recorder.commit(t.document,t.history,t.error)); REQUIRE(t.history.undoCount()==1);
}
TEST_CASE("5I save reopen retains recorded notes and schema 10 without recording configuration")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(72,81),175); t.recorder.captureAtSample(off(72),550); t.finish(600);
    const auto parent=juce::File::getSpecialLocation(juce::File::tempDirectory);
    const auto directory=parent.getChildFile("essek-5i-"+juce::Uuid().toString()+".essekstudio"); REQUIRE(directory.createDirectory().wasOk());
    REQUIRE(engine::saveProject(directory.getFullPathName().toStdString(),t.document).ok);
    auto loaded=engine::loadProject(directory.getFullPathName().toStdString()); REQUIRE(loaded.ok);
    REQUIRE(engine::serializeProjectJson(loaded.document)==engine::serializeProjectJson(t.document));
    REQUIRE(engine::serializeProjectJson(t.document).find("\"schemaVersion\": 10")!=std::string::npos);
    REQUIRE(engine::serializeProjectJson(t.document).find("recording")==std::string::npos);
    REQUIRE(directory.isAChildOf(parent)); REQUIRE(directory.deleteRecursively());
}
TEST_CASE("5I single injected input stream monitors once and captures once")
{
    Take t; t.begin(); engine::LiveMidiQueue monitor; engine::LiveMidiInputController input(monitor,&t.recorder);
    REQUIRE(input.injectNoteAtSample(on(),25)); REQUIRE(monitor.size()==1);
    engine::LiveMidiEvent received; REQUIRE(monitor.pop(received)); REQUIRE(received.pitch==60); REQUIRE_FALSE(monitor.pop(received));
    REQUIRE(input.injectNoteAtSample(off(),100)); REQUIRE(monitor.size()==1); t.finish(150); REQUIRE(t.notes().size()==1);
}
TEST_CASE("5I injected monitoring stays available when recording is not armed")
{
    Take t; engine::LiveMidiQueue monitor; engine::LiveMidiInputController input(monitor,&t.recorder);
    REQUIRE(input.injectNoteAtSample(on(),25)); REQUIRE(monitor.size()==1); REQUIRE(t.notes().empty()); REQUIRE_FALSE(t.recorder.busy());
}
TEST_CASE("5I input panic finalizes the take and requests existing monitoring reset")
{
    Take t; t.begin(); engine::LiveMidiQueue monitor; engine::LiveMidiInputController input(monitor,&t.recorder);
    REQUIRE(input.injectNoteAtSample(on(),0)); input.requestPanic(); REQUIRE(monitor.consumePanic()); REQUIRE_FALSE(monitor.consumePanic());
    t.recorder.processTransport(100,64,true,100); REQUIRE(t.recorder.commit(t.document,t.history,t.error)); REQUIRE(t.notes()[0].lengthTicks==4);
}
TEST_CASE("5I monitoring queue overflow aborts recording without a second note stream")
{
    Take t; t.begin(); engine::LiveMidiQueue monitor; engine::LiveMidiInputController input(monitor,&t.recorder);
    for(std::uint32_t i=0;i<engine::liveMidiQueueCapacity;++i) REQUIRE(input.injectNoteAtSample(on(),i));
    REQUIRE_FALSE(input.injectNoteAtSample(on(),2000)); REQUIRE(monitor.panicPending());
    t.recorder.processTransport(3000,64,true,100); REQUIRE_FALSE(t.recorder.commit(t.document,t.history,t.error)); REQUIRE(t.notes().empty());
}
TEST_CASE("5I capture after stop is rejected and future timestamp does not extend stop")
{
    Take t; t.begin(); t.recorder.captureAtSample(on(),0); t.recorder.captureAtSample(off(),1000);
    t.recorder.processTransport(100,0,false,100); REQUIRE_FALSE(t.recorder.captureAtSample(on(),125));
    REQUIRE(t.recorder.commit(t.document,t.history,t.error)); REQUIRE(t.notes()[0].lengthTicks==4);
}
TEST_CASE("5I invalid timing configuration never opens capture")
{
    Take t; t.recorder.arm(t.document,t.document.selectedPianoRollSequenceId());
    REQUIRE_FALSE(t.recorder.requestStart(0,120000)); REQUIRE_FALSE(t.recorder.requestStart(48000,0)); REQUIRE_FALSE(t.recorder.requestStart(48000,120000,-1));
}

TEST_CASE("5I timestamp arithmetic rejects sample overflow")
{
    Take t; t.begin(std::numeric_limits<std::int64_t>::max()-10);
    REQUIRE_FALSE(t.recorder.captureAtTime(on(),100.001));
}

namespace {
struct RecordedInstrument : engine::HostedProcessor
{
    int noteOns=0; bool held=false;
    void prepare(double,int) override { held=false; }
    void releaseResources() override { held=false; }
    void resetNotes() noexcept override { held=false; }
    void processStereo(float*,float*,int,const engine::HostPlayHeadState&) noexcept override {}
    void processInstrument(float* left,float* right,int frames,const engine::HostPlayHeadState& head,
        std::span<const engine::HostedNoteEvent> scheduled,std::span<const engine::HostedNoteEvent> live) noexcept override
    {
        std::size_t a=0,b=0;
        for(int i=0;i<frames;++i)
        {
            auto consume=[&](auto events,auto& cursor) {
                while(cursor<events.size() && events[cursor].sample==head.samplePosition+i)
                { held=events[cursor++].velocity>0; if(held) ++noteOns; }
            };
            consume(scheduled,a); consume(live,b); left[i]=right[i]=held?0.25f:0.0f;
        }
    }
    bool getState(std::vector<std::uint8_t>& out) override { out.clear(); return true; }
    bool setState(const std::vector<std::uint8_t>&) override { return true; }
    int latencySamples() const noexcept override { return 0; }
};
struct RecordedFactory : engine::HostedProcessorFactory
{
    RecordedInstrument* latest=nullptr;
    bool isAvailable(const core::MixerFxPluginDescriptor& d) const override { return d.role==core::PluginRole::Instrument; }
    std::unique_ptr<engine::HostedProcessor> create(const core::MixerFxPluginDescriptor&,
        const std::vector<std::uint8_t>&,double,int,std::string&) override
    { auto p=std::make_unique<RecordedInstrument>(); latest=p.get(); return p; }
};
}
TEST_CASE("5I recorded instrument take monitors once then plays and renders offline")
{
    Take t; auto descriptor=engine::makeMockPluginDescriptor("recorded-instrument"); descriptor.role=core::PluginRole::Instrument;
    REQUIRE(t.document.selectedPianoRollSequence()->assignInstrument(descriptor));
    RecordedFactory factory; engine::PluginRuntimeHost host; engine::MixerEngine mixer; engine::SamplerEngine sampler;
    host.reconcile(t.document,factory,48000,512); host.applyPending();
    auto compile=[&](std::uint64_t generation) {
        engine::PatternCompileInput input; input.mode=engine::PlaybackMode::PianoRoll; input.milliBpm=120000;
        input.pianoRoll=t.document.selectedPianoRollSequence();
        auto result=engine::compileSnapshot(t.document,{},48000,generation,{},input,&host); REQUIRE(result.ok); return std::move(result.snapshot);
    };
    auto render=[&](const auto& snapshot,int start,int frames) {
        std::vector<float> left(frames),right(frames); float* output[]{left.data(),right.data()};
        mixer.mix(snapshot,sampler,start,frames,output,2,true,&host); return left;
    };
    auto before=compile(1); t.begin(); engine::LiveMidiInputController input(sampler.liveMidiQueue(),&t.recorder);
    REQUIRE(input.injectNoteAtSample(on(),0)); REQUIRE(render(before,0,64)[0]==Catch::Approx(0.25f));
    REQUIRE(factory.latest->noteOns==1); REQUIRE(t.notes().empty());
    REQUIRE(input.injectNoteAtSample(off(),100)); REQUIRE(render(before,64,64)[0]==0.0f);
    t.finish(128); REQUIRE(t.notes().size()==1); REQUIRE(t.notes()[0].lengthTicks==4);
    auto after=compile(2); render(after,128,64); REQUIRE(factory.latest->noteOns==1);
    REQUIRE(render(after,0,128)[0]==Catch::Approx(0.25f)); REQUIRE(factory.latest->noteOns==2);
    engine::OfflineRenderConfig config; config.mode=engine::PlaybackMode::PianoRoll;
    config.pianoRoll=*t.document.selectedPianoRollSequence(); config.milliBpm=120000;
    config.endTicks=core::samplesToTicks(1000,48000.0);
    engine::OfflineRenderBuffers buffers; RecordedFactory offlineFactory;
    auto result=engine::renderProjectOffline(t.document,{},config,buffers,nullptr,{},&offlineFactory);
    INFO(result.error); REQUIRE(result.ok); REQUIRE(buffers.left.size()==1000);
    for(int i=0;i<1000;++i) REQUIRE(buffers.left[i]==Catch::Approx(i<100?0.25f:0.0f));
}
