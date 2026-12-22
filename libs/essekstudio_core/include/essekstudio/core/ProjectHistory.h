#pragma once

#include <essekstudio/core/ProjectDocument.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <utility>

namespace essekstudio::core {

inline constexpr std::size_t maxUndoTransactions = 256;

[[nodiscard]] bool projectContentsEqual(const ProjectContents& left, const ProjectContents& right);

// Session-only bounded linear history of ProjectContents snapshots.
// Entries never hold prepared PCM, EngineSnapshot, mixer scratch, or UI state.
class ProjectHistory
{
public:
    template <typename Fn>
    bool perform(ProjectDocument& document, std::string name, Fn&& mutation);

    void beginGesture(ProjectDocument& document, std::string name);
    bool commitGesture(ProjectDocument& document);
    void cancelGesture(ProjectDocument& document);
    [[nodiscard]] bool gestureActive() const noexcept { return gestureActiveFlag; }

    bool undo(ProjectDocument& document);
    bool redo(ProjectDocument& document);
    void clear();
    void markSaved();
    void markUnsaved();

    // Takes over the sample locations of the current document in every stored state, so undo never
    // brings back a path that saving has since replaced. Samples that exist only in undone states
    // are not in the document; their paths go through formerPath, if given.
    void adoptAssetPaths(const ProjectDocument& document,
                         const std::function<std::string(const std::string&)>& formerPath = {});

    // Identifies the current state. It changes with every edit, undo and redo.
    [[nodiscard]] std::uint64_t changeToken() const noexcept { return currentToken; }
    [[nodiscard]] bool canUndo() const noexcept { return !undoStack.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !redoStack.empty(); }
    [[nodiscard]] bool isDirty() const noexcept;
    [[nodiscard]] std::size_t undoCount() const noexcept { return undoStack.size(); }
    [[nodiscard]] std::size_t redoCount() const noexcept { return redoStack.size(); }
    [[nodiscard]] std::string undoLabel() const;
    [[nodiscard]] std::string redoLabel() const;

private:
    struct Transaction
    {
        std::uint64_t id {0};
        std::string name;
        ProjectContents before;
        ProjectContents after;
    };

    void record(std::string name, ProjectContents before, ProjectContents after);
    bool restore(ProjectDocument& document, const ProjectContents& contents);
    void discardOldestIfNeeded();

    std::deque<Transaction> undoStack;
    std::deque<Transaction> redoStack;
    std::uint64_t nextId {1};
    std::uint64_t savedToken {0};
    std::uint64_t currentToken {0};
    bool gestureActiveFlag {false};
    std::string gestureName;
    ProjectContents gestureBefore;
};

template <typename Fn>
bool ProjectHistory::perform(ProjectDocument& document, std::string name, Fn&& mutation)
{
    if (gestureActiveFlag)
        return static_cast<bool>(mutation());

    auto before = document.contents();
    if (!static_cast<bool>(mutation()))
    {
        restore(document, before);
        return false;
    }

    record(std::move(name), std::move(before), document.contents());
    return true;
}

} // namespace essekstudio::core
