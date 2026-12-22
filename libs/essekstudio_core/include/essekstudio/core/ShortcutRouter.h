#pragma once

namespace essekstudio::core {

enum class ShortcutPhysicalKey
{
    Unknown,
    LetterZ,
    LetterY,
    LetterS,
    LetterN,
    LetterO,
    Space,
    Delete,
    Backspace,
    Escape
};

struct ShortcutModifiers
{
    bool control {false};
    bool shift {false};
    bool alt {false};
};

enum class ShortcutAction
{
    None,
    Undo,
    Redo,
    Save,
    SaveAs,
    New,
    Open,
    ToggleTransport,
    Delete,
    Cancel
};

enum class EditorSurface
{
    None,
    PianoRoll,
    Arrangement,
    Mixer,
    ChannelRack,
    Browser
};

enum class MusicalDeleteAction
{
    None,
    DeleteSelectedNote,
    DeleteSelectedPlaylistClip
};

[[nodiscard]] ShortcutAction resolveShortcut(ShortcutPhysicalKey key,
                                             ShortcutModifiers modifiers,
                                             bool textInputActive) noexcept;

[[nodiscard]] MusicalDeleteAction resolveMusicalDelete(bool textInputActive,
                                                        EditorSurface surface,
                                                        bool noteSelected,
                                                        bool playlistClipSelected) noexcept;

} // namespace essekstudio::core
