#pragma once
#include <juce_core/juce_core.h>
#include <functional>
#include <memory>

// Captures everything the computer is playing as stereo float audio.
// macOS: ScreenCaptureKit (macOS 13+, needs "Screen & System Audio Recording" permission).
// Windows: WASAPI loopback of the default output device (Windows 10+).
// Other platforms: a stub that reports it isn't supported.
class SystemAudioCapture
{
public:
    SystemAudioCapture();
    ~SystemAudioCapture();

    // Called on the capture thread with planar stereo audio.
    std::function<void (const float* left, const float* right, int numFrames, double sampleRate)> onAudio;
    // Called on the message thread.
    std::function<void (const juce::String& message)> onError;
    std::function<void()> onStarted;

    void start();
    void stop();
    bool isRunning() const noexcept { return running.load(); }

    // used by the platform implementation
    void pushPlanar (const float* l, const float* r, int n, double sr);
    void pushInterleaved (const float* data, int channels, int n, double sr);
    void reportError (const juce::String& message);
    void reportStarted();

    struct Impl;

private:
    std::unique_ptr<Impl> impl;
    std::atomic<bool> running { false };
    std::vector<float> scratchL, scratchR;

    JUCE_DECLARE_NON_COPYABLE (SystemAudioCapture)
};
