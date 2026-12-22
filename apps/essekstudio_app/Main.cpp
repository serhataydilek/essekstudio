#include "Diagnostics.h"
#include "MainWindow.h"

#include <essekstudio/core/Version.h>
#include <essekstudio/engine/AudioEngine.h>

class EssekstudioApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override
    {
        return juce::String::fromUTF8(
            essekstudio::core::applicationName.data(),
            static_cast<int>(essekstudio::core::applicationName.size()));
    }

    const juce::String getApplicationVersion() override
    {
        return juce::String::fromUTF8(
            essekstudio::core::version().data(),
            static_cast<int>(essekstudio::core::version().size()));
    }

    bool moreThanOneInstanceAllowed() override
    {
        return true;
    }

    void initialise(const juce::String&) override
    {
        essekstudio::app::startDiagnostics(getApplicationName(), getApplicationVersion());
        audioEngine = std::make_unique<essekstudio::engine::AudioEngine>();
        audioEngine->initialise();
        mainWindow = std::make_unique<essekstudio::app::MainWindow>(*audioEngine);
    }

    void shutdown() override
    {
        mainWindow.reset();
        if (audioEngine != nullptr)
            audioEngine->shutdown();
        audioEngine.reset();
        essekstudio::app::stopDiagnostics();
    }

    void systemRequestedQuit() override
    {
        if (mainWindow != nullptr)
            mainWindow->requestClose([] { quit(); });
        else
            quit();
    }

private:
    std::unique_ptr<essekstudio::engine::AudioEngine> audioEngine;
    std::unique_ptr<essekstudio::app::MainWindow> mainWindow;
};

START_JUCE_APPLICATION(EssekstudioApplication)
