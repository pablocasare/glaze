#include "MainComponent.h"
#include "BinaryData.h"

#if JUCE_MAC
 #define SIPHON_COMPUTER "Mac"
 #define SIPHON_IS_MAC 1
#else
 #define SIPHON_COMPUTER "PC"
 #define SIPHON_IS_MAC 0
#endif

namespace
{
const juce::Colour bg       (0xff0d0d10);
const juce::Colour panel    (0xff17171c);
const juce::Colour line     (0xff2a2a31);
const juce::Colour textDim  (0xff8a8a94);
const juce::Colour textHi   (0xffeeeef2);
const juce::Colour lime     (0xffc8f550);
const juce::Colour recRed   (0xffff4d3d);
const juce::Colour trimBlue (0xff6fb7ff);
}

//==============================================================================
void Take::append (const float* l, const float* r, int n)
{
    const size_t old = L.size();
    L.insert (L.end(), l, l + n);
    R.insert (R.end(), r, r + n);
    // update peaks for every block touched by the new samples
    for (size_t b = old / PeakBlock; b * PeakBlock < L.size(); ++b)
    {
        const size_t s0 = b * PeakBlock, s1 = std::min (L.size(), s0 + PeakBlock);
        float mn = 0, mx = 0;
        for (size_t i = s0; i < s1; ++i)
        {
            const float v = 0.5f * (L[i] + R[i]);
            mn = std::min (mn, v); mx = std::max (mx, v);
        }
        if (b < peakMin.size()) { peakMin[b] = mn; peakMax[b] = mx; }
        else { peakMin.push_back (mn); peakMax.push_back (mx); }
    }
}

void TakePlayer::getNextAudioBlock (const juce::AudioSourceChannelInfo& info)
{
    info.clearActiveBufferRegion();
    if (! playing.load()) return;
    auto pos = position.load();
    const auto end = std::min (endPos.load(), take.size());
    const int n = (int) std::min ((size_t) info.numSamples, end > pos ? end - pos : 0);
    if (n <= 0) { playing = false; return; }
    auto* buf = info.buffer;
    buf->copyFrom (0, info.startSample, take.L.data() + pos, n);
    if (buf->getNumChannels() > 1) buf->copyFrom (1, info.startSample, take.R.data() + pos, n);
    position = pos + (size_t) n;
    if (pos + (size_t) n >= end) playing = false;
}

//==============================================================================
MainComponent::MainComponent()
{
    mono     = juce::Typeface::createSystemTypefaceFor (BinaryData::SpaceMonoRegular_ttf, BinaryData::SpaceMonoRegular_ttfSize);
    monoBold = juce::Typeface::createSystemTypefaceFor (BinaryData::SpaceMonoBold_ttf, BinaryData::SpaceMonoBold_ttfSize);

    for (auto* b : { &recordBtn, &stopBtn, &playBtn, &clearBtn, &saveBtn })
    {
        addAndMakeVisible (b);
        b->setColour (juce::TextButton::buttonColourId, panel);
        b->setColour (juce::TextButton::buttonOnColourId, panel);
        b->setColour (juce::TextButton::textColourOffId, textHi);
        b->setColour (juce::ComboBox::outlineColourId, line);
        b->setWantsKeyboardFocus (false);
    }
    recordBtn.setColour (juce::TextButton::buttonColourId, recRed);
    recordBtn.setColour (juce::TextButton::textColourOffId, juce::Colours::white);

    recordBtn.onClick = [this] { startRecording(); };
    stopBtn.onClick   = [this] { if (recording) stopRecording(); else player.playing = false; updateButtons(); };
    playBtn.onClick   = [this] { togglePlay(); };
    clearBtn.onClick  = [this] { clearTake(); };
    saveBtn.onClick   = [this] { saveClip(); };

    capture.onAudio = [this] (const float* l, const float* r, int n, double sr)
    {
        captureRate = sr;
        if (! recording.load()) return;
        int s1, z1, s2, z2;
        fifo.prepareToWrite (n, s1, z1, s2, z2);
        if (z1 + z2 < n) overflow = overflow + 1;
        if (z1 > 0) { fifoBuf.copyFrom (0, s1, l, z1); fifoBuf.copyFrom (1, s1, r, z1); }
        if (z2 > 0) { fifoBuf.copyFrom (0, s2, l + z1, z2); fifoBuf.copyFrom (1, s2, r + z1, z2); }
        fifo.finishedWrite (z1 + z2);
    };
    capture.onStarted = [this] { setStatus (juce::String ("REC  listening to everything your ") + SIPHON_COMPUTER + " plays", recRed); };
    capture.onError = [this] (const juce::String& msg)
    {
        recording = false;
        if (msg == "PERMISSION")
            setStatus ("Allow Siphon in System Settings > Privacy & Security > Screen & System Audio Recording, then reopen Siphon", recRed);
        else
            setStatus (msg, recRed);
        updateButtons();
    };

    deviceManager.initialiseWithDefaultDevices (0, 2);
    sourcePlayer.setSource (&resampler);
    deviceManager.addAudioCallback (&sourcePlayer);

    setWantsKeyboardFocus (true);
    setStatus ("Press RECORD (or space), then play anything: YouTube, Spotify, a video...", textDim);
    updateButtons();
    setSize (820, 400);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    capture.stop();
    deviceManager.removeAudioCallback (&sourcePlayer);
    sourcePlayer.setSource (nullptr);
}

