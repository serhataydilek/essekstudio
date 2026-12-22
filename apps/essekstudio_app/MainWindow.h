#pragma once

#include <essekstudio/engine/AudioEngine.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace essekstudio::app {

class AudioFoundationComponent;

class MainWindow final : public juce::DocumentWindow
{
public:
    explicit MainWindow(engine::AudioEngine& audioEngine);
    void closeButtonPressed() override;
    bool keyPressed(const juce::KeyPress& key) override;
    void requestClose(std::function<void()> closeNow);

private:
    AudioFoundationComponent* content {nullptr}; // owned by the window

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainWindow)
};

}
