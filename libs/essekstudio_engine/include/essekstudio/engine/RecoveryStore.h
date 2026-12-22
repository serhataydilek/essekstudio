#pragma once

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/engine/ProjectIo.h>

#include <juce_core/juce_core.h>

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace essekstudio::engine {

// Keeps a recovery copy of the open project, apart from the user's own files.
// Each running window owns one session folder and holds a lock that the system releases if the
// window crashes. A folder whose lock is free therefore holds work that was never saved.
class RecoveryStore final
{
public:
    struct Entry
    {
        juce::String sessionId;
        std::string projectDirectory; // empty if the project was never saved
        juce::Time savedAt;
    };

    using SessionRunning = std::function<bool(const juce::String& sessionId)>;

    explicit RecoveryStore(juce::File rootFolder, SessionRunning isRunning = {});
    ~RecoveryStore(); // Finishes a queued write. Does not delete the recovery copy.

    RecoveryStore(const RecoveryStore&) = delete;
    RecoveryStore& operator=(const RecoveryStore&) = delete;

    [[nodiscard]] static juce::File defaultFolder();
    [[nodiscard]] const juce::String& sessionId() const noexcept { return session; }

    bool write(const core::ProjectDocument& document, const std::string& projectDirectory, std::string& error);
    // Queues a write. Only the newest queued state is kept.
    void writeInBackground(core::ProjectDocument document, std::string projectDirectory);
    // Removes this session's copy and any write still queued. Call once the work is safe.
    void clear();
    // The last background error, if any. Reading it resets it.
    [[nodiscard]] std::string takeError();

    [[nodiscard]] std::vector<Entry> findAbandoned() const; // newest first
    [[nodiscard]] ProjectIoResult load(const Entry& entry) const;
    bool remove(const Entry& entry) const;

private:
    struct Job
    {
        core::ProjectDocument document;
        std::string projectDirectory;
    };

    void run();
    [[nodiscard]] juce::File folder() const { return root.getChildFile(session); }

    juce::File root;
    juce::String session;
    SessionRunning running;
    std::unique_ptr<juce::InterProcessLock> sessionLock;

    std::mutex fileMutex;  // held while this session's files change
    std::mutex queueMutex; // guards everything below
    std::condition_variable wake;
    std::optional<Job> queued;
    std::string lastError;
    std::uint64_t clears {0};
    bool stopping {false};
    std::thread worker;
};

}
