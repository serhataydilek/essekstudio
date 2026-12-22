#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/core/TimelineTime.h>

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

bool convertMidiTickToInternal(MusicalTick fileTick, std::int64_t filePpq, MusicalTick& out) noexcept
{
    out = 0;
    if (fileTick < 0 || filePpq <= 0)
        return false;
    if (fileTick == 0)
        return true;

    MusicalTick scaled = 0;
    if (!multiplyChecked(fileTick, ticksPerQuarter, scaled))
        return false;
    const auto half = filePpq / 2;
    if (scaled > std::numeric_limits<MusicalTick>::max() - half)
        return false;
    out = (scaled + half) / filePpq;
    return true;
}

std::int64_t sampleForMusicalTick(MusicalTick tick, std::int64_t sampleRate, std::int64_t milliBpm) noexcept
{
    if (tick < 0 || sampleRate <= 0 || !isValidMilliBpm(milliBpm))
        return 0;
    if (tick == 0)
        return 0;

    std::int64_t tickRate = 0;
    if (!multiplyChecked(tick, sampleRate, tickRate))
        return 0;
    std::int64_t numerator = 0;
    if (!multiplyChecked(tickRate, musicalTickSampleNumerator, numerator))
        return 0;
    std::int64_t denom = 0;
    if (!multiplyChecked(ticksPerQuarter, milliBpm, denom) || denom <= 0)
        return 0;
    if (numerator > std::numeric_limits<std::int64_t>::max() - (denom / 2))
        return 0;
    return (numerator + denom / 2) / denom;
}

bool musicalTickForSample(std::int64_t sample, std::int64_t sampleRate, std::int64_t milliBpm, MusicalTick& out) noexcept
{
    out = 0;
    if (sample < 0 || sampleRate < 8000 || sampleRate > 192000 || !isValidMilliBpm(milliBpm)) return false;
    const auto denominator = sampleRate * 60000;
    const auto numerator = milliBpm * ticksPerQuarter;
    const auto quotient = sample / denominator;
    if (quotient > maxMusicalTick / numerator) return false;
    // remainder*numerator <= 3.318e18 within int64 for the supported rate/BPM bounds.
    out = quotient * numerator + ((sample % denominator) * numerator + denominator / 2) / denominator;
    return out <= maxMusicalTick;
}

std::int64_t musicalTickToTimelineTicks(MusicalTick tick, std::int64_t milliBpm) noexcept
{
    constexpr std::int64_t canonicalRate = 48000;
    const auto samples = sampleForMusicalTick(tick, canonicalRate, milliBpm);
    if (tick > 0 && samples <= 0)
        return 0;
    return samplesToTicks(samples, canonicalRate);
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