//==============================================================================
void MainComponent::startRecording()
{
    if (recording) return;
    player.playing = false;
    clearTake();
    fifo.reset();
    recording = true;
    recordStartMs = juce::Time::getMillisecondCounterHiRes();
    setStatus (SIPHON_IS_MAC ? "Asking macOS for audio access..." : "Starting...", textDim);
    if (! capture.isRunning()) capture.start();
    updateButtons();
}

void MainComponent::stopRecording()
{
    recording = false;
    timerCallback();                    // drain what's left
    capture.stop();
    trimStart = 0;
    trimEnd = take.size();
    exportDirty = true;
    if (take.size() > (size_t) (take.sampleRate * 0.25))
    {
        info = siphon::analyse (take.L, take.R, trimStart, trimEnd, take.sampleRate);
        setStatus ("Caught " + timeString ((double) take.size() / take.sampleRate) + ". Trim with the blue handles, then drag it into your DAW", lime);
    }
    else
    {
        setStatus ("Nothing came through. Is something playing, and is Siphon allowed to record audio?", recRed);
    }
    updateButtons();
    repaint();
}

void MainComponent::togglePlay()
{
    if (recording || take.size() == 0) return;
    if (player.playing) { player.playing = false; updateButtons(); return; }
    if (auto* dev = deviceManager.getCurrentAudioDevice())
        resampler.setResamplingRatio (take.sampleRate / dev->getCurrentSampleRate());
    auto pos = player.position.load();
    if (pos < trimStart || pos >= trimEnd) pos = trimStart;
    player.endPos = trimEnd;
    player.position = pos;
    player.playing = true;
    updateButtons();
}

void MainComponent::clearTake()
{
    player.playing = false;
    take.clear();
    take.sampleRate = captureRate.load();
    trimStart = trimEnd = 0;
    player.position = 0;
    info = {};
    exportDirty = true;
    if (! recording) setStatus ("Cleared. Press RECORD to catch something new", textDim);
    updateButtons();
    repaint();
}

