# Plug-in hosting

Only VST3 is in scope. Phase 6 will discover standard Windows VST3 locations and user directories through `essekstudio_scanner`, a helper process that returns metadata or a failure record. It will cache canonical path, modification data, identity, I/O capabilities, and scan status; failures are blacklisted until explicitly retried.

The main process will create approved plug-in instances, negotiate buses, host native editors, expose bypass/parameters, persist state, and show missing-plug-in placeholders. Device format changes reprepare instances and re-query latency.

Crash isolation during normal playback and universal third-party compatibility are deferred. The plug-in module boundary must remain replaceable by a future process bridge.
