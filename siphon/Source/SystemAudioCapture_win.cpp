// Windows: records everything playing through the default output device (WASAPI loopback).
// Works on Windows 10 and 11, needs no permission. Siphon stops capturing before it plays a
// clip back, so it never records itself.
#include "SystemAudioCapture.h"
#include <juce_events/juce_events.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <thread>
#include <vector>
#include <cstring>

#pragma comment(lib, "ole32.lib")

namespace
{
template <typename T> void safeRelease (T*& p) { if (p) { p->Release(); p = nullptr; } }

enum class SampleKind { Float32, Int16, Int24, Int32, Unknown };

SampleKind kindOf (const WAVEFORMATEX* wf)
{
    WORD tag = wf->wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22)
    {
        auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*> (wf);
        if (IsEqualGUID (ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)) tag = WAVE_FORMAT_IEEE_FLOAT;
        else if (IsEqualGUID (ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) tag = WAVE_FORMAT_PCM;
    }
    if (tag == WAVE_FORMAT_IEEE_FLOAT && wf->wBitsPerSample == 32) return SampleKind::Float32;
    if (tag == WAVE_FORMAT_PCM)
    {
        if (wf->wBitsPerSample == 16) return SampleKind::Int16;
        if (wf->wBitsPerSample == 24) return SampleKind::Int24;
        if (wf->wBitsPerSample == 32) return SampleKind::Int32;
    }
    return SampleKind::Unknown;
}
}

struct SystemAudioCapture::Impl
{
    std::thread thread;
    std::atomic<bool> stopFlag { false };

    void run (SystemAudioCapture& owner)
    {
        const HRESULT coInit = CoInitializeEx (nullptr, COINIT_MULTITHREADED);

        IMMDeviceEnumerator* enumerator = nullptr;
        IMMDevice* device = nullptr;
        IAudioClient* client = nullptr;
        IAudioCaptureClient* cap = nullptr;
        WAVEFORMATEX* wf = nullptr;
        juce::String error;

        auto fail = [&] (const char* what, HRESULT hr)
        {
            error = juce::String (what) + " (error 0x" + juce::String::toHexString ((int) hr) + ")";
        };

        HRESULT hr = CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                       __uuidof (IMMDeviceEnumerator), (void**) &enumerator);
        if (FAILED (hr)) fail ("Couldn't open Windows audio", hr);

        if (error.isEmpty())
        {
            hr = enumerator->GetDefaultAudioEndpoint (eRender, eConsole, &device);
            if (FAILED (hr)) error = "No speakers or headphones found. Plug in an output device and try again.";
        }
        if (error.isEmpty())
        {
            hr = device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) &client);
            if (FAILED (hr)) fail ("Couldn't open the output device", hr);
        }
        if (error.isEmpty())
        {
            hr = client->GetMixFormat (&wf);
            if (FAILED (hr)) fail ("Couldn't read the output format", hr);
        }
        if (error.isEmpty())
        {
            // 200 ms buffer, polled every 10 ms
            hr = client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, wf, nullptr);
            if (FAILED (hr)) fail ("Couldn't start recording the output device", hr);
        }
        if (error.isEmpty())
        {
            hr = client->GetService (__uuidof (IAudioCaptureClient), (void**) &cap);
            if (FAILED (hr)) fail ("Couldn't start the capture service", hr);
        }

        const SampleKind kind = wf ? kindOf (wf) : SampleKind::Unknown;
        if (error.isEmpty() && kind == SampleKind::Unknown)
            error = "Your output device uses an audio format Siphon can't read. Set it to 24-bit or 16-bit in Sound settings.";

        if (error.isEmpty())
        {
            hr = client->Start();
            if (FAILED (hr)) fail ("Couldn't start recording", hr);
        }

        if (error.isNotEmpty())
        {
            owner.running = false;
            owner.reportError (error);
        }
        else
        {
            owner.reportStarted();
            const int channels = juce::jmax (1, (int) wf->nChannels);
            const double sr = (double) wf->nSamplesPerSec;
            std::vector<float> conv;

            // Loopback sends nothing while nothing is playing. Fill those gaps with silence so
            // the clip keeps real time (a pause in a song stays a pause).
            LARGE_INTEGER freq, t0, now;
            QueryPerformanceFrequency (&freq);
            QueryPerformanceCounter (&t0);
            long long framesOut = 0;

            while (! stopFlag.load())
            {
                Sleep (10);
                bool gotAny = false;
                UINT32 packet = 0;
                while (SUCCEEDED (cap->GetNextPacketSize (&packet)) && packet > 0)
                {
                    BYTE* data = nullptr; UINT32 frames = 0; DWORD flags = 0;
                    if (FAILED (cap->GetBuffer (&data, &frames, &flags, nullptr, nullptr))) break;
                    gotAny = true;
                    conv.resize ((size_t) frames * (size_t) channels);
                    const size_t count = conv.size();
                    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || data == nullptr)
                        std::fill (conv.begin(), conv.end(), 0.0f);
                    else if (kind == SampleKind::Float32)
                        std::memcpy (conv.data(), data, count * sizeof (float));
                    else if (kind == SampleKind::Int16)
                        for (size_t i = 0; i < count; ++i) conv[i] = reinterpret_cast<const int16_t*> (data)[i] / 32768.0f;
                    else if (kind == SampleKind::Int32)
                        for (size_t i = 0; i < count; ++i) conv[i] = (float) (reinterpret_cast<const int32_t*> (data)[i] / 2147483648.0);
                    else // Int24 packed
                        for (size_t i = 0; i < count; ++i)
                        {
                            const BYTE* b = data + i * 3;
                            const int32_t v = (int32_t) ((uint32_t) b[0] << 8 | (uint32_t) b[1] << 16 | (uint32_t) b[2] << 24) >> 8;
                            conv[i] = v / 8388608.0f;
                        }
                    cap->ReleaseBuffer (frames);
                    owner.pushInterleaved (conv.data(), channels, (int) frames, sr);
                    framesOut += frames;
                }

                if (! gotAny)
                {
                    QueryPerformanceCounter (&now);
                    const long long expected = (long long) ((double) (now.QuadPart - t0.QuadPart) / (double) freq.QuadPart * sr);
                    const long long gap = expected - framesOut - (long long) (sr * 0.05);   // keep 50 ms slack for jitter
                    if (gap > 0)
                    {
                        const int n = (int) juce::jmin<long long> (gap, (long long) sr);
                        conv.assign ((size_t) n * (size_t) channels, 0.0f);
                        owner.pushInterleaved (conv.data(), channels, n, sr);
                        framesOut += n;
                    }
                }
            }
            client->Stop();
        }

        if (wf) CoTaskMemFree (wf);
        safeRelease (cap);
        safeRelease (client);
        safeRelease (device);
        safeRelease (enumerator);
        if (SUCCEEDED (coInit)) CoUninitialize();
    }
};

SystemAudioCapture::SystemAudioCapture() : impl (std::make_unique<Impl>()) {}
SystemAudioCapture::~SystemAudioCapture() { stop(); }

void SystemAudioCapture::start()
{
    if (running.load()) return;
    if (impl->thread.joinable()) impl->thread.join();
    impl->stopFlag = false;
    running = true;
    impl->thread = std::thread ([this] { impl->run (*this); });
}

void SystemAudioCapture::stop()
{
    impl->stopFlag = true;
    if (impl->thread.joinable()) impl->thread.join();
    running = false;
}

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
