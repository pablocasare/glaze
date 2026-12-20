// Non-mac stub so the UI and analysis code can be compiled and tested anywhere.
#include "SystemAudioCapture.h"
#include <juce_events/juce_events.h>

struct SystemAudioCapture::Impl {};

SystemAudioCapture::SystemAudioCapture() : impl (std::make_unique<Impl>()) {}
SystemAudioCapture::~SystemAudioCapture() = default;

void SystemAudioCapture::start()  { reportError ("System audio capture is only available on macOS 13+."); }
void SystemAudioCapture::stop()   { running = false; }

void SystemAudioCapture::pushPlanar (const float* l, const float* r, int n, double sr) { if (onAudio) onAudio (l, r, n, sr); }

void SystemAudioCapture::pushInterleaved (const float* data, int channels, int n, double sr)
{
    if ((int) scratchL.size() < n) { scratchL.resize ((size_t) n); scratchR.resize ((size_t) n); }
    for (int i = 0; i < n; ++i)
    {
        scratchL[(size_t) i] = data[i * channels];
        scratchR[(size_t) i] = data[i * channels + (channels > 1 ? 1 : 0)];
    }
    pushPlanar (scratchL.data(), scratchR.data(), n, sr);
}

void SystemAudioCapture::reportError (const juce::String& message)
{
    auto cb = onError;
    juce::MessageManager::callAsync ([cb, message] { if (cb) cb (message); });
}

void SystemAudioCapture::reportStarted()
{
    auto cb = onStarted;
    juce::MessageManager::callAsync ([cb] { if (cb) cb(); });
}
