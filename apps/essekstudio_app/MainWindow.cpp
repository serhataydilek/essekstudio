#include "MainWindow.h"

#include <essekstudio/core/Version.h>

namespace essekstudio::app {
namespace {

class BootstrapContent final : public juce::Component
{
public:
    BootstrapContent()
    {
        const auto title = juce::String::fromUTF8(
            core::applicationName.data(),
            static_cast<int>(core::applicationName.size()));
        const auto version = juce::String::fromUTF8(
            core::version().data(),
            static_cast<int>(core::version().size()));

        titleLabel.setText(title + " " + version, juce::dontSendNotification);
        titleLabel.setJustificationType(juce::Justification::centred);
        titleLabel.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(titleLabel);
        setSize(720, 420);
    }

    void paint(juce::Graphics& graphics) override
    {
        graphics.fillAll(juce::Colour(0xff121212));
    }

    void resized() override
    {
        titleLabel.setBounds(getLocalBounds());
    }

private:
    juce::Label titleLabel;
};

} // namespace

MainWindow::MainWindow()
    : DocumentWindow(
          juce::String::fromUTF8(
              core::applicationName.data(),
              static_cast<int>(core::applicationName.size())),
          juce::Colour(0xff121212),
          DocumentWindow::allButtons)
{
    setUsingNativeTitleBar(true);
    setContentOwned(new BootstrapContent(), true);
    setResizable(true, true);
    centreWithSize(getWidth(), getHeight());
    setVisible(true);
}

void MainWindow::closeButtonPressed()
{
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}

}
