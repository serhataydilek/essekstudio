#include <essekstudio/core/MusicalTime.h>

#include <limits>

namespace essekstudio::core {
namespace {

[[nodiscard]] bool multiplyChecked(std::int64_t left, std::int64_t right, MusicalTick& out) noexcept
{
    if (left < 0 || right < 0)
        return false;
    if (left != 0 && right > std::numeric_limits<std::int64_t>::max() / left)
        return false;
    out = left * right;
    return true;
}

} // namespace

bool isValidNotePitch(int pitch) noexcept
{
    return pitch >= minNotePitch && pitch <= maxNotePitch;
}

bool isValidNoteVelocity(int velocity) noexcept
{
    return velocity >= minNoteVelocity && velocity <= maxNoteVelocity;
}

bool isValidNoteSpan(MusicalTick startTick, MusicalTick lengthTicks) noexcept
{
    if (startTick < 0 || lengthTicks < 1)
        return false;
    if (startTick > maxMusicalTick || lengthTicks > maxMusicalTick)
        return false;
    if (lengthTicks > std::numeric_limits<MusicalTick>::max() - startTick)
        return false;
    return startTick + lengthTicks <= maxNoteEndTick;
}

bool tickForSongStep(std::int64_t songStep, MusicalTick& out) noexcept
{
    out = 0;
    if (songStep < 0)
        return false;
    MusicalTick ticks = 0;
    if (!multiplyChecked(songStep, ticksPerSixteenth, ticks))
        return false;
    if (ticks > maxMusicalTick)
        return false;
    out = ticks;
    return true;
}

MusicalTick snapMusicalTick(MusicalTick value, MusicalTick snap) noexcept
{
    if (value < 0 || snap <= 0)
        return value < 0 ? 0 : value;
    return (value / snap) * snap;
}

MusicalTick snapDivisionTicks(int denominator) noexcept
{
    switch (denominator)
    {
        case 4: return ticksPerQuarter;
        case 8: return ticksPerEighth;
        case 16: return ticksPerSixteenth;
        case 32: return ticksPerThirtySecond;
        default: return 0;
    }
}

int pitchFromGridRow(int row) noexcept
{
    if (row < 0 || row > maxNotePitch)
        return -1;
    return maxNotePitch - row;
}

int gridRowFromPitch(int pitch) noexcept
{
    if (!isValidNotePitch(pitch))
        return -1;
    return maxNotePitch - pitch;
}

std::string midiPitchName(int pitch)
{
    if (!isValidNotePitch(pitch))
        return {};

    static constexpr const char* names[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int octave = (pitch / 12) - 1;
    return std::string(names[pitch % 12]) + std::to_string(octave);
}

}
