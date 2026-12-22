#include <essekstudio/core/ShortcutRouter.h>

namespace essekstudio::core {

ShortcutAction resolveShortcut(ShortcutPhysicalKey key,
                               ShortcutModifiers modifiers,
                               bool textInputActive) noexcept
{
    if (modifiers.alt)
        return ShortcutAction::None;

    if (textInputActive)
    {
        if (modifiers.control && key == ShortcutPhysicalKey::LetterS)
            return modifiers.shift ? ShortcutAction::SaveAs : ShortcutAction::Save;
        return ShortcutAction::None;
    }

    if (modifiers.control && key == ShortcutPhysicalKey::LetterZ)
        return modifiers.shift ? ShortcutAction::Redo : ShortcutAction::Undo;
    if (modifiers.control && !modifiers.shift && key == ShortcutPhysicalKey::LetterY)
        return ShortcutAction::Redo;
    if (modifiers.control && key == ShortcutPhysicalKey::LetterS)
        return modifiers.shift ? ShortcutAction::SaveAs : ShortcutAction::Save;
    if (modifiers.control && !modifiers.shift && key == ShortcutPhysicalKey::LetterN)
        return ShortcutAction::New;
    if (modifiers.control && !modifiers.shift && key == ShortcutPhysicalKey::LetterO)
        return ShortcutAction::Open;

    if (modifiers.control || modifiers.shift)
        return ShortcutAction::None;

    switch (key)
    {
        case ShortcutPhysicalKey::Space:
            return ShortcutAction::ToggleTransport;
        case ShortcutPhysicalKey::Delete:
        case ShortcutPhysicalKey::Backspace:
            return ShortcutAction::Delete;
        case ShortcutPhysicalKey::Escape:
            return ShortcutAction::Cancel;
        default:
            return ShortcutAction::None;
    }
}

MusicalDeleteAction resolveMusicalDelete(bool textInputActive,
                                         EditorSurface surface,
                                         bool noteSelected,
                                         bool playlistClipSelected) noexcept
{
    if (textInputActive)
        return MusicalDeleteAction::None;

    switch (surface)
    {
        case EditorSurface::PianoRoll:
            return noteSelected ? MusicalDeleteAction::DeleteSelectedNote : MusicalDeleteAction::None;
        case EditorSurface::Arrangement:
            return playlistClipSelected ? MusicalDeleteAction::DeleteSelectedPlaylistClip
                                        : MusicalDeleteAction::None;
        default:
            return MusicalDeleteAction::None;
    }
}

} // namespace essekstudio::core