juce::File MainComponent::exportClip()
{
    if (! exportDirty && lastExport.existsAsFile()) return lastExport;
    if (trimEnd <= trimStart) return {};

    auto dir = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Siphon");
    dir.createDirectory();
    juce::String label;
    if (info.bpm > 0) label << juce::String (juce::roundToInt (info.bpm)) << " BPM";
    if (info.key.isNotEmpty()) label << (label.isEmpty() ? "" : ", ") << info.key;
    auto name = "Siphon " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + (label.isEmpty() ? "" : " (" + label + ")");
    auto file = dir.getNonexistentChildFile (name, ".wav");

    const int n = (int) (trimEnd - trimStart);
    juce::AudioBuffer<float> out (2, n);
    out.copyFrom (0, 0, take.L.data() + trimStart, n);
    out.copyFrom (1, 0, take.R.data() + trimStart, n);
    // 5 ms fades so the clip never clicks
    const int fade = juce::jmin (n / 2, (int) (take.sampleRate * 0.005));
    out.applyGainRamp (0, fade, 0.0f, 1.0f);
    out.applyGainRamp (n - fade, fade, 1.0f, 0.0f);

    juce::WavAudioFormat wav;
    auto os = file.createOutputStream();
    if (os == nullptr) return {};
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (os.get(), take.sampleRate, 2, 24, {}, 0));
    if (writer != nullptr)
    {
        os.release();   // the writer owns the stream now
        writer->writeFromAudioSampleBuffer (out, 0, n);
        writer.reset();
        lastExport = file;
        exportDirty = false;
        return file;
    }
    return {};
}

void MainComponent::saveClip()
{
    auto f = exportClip();
    if (f.existsAsFile()) { f.revealToUser(); setStatus ("Saved to Music/Siphon: " + f.getFileName(), lime); }
}

//==============================================================================
void MainComponent::timerCallback()
{
    int ready = fifo.getNumReady();
    if (ready > 0)
    {
        int s1, z1, s2, z2;
        fifo.prepareToRead (ready, s1, z1, s2, z2);
        if (take.size() == 0) take.sampleRate = captureRate.load();
        const size_t room = (size_t) (maxSeconds * take.sampleRate) - std::min (take.size(), (size_t) (maxSeconds * take.sampleRate));
        if (z1 > 0) take.append (fifoBuf.getReadPointer (0, s1), fifoBuf.getReadPointer (1, s1), (int) std::min ((size_t) z1, room));
        if (z2 > 0 && room > (size_t) z1) take.append (fifoBuf.getReadPointer (0, s2), fifoBuf.getReadPointer (1, s2), (int) std::min ((size_t) z2, room - (size_t) z1));
        fifo.finishedRead (z1 + z2);
        if (room == 0 && recording) { stopRecording(); setStatus ("Stopped at the 10 minute limit", lime); }
    }
    if (recording && capture.isRunning())
        setStatus ("REC  " + timeString ((double) take.size() / take.sampleRate) + "  listening to everything your " + juce::String (SIPHON_COMPUTER) + " plays", recRed);
    if (! player.playing && playBtn.getButtonText() == "PAUSE") updateButtons();
    repaint (waveArea().expanded (4));
}

void MainComponent::updateButtons()
{
    const bool has = take.size() > 0 && ! recording;
    recordBtn.setEnabled (! recording);
    stopBtn.setEnabled (recording || player.playing);
    playBtn.setEnabled (has);
    playBtn.setButtonText (player.playing ? "PAUSE" : "PLAY");
    clearBtn.setEnabled (has);
    saveBtn.setEnabled (has);
    repaint();
}

void MainComponent::setStatus (const juce::String& s, juce::Colour c)
{
    if (s == status && c == statusColour) return;
    status = s; statusColour = c;
    repaint (0, 0, getWidth(), 70);
}

//==============================================================================
juce::Rectangle<int> MainComponent::waveArea() const { return { 24, 78, getWidth() - 48, getHeight() - 78 - 120 }; }
juce::Rectangle<int> MainComponent::dragArea() const { return { getWidth() - 24 - 190, getHeight() - 92, 190, 68 }; }

double MainComponent::xToSample (float x) const
{
    auto a = waveArea().toFloat();
    return juce::jlimit (0.0, (double) take.size(), (x - a.getX()) / a.getWidth() * (double) take.size());
}

