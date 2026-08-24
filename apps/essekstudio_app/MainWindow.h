#pragma once

#include <essekstudio/engine/AudioEngine.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace essekstudio::app {

class MainWindow final : public juce::DocumentWindow
{
public:
    explicit MainWindow(engine::AudioEngine& audioEngine);
    void closeButtonPressed() override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainWindow)
};

}
