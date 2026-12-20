#include "SystemAudioCapture.h"
#include <juce_events/juce_events.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <CoreMedia/CoreMedia.h>
#include <unistd.h>

API_AVAILABLE(macos(13.0))
@interface SiphonStreamOutput : NSObject <SCStreamOutput, SCStreamDelegate>
@property (nonatomic, assign) SystemAudioCapture* owner;
@end

@implementation SiphonStreamOutput
- (void) stream: (SCStream*) stream didOutputSampleBuffer: (CMSampleBufferRef) sampleBuffer ofType: (SCStreamOutputType) type
{
    if (type != SCStreamOutputTypeAudio || _owner == nullptr || ! CMSampleBufferDataIsReady (sampleBuffer))
        return;

    CMFormatDescriptionRef fd = CMSampleBufferGetFormatDescription (sampleBuffer);
    const AudioStreamBasicDescription* asbd = fd != nullptr ? CMAudioFormatDescriptionGetStreamBasicDescription (fd) : nullptr;
    if (asbd == nullptr || (asbd->mFormatFlags & kAudioFormatFlagIsFloat) == 0 || asbd->mBitsPerChannel != 32)
        return;

    size_t needed = 0;
    CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer (sampleBuffer, &needed, nullptr, 0, nullptr, nullptr, 0, nullptr);
    if (needed == 0) return;

    std::vector<char> ablStorage (needed);
    auto* abl = reinterpret_cast<AudioBufferList*> (ablStorage.data());
    CMBlockBufferRef block = nullptr;

    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer (sampleBuffer, nullptr, abl, needed, nullptr, nullptr,
                                                                kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment, &block) == noErr)
    {
        const int frames = (int) CMSampleBufferGetNumSamples (sampleBuffer);
        const bool planar = (asbd->mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;

        if (planar && abl->mNumberBuffers >= 1)
        {
            auto* l = (const float*) abl->mBuffers[0].mData;
            auto* r = abl->mNumberBuffers > 1 ? (const float*) abl->mBuffers[1].mData : l;
            _owner->pushPlanar (l, r, frames, asbd->mSampleRate);
        }
        else if (abl->mNumberBuffers >= 1)
        {
            _owner->pushInterleaved ((const float*) abl->mBuffers[0].mData, (int) asbd->mChannelsPerFrame, frames, asbd->mSampleRate);
        }
    }

    if (block != nullptr) CFRelease (block);
}

- (void) stream: (SCStream*) stream didStopWithError: (NSError*) error
{
    if (_owner != nullptr)
        _owner->reportError (juce::String::fromUTF8 (error.localizedDescription.UTF8String));
}
@end

struct SystemAudioCapture::Impl
{
    id stream = nil;   // SCStream*
    id output = nil;   // SiphonStreamOutput*
    dispatch_queue_t queue = dispatch_queue_create ("com.tokenwise.siphon.capture", DISPATCH_QUEUE_SERIAL);
};

SystemAudioCapture::SystemAudioCapture() : impl (std::make_unique<Impl>()) {}

SystemAudioCapture::~SystemAudioCapture()
{
    stop();
    if (impl->output != nil)
        ((SiphonStreamOutput*) impl->output).owner = nullptr;
}

void SystemAudioCapture::start()
{
    if (running.load()) return;

    if (@available (macOS 13.0, *))
    {
        running = true;
        auto* self = this;

        [SCShareableContent getShareableContentExcludingDesktopWindows: NO
                                                   onScreenWindowsOnly: YES
                                                     completionHandler: ^(SCShareableContent* content, NSError* error)
        {
            if (error != nil || content == nil || content.displays.count == 0)
            {
                self->running = false;
                self->reportError ("PERMISSION");
                return;
            }

            SCDisplay* display = content.displays.firstObject;
            NSMutableArray<SCRunningApplication*>* excluded = [NSMutableArray array];
            for (SCRunningApplication* app in content.applications)
                if (app.processID == getpid())
                    [excluded addObject: app];

            SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay: display
                                                          excludingApplications: excluded
                                                               exceptingWindows: @[]];

            SCStreamConfiguration* cfg = [[SCStreamConfiguration alloc] init];
            cfg.capturesAudio = YES;
            cfg.excludesCurrentProcessAudio = YES;
            cfg.sampleRate = 48000;
            cfg.channelCount = 2;
            cfg.width = 2;                                   // we only want sound: keep the video side tiny
            cfg.height = 2;
            cfg.minimumFrameInterval = CMTimeMake (1, 2);
            cfg.queueDepth = 5;

            SiphonStreamOutput* out = [[SiphonStreamOutput alloc] init];
            out.owner = self;

            SCStream* stream = [[SCStream alloc] initWithFilter: filter configuration: cfg delegate: out];
            NSError* addError = nil;
            [stream addStreamOutput: out type: SCStreamOutputTypeAudio sampleHandlerQueue: self->impl->queue error: &addError];
            [stream addStreamOutput: out type: SCStreamOutputTypeScreen sampleHandlerQueue: self->impl->queue error: nil];

            if (addError != nil)
            {
                self->running = false;
                self->reportError (juce::String::fromUTF8 (addError.localizedDescription.UTF8String));
                return;
            }

            self->impl->stream = stream;
            self->impl->output = out;

            [stream startCaptureWithCompletionHandler: ^(NSError* startError)
            {
                if (startError != nil)
                {
                    self->running = false;
                    self->reportError (startError.code == -3801 ? juce::String ("PERMISSION")
                                                                : juce::String::fromUTF8 (startError.localizedDescription.UTF8String));
                }
                else
                {
                    self->reportStarted();
                }
            }];
        }];
    }
    else
    {
        reportError ("Siphon needs macOS 13 (Ventura) or newer.");
    }
}

void SystemAudioCapture::stop()
{
    if (@available (macOS 13.0, *))
    {
        if (impl->stream != nil)
        {
            SCStream* s = (SCStream*) impl->stream;
            [s stopCaptureWithCompletionHandler: ^(NSError*) {}];
            impl->stream = nil;
        }
    }
    running = false;
}

void SystemAudioCapture::pushPlanar (const float* l, const float* r, int n, double sr)
{
    if (onAudio) onAudio (l, r, n, sr);
}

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