float MainComponent::sampleToX (double s) const
{
    auto a = waveArea().toFloat();
    return take.size() == 0 ? a.getX() : a.getX() + (float) (s / (double) take.size()) * a.getWidth();
}

juce::String MainComponent::timeString (double seconds) const
{
    const int m = (int) seconds / 60;
    return juce::String (m) + ":" + juce::String (seconds - m * 60, 1).paddedLeft ('0', 4);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (bg);

    // header
    g.setColour (textHi);
    g.setFont (juce::Font (juce::FontOptions (monoBold).withHeight (30.0f)));
    g.drawText ("SIPHON", 24, 14, 200, 36, juce::Justification::centredLeft);
    g.setColour (lime);
    g.fillEllipse (178.0f, 28.0f, 8.0f, 8.0f);
    g.setFont (juce::Font (juce::FontOptions (mono).withHeight (12.0f)));
    g.setColour (textDim);
    g.drawText (juce::String ("catch any sound your ") + SIPHON_COMPUTER + " plays", 200, 14, 320, 36, juce::Justification::centredLeft);

    // clip info
    juce::String meta;
    if (take.size() > 0)
    {
        meta << timeString ((double) (trimEnd > trimStart ? trimEnd - trimStart : take.size()) / take.sampleRate);
        if (info.bpm > 0) meta << "   " << juce::roundToInt (info.bpm) << " BPM";
        if (info.key.isNotEmpty()) meta << "   " << info.key;
        meta << "   " << juce::String (take.sampleRate / 1000.0, 1) << " kHz";
    }
    g.setColour (textHi);
    g.drawText (meta, getWidth() - 344, 14, 320, 36, juce::Justification::centredRight);

    // status line
    g.setColour (statusColour);
    g.drawFittedText (status, 24, 50, getWidth() - 48, 22, juce::Justification::centredLeft, 1);

    // waveform panel
    auto wa = waveArea();
    g.setColour (panel);
    g.fillRoundedRectangle (wa.toFloat(), 10.0f);
    g.setColour (line);
    g.drawRoundedRectangle (wa.toFloat(), 10.0f, 1.0f);

    const float mid = (float) wa.getCentreY(), half = wa.getHeight() * 0.42f;
    if (take.size() > 0 && ! take.peakMax.empty())
    {
        const double perPx = (double) take.size() / wa.getWidth();
        for (int x = 0; x < wa.getWidth(); ++x)
        {
            const size_t s0 = (size_t) (x * perPx), s1 = (size_t) ((x + 1) * perPx);
            const size_t b0 = s0 / Take::PeakBlock, b1 = std::max (b0 + 1, std::min (take.peakMax.size(), s1 / Take::PeakBlock + 1));
            float mn = 0, mx = 0;
            for (size_t b = b0; b < b1 && b < take.peakMax.size(); ++b) { mn = std::min (mn, take.peakMin[b]); mx = std::max (mx, take.peakMax[b]); }
            const bool inside = recording || (s0 >= trimStart && s0 < trimEnd);
            g.setColour (inside ? (recording ? recRed.withAlpha (0.9f) : textHi.withAlpha (0.85f)) : textDim.withAlpha (0.25f));
            g.drawVerticalLine (wa.getX() + x, mid - juce::jmin (1.0f, mx) * half - 0.5f, mid - juce::jmax (-1.0f, mn) * half + 0.5f);
        }

        if (! recording)
        {
            for (auto s : { trimStart, trimEnd })
            {
                const float x = sampleToX ((double) s);
                g.setColour (trimBlue);
                g.fillRect (x - 1.0f, (float) wa.getY() + 6, 2.0f, (float) wa.getHeight() - 12);
                g.fillRoundedRectangle (x - 6.0f, (float) wa.getY() + 6, 12.0f, 16.0f, 3.0f);
            }
            if (player.playing || player.position.load() > trimStart)
            {
                g.setColour (lime);
                const float px = sampleToX ((double) player.position.load());
                g.fillRect (px - 1.0f, (float) wa.getY() + 4, 2.0f, (float) wa.getHeight() - 8);
            }
        }
    }
    else
    {
        g.setColour (textDim);
        g.setFont (juce::Font (juce::FontOptions (mono).withHeight (14.0f)));
        g.drawText (recording ? "waiting for sound..." : "nothing caught yet", wa, juce::Justification::centred);
    }

    // drag tile
    auto da = dragArea().toFloat();
    const bool canDrag = take.size() > 0 && ! recording;
    g.setColour (canDrag ? lime : panel);
    g.fillRoundedRectangle (da, 10.0f);
    g.setColour (canDrag ? bg : textDim);
    g.setFont (juce::Font (juce::FontOptions (monoBold).withHeight (15.0f)));
    g.drawText ("DRAG TO DAW", da.withTrimmedBottom (22), juce::Justification::centredBottom);
    g.setFont (juce::Font (juce::FontOptions (mono).withHeight (11.0f)));
    g.drawText ("grab here, drop in FL", da.withTrimmedTop (36), juce::Justification::centredTop);

    g.setColour (textDim);
    g.setFont (juce::Font (juce::FontOptions (mono).withHeight (11.0f)));
    g.drawText ("space = record/stop   P = play   files go to Music/Siphon", 24, getHeight() - 22, getWidth() - 260, 18, juce::Justification::centredLeft);
}

