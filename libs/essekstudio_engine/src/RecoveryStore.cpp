#include <essekstudio/engine/ProjectAssets.h>
#include <essekstudio/engine/RecoveryStore.h>

#include <algorithm>

namespace essekstudio::engine {
namespace {

constexpr const char* infoFileName = "info.json";

[[nodiscard]] juce::String lockName(const juce::String& sessionId)
{
    return "essekstudio-session-" + sessionId;
}

[[nodiscard]] bool lockIsHeld(const juce::String& sessionId)
{
    juce::InterProcessLock lock(lockName(sessionId));
    if (!lock.enter(0))
        return true;
    lock.exit();
    return false;
}

} // namespace

RecoveryStore::RecoveryStore(juce::File rootFolder, SessionRunning isRunning)
    : root(std::move(rootFolder)),
      session(juce::Uuid().toString()),
      running(isRunning ? std::move(isRunning) : SessionRunning(lockIsHeld)),
      sessionLock(std::make_unique<juce::InterProcessLock>(lockName(session)))
{
    sessionLock->enter(0);
    worker = std::thread([this] { run(); });
}

RecoveryStore::~RecoveryStore()
{
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        stopping = true;
    }
    wake.notify_one();
    worker.join();
    sessionLock->exit();
}

juce::File RecoveryStore::defaultFolder()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("essekstudio")
        .getChildFile("recovery");
}

bool RecoveryStore::write(const core::ProjectDocument& document,
                          const std::string& projectDirectory,
                          std::string& error)
{
    if (!folder().createDirectory().wasOk())
    {
        error = "could not create the recovery folder";
        return false;
    }

    auto* info = new juce::DynamicObject();
    info->setProperty("projectDirectory", juce::String::fromUTF8(projectDirectory.c_str()));
    info->setProperty("savedAt", juce::String(juce::Time::currentTimeMillis()));
    const auto infoText = juce::JSON::toString(juce::var(info)).toStdString();

    return writeFileAtomically(folder().getChildFile(infoFileName), infoText, error)
        && writeFileAtomically(folder().getChildFile(core::projectFileName),
                               serializeProjectJson(withAbsoluteAssetPaths(document, projectDirectory)),
                               error);
}

void RecoveryStore::writeInBackground(core::ProjectDocument document, std::string projectDirectory)
{
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        queued = Job {std::move(document), std::move(projectDirectory)};
    }
    wake.notify_one();
}

void RecoveryStore::run()
{
    for (;;)
    {
        std::optional<Job> job;
        std::uint64_t clearsBefore = 0;
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            wake.wait(lock, [this] { return stopping || queued.has_value(); });
            if (!queued.has_value())
                return;
            job.swap(queued);
            clearsBefore = clears;
        }

        std::lock_guard<std::mutex> files(fileMutex);
        {
            // clear() may have run between taking the job and locking the files.
            std::lock_guard<std::mutex> lock(queueMutex);
            if (clears != clearsBefore)
                continue;
        }
        std::string error;
        if (!write(job->document, job->projectDirectory, error))
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            lastError = error;
        }
    }
}

void RecoveryStore::clear()
{
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        queued.reset();
        ++clears;
    }
    std::lock_guard<std::mutex> files(fileMutex);
    folder().deleteRecursively();
}

std::string RecoveryStore::takeError()
{
    std::lock_guard<std::mutex> lock(queueMutex);
    return std::exchange(lastError, {});
}

std::vector<RecoveryStore::Entry> RecoveryStore::findAbandoned() const
{
    std::vector<Entry> entries;
    for (const auto& candidate : root.findChildFiles(juce::File::findDirectories, false))
    {
        const auto id = candidate.getFileName();
        const auto project = candidate.getChildFile(core::projectFileName);
        if (id == session || !project.existsAsFile() || running(id))
            continue;

        const auto info = juce::JSON::parse(candidate.getChildFile(infoFileName).loadFileAsString());
        Entry entry;
        entry.sessionId = id;
        entry.projectDirectory = info.getProperty("projectDirectory", {}).toString().toStdString();
        const auto savedAt = info.getProperty("savedAt", {}).toString().getLargeIntValue();
        entry.savedAt = savedAt > 0 ? juce::Time(savedAt) : project.getLastModificationTime();
        entries.push_back(std::move(entry));
    }
    std::sort(entries.begin(), entries.end(),
              [](const Entry& left, const Entry& right) { return left.savedAt > right.savedAt; });
    return entries;
}

ProjectIoResult RecoveryStore::load(const Entry& entry) const
{
    return loadProjectFile(root.getChildFile(entry.sessionId).getChildFile(core::projectFileName),
                           entry.projectDirectory);
}

bool RecoveryStore::remove(const Entry& entry) const
{
    if (entry.sessionId.isEmpty() || entry.sessionId == session)
        return false;
    return root.getChildFile(entry.sessionId).deleteRecursively();
}

}
