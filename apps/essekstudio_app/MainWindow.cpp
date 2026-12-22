#include "MainWindow.h"
#include "AudioFoundationComponent.h"

#include <essekstudio/core/Version.h>

namespace essekstudio::app {

MainWindow::MainWindow(engine::AudioEngine& audioEngine)
    : DocumentWindow(
          juce::String::fromUTF8(
              core::applicationName.data(),
              static_cast<int>(core::applicationName.size())),
          juce::Colour(0xff121212),
          DocumentWindow::allButtons)
{
    setUsingNativeTitleBar(true);
    content = new AudioFoundationComponent(audioEngine);
    setContentOwned(content, true);
    setResizable(true, true);
    centreWithSize(getWidth(), getHeight());
    setVisible(true);
    juce::MessageManager::callAsync([safe = juce::Component::SafePointer<AudioFoundationComponent>(content)]
    {
        if (safe != nullptr)
            safe->offerRecovery();
    });
}

void MainWindow::requestClose(std::function<void()> closeNow)
{
    content->requestClose(std::move(closeNow));
}

bool MainWindow::keyPressed(const juce::KeyPress& key)
{
    // At startup and after a dialog closes, JUCE can focus this window instead of its content.
    // Without this, Ctrl+S and the other shortcuts would do nothing until the next click.
    return !content->hasKeyboardFocus(true) && content->keyPressed(key);
}

void MainWindow::closeButtonPressed()
{
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}

}