void MainComponent::resized()
{
    int x = 24;
    const int y = getHeight() - 92, h = 52;
    recordBtn.setBounds (x, y, 130, h); x += 140;
    stopBtn.setBounds (x, y, 100, h);   x += 110;
    playBtn.setBounds (x, y, 100, h);   x += 110;
    clearBtn.setBounds (x, y, 100, h);  x += 110;
    saveBtn.setBounds (x, y, 110, h);
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::spaceKey) { if (recording) stopRecording(); else startRecording(); return true; }
    if (k.getTextCharacter() == 'p' || k.getTextCharacter() == 'P') { togglePlay(); return true; }
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { if (! recording) clearTake(); return true; }
    if (k == juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0)) { saveClip(); return true; }
    return false;
}

void MainComponent::mouseDown (const juce::MouseEvent& e)
{
    dragging = 0; dragStarted = false;
    if (take.size() == 0 || recording) return;
    const auto p = e.position;
    if (dragArea().toFloat().contains (p)) { dragging = 3; return; }
    if (waveArea().toFloat().expanded (6).contains (p))
    {
        if (std::abs (p.x - sampleToX ((double) trimStart)) < 9) dragging = 1;
        else if (std::abs (p.x - sampleToX ((double) trimEnd)) < 9) dragging = 2;
        else { player.position = (size_t) xToSample (p.x); repaint(); }
    }
}

void MainComponent::mouseDrag (const juce::MouseEvent& e)
{
    const size_t minLen = (size_t) (take.sampleRate * 0.05);
    if (dragging == 1) { trimStart = std::min ((size_t) xToSample (e.position.x), trimEnd > minLen ? trimEnd - minLen : 0); exportDirty = true; repaint(); }
    else if (dragging == 2) { trimEnd = std::max ((size_t) xToSample (e.position.x), trimStart + minLen); trimEnd = std::min (trimEnd, take.size()); exportDirty = true; repaint(); }
    else if (dragging == 3 && ! dragStarted && e.getDistanceFromDragStart() > 6)
    {
        dragStarted = true;
        auto f = exportClip();
        if (f.existsAsFile())
        {
            setStatus ("Drop it on a track in FL: " + f.getFileName(), lime);
            juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this);
        }
    }
}

void MainComponent::mouseUp (const juce::MouseEvent&)
{
    if ((dragging == 1 || dragging == 2) && trimEnd > trimStart)
        info = siphon::analyse (take.L, take.R, trimStart, trimEnd, take.sampleRate);
    dragging = 0;
    repaint();
}
