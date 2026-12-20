#include <juce_gui_basics/juce_gui_basics.h>
#include "MainComponent.h"

class SiphonApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String&) override      { window = std::make_unique<Window>(); }
    void shutdown() override                            { window = nullptr; }
    void systemRequestedQuit() override                 { quit(); }

private:
    struct Window : public juce::DocumentWindow
    {
        Window() : DocumentWindow ("Siphon", juce::Colour (0xff0d0d10), DocumentWindow::closeButton | DocumentWindow::minimiseButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, false);
            setResizeLimits (640, 340, 1600, 900);
            centreWithSize (getWidth(), getHeight());
            setAlwaysOnTop (false);
            setVisible (true);
            if (auto* c = getContentComponent()) c->grabKeyboardFocus();
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (SiphonApplication)
