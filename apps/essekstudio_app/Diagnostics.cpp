#include "Diagnostics.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#endif

namespace essekstudio::app {
namespace {

std::unique_ptr<juce::FileLogger> logger;

[[nodiscard]] juce::String crashStamp()
{
    return juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S");
}

#ifdef _WIN32
void writeMemoryDump(void* exceptionPointers, const juce::File& destination)
{
    const auto file = ::CreateFileW(destination.getFullPathName().toWideCharPointer(), GENERIC_WRITE, 0, nullptr,
                                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    MINIDUMP_EXCEPTION_INFORMATION info {};
    info.ThreadId = ::GetCurrentThreadId();
    info.ExceptionPointers = static_cast<EXCEPTION_POINTERS*>(exceptionPointers);
    info.ClientPointers = FALSE;
    ::MiniDumpWriteDump(::GetCurrentProcess(), ::GetCurrentProcessId(), file, MiniDumpNormal, &info, nullptr, nullptr);
    ::CloseHandle(file);
}
#endif

void handleCrash(void* platformData)
{
    const auto stamp = crashStamp();
#ifdef _WIN32
    writeMemoryDump(platformData, logFolder().getChildFile("crash-" + stamp + ".dmp"));
#else
    juce::ignoreUnused(platformData);
#endif
    logFolder().getChildFile("crash-" + stamp + ".txt")
        .replaceWithText("essekstudio crashed at " + stamp + "\n\n" + juce::SystemStats::getStackBacktrace());
}

} // namespace

juce::File logFolder()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("essekstudio")
        .getChildFile("logs");
}

void startDiagnostics(const juce::String& applicationName, const juce::String& version)
{
    constexpr juce::int64 keepBytes = 512 * 1024;
    logFolder().createDirectory();
    logger = std::make_unique<juce::FileLogger>(logFolder().getChildFile("essekstudio.log"), juce::String(), keepBytes);
    juce::Logger::setCurrentLogger(logger.get());
    juce::SystemStats::setApplicationCrashHandler(handleCrash);
    logLine("Started " + applicationName + " " + version + " on "
            + juce::SystemStats::getOperatingSystemName());
}

void stopDiagnostics()
{
    logLine("Closed normally");
    juce::Logger::setCurrentLogger(nullptr);
    logger.reset();
}

void logLine(const juce::String& text)
{
    juce::Logger::writeToLog(juce::Time::getCurrentTime().toString(true, true, true, true) + "  " + text);
}

}
