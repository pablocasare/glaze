// MidiRender <patch: preset index or .xml> <in.mid> <out.wav> <bpm> [seconds]
#include "../Source/PluginProcessor.h"
#include <cstdio>
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const double sr = 44100.0; const int bs = 256;
    SerpentProcessor p; p.setPlayConfigDetails (0, 2, sr, bs);
    juce::String patch (argv[1]);
    if (patch.endsWith (".xml")) {
        auto xml = juce::parseXML (juce::File (patch));
        juce::MemoryBlock mb; juce::AudioProcessor::copyXmlToBinary (*xml, mb);
        p.setStateInformation (mb.getData(), (int) mb.getSize());
    } else p.loadFactoryPreset (patch.getIntValue());
    if (juce::String (argv[2]) == "--dump") { auto st = p.apvts.copyState(); st.setProperty ("patchName", p.patchName, nullptr); st.setProperty ("program", p.getCurrentProgram(), nullptr);
        juce::File (juce::String (argv[3])).replaceWithText (st.createXml()->toString()); printf ("dumped %s\n", p.patchName.toRawUTF8()); return 0; }
    double bpm = juce::String (argv[4]).getDoubleValue();
    p.uiBpm = bpm;
    struct PH : juce::AudioPlayHead { double bpm; double t=0; double sr;
        juce::Optional<PositionInfo> getPosition() const override { PositionInfo i; i.setBpm (bpm); i.setIsPlaying (true);
            i.setTimeInSamples ((juce::int64) t); i.setTimeInSeconds (t/sr); i.setPpqPosition (t/sr*bpm/60.0);
            i.setTimeSignature (juce::AudioPlayHead::TimeSignature{4,4}); return i; } } ph; ph.bpm=bpm; ph.sr=sr;
    p.setPlayHead (&ph);
    p.prepareToPlay (sr, bs);
    juce::FileInputStream in ((juce::File (juce::String (argv[2])))); juce::MidiFile mf; mf.readFrom (in); mf.convertTimestampTicksToSeconds();
    juce::MidiMessageSequence seq; for (int t = 0; t < mf.getNumTracks(); ++t) seq.addSequence (*mf.getTrack (t), 0);
    seq.sort();
    double len = argc > 5 ? juce::String (argv[5]).getDoubleValue() : seq.getEndTime() + 2.0;
    int total = (int) (len * sr);
    juce::AudioBuffer<float> all (2, total), buf (2, bs);
    int ei = 0;
    for (int pos = 0; pos < total; pos += bs) {
        int n = juce::jmin (bs, total - pos); buf.setSize (2, n, false, false, true); buf.clear();
        juce::MidiBuffer m;
        while (ei < seq.getNumEvents() && seq.getEventPointer (ei)->message.getTimeStamp() * sr < pos + n) {
            auto msg = seq.getEventPointer (ei)->message;
            if (msg.isNoteOnOrOff()) m.addEvent (msg, juce::jlimit (0, n - 1, (int) (msg.getTimeStamp() * sr) - pos));
            ++ei; }
        ph.t = pos; p.processBlock (buf, m);
        for (int c = 0; c < 2; ++c) all.copyFrom (c, pos, buf, c, 0, n);
    }
    juce::File of { juce::String (argv[3]) }; of.deleteFile();
    juce::WavAudioFormat wf; std::unique_ptr<juce::OutputStream> os (of.createOutputStream().release());
    std::unique_ptr<juce::AudioFormatWriter> w (wf.createWriterFor (os.release(), sr, 2, 24, {}, 0));
    w->writeFromAudioSampleBuffer (all, 0, total);
    printf ("ok %s\n", p.patchName.toRawUTF8());
}
