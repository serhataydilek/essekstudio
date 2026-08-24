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
    setContentOwned(new AudioFoundationComponent(audioEngine), true);
    setResizable(true, true);
    centreWithSize(getWidth(), getHeight());
    setVisible(true);
}

void MainWindow::closeButtonPressed()
{
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}

}
