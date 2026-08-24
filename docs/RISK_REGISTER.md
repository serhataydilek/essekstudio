# Risk register

| Risk | Trigger | Mitigation | Owner |
| --- | --- | --- | --- |
| Callback blocks or allocates | drop-outs/xruns | prepared buffers, queues, review checklist | Project maintainer |
| Plug-in scan crashes | scanner termination | helper process, timeout, blacklist | Project maintainer |
| Plug-in playback crash | host process failure | replaceable host boundary; defer isolation | Project maintainer |
| Graph edits glitch | audible interruption | worker compile and atomic snapshot swap | Project maintainer |
| Media underruns | missing blocks | prepared short WAV clips first; defer streaming | Project maintainer |
| Device loss | open/start error | explicit recovery states and UI error | Project maintainer |
| Latency misalignment | phase cancellation | report first; add compensation later | Project maintainer |
| Save corruption | load failure | temp write, atomic replace, autosaves | Project maintainer |
| Scope expansion | untested parallel work | phase gates and vertical slices | Project maintainer |
| Plug-in incompatibility | failures with third-party VST3 | approved validation matrix | Project maintainer |

Disk streaming, full plug-in sandboxing, plug-in delay compensation, surround, packaged projects, non-Windows platforms, and AI features are deferred risks rather than Phase 0 commitments.
