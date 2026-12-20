#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "SystemAudioCapture.h"
#include "Analysis.h"

// One captured clip (planar stereo) plus a coarse peak cache for drawing.
struct Take
{
    std::vector<float> L, R;
    std::vector<float> peakMin, peakMax;      // one pair per PeakBlock samples
    double sampleRate = 48000.0;
    static constexpr int PeakBlock = 256;

    size_t size() const noexcept { return L.size(); }
    void clear() { L.clear(); R.clear(); peakMin.clear(); peakMax.clear(); }
    void append (const float* l, const float* r, int n);
};

class TakePlayer : public juce::AudioSource
{
public:
    explicit TakePlayer (const Take& t) : take (t) {}
    void prepareToPlay (int, double) override {}
    void releaseResources() override {}
    void getNextAudioBlock (const juce::AudioSourceChannelInfo&) override;

    std::atomic<size_t> position { 0 }, endPos { 0 };
    std::atomic<bool> playing { false };
private:
    const Take& take;
};

class MainComponent : public juce::Component,
                      public juce::DragAndDropContainer,
                      private juce::Timer
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    juce::File exportClip();             // writes the trimmed clip as a 24-bit WAV, returns the file

private:
    void timerCallback() override;
    void startRecording();
    void stopRecording();
    void togglePlay();
    void clearTake();
    void saveClip();
    void updateButtons();
    void setStatus (const juce::String& s, juce::Colour c);
    juce::Rectangle<int> waveArea() const;
    juce::Rectangle<int> dragArea() const;
    double xToSample (float x) const;
    float sampleToX (double s) const;
    juce::String timeString (double seconds) const;

    // capture -> message thread
    SystemAudioCapture capture;
    juce::AbstractFifo fifo { 48000 * 8 };
    juce::AudioBuffer<float> fifoBuf { 2, 48000 * 8 };
    std::atomic<double> captureRate { 48000.0 };
    std::atomic<bool> recording { false };
    std::atomic<int> overflow { 0 };

    Take take;
    size_t trimStart = 0, trimEnd = 0;
    int dragging = 0;                    // 1 = start handle, 2 = end handle, 3 = file drag
    bool dragStarted = false;
    siphon::ClipInfo info;
    juce::File lastExport;
    bool exportDirty = true;

    juce::AudioDeviceManager deviceManager;
    TakePlayer player { take };
    juce::ResamplingAudioSource resampler { &player, false, 2 };
    juce::AudioSourcePlayer sourcePlayer;

    juce::TextButton recordBtn { "RECORD" }, stopBtn { "STOP" }, playBtn { "PLAY" }, clearBtn { "CLEAR" }, saveBtn { "SAVE WAV" };
    juce::String status;
    juce::Colour statusColour;
    juce::Typeface::Ptr mono, monoBold;
    double recordStartMs = 0;

    static constexpr size_t maxSeconds = 600;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
