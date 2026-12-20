// sound output through the default output audio unit.
#include "PortAudio.h"
#include <AudioToolbox/AudioToolbox.h>

namespace port {

static AudioComponentInstance GUnit;
static AudioRender GRender;
static void* GUser;

static OSStatus RenderCallback(void*, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 frames, AudioBufferList* list)
{
    GRender(static_cast<float*>(list->mBuffers[0].mData), static_cast<int>(frames), GUser);
    return noErr;
}

bool StartAudio(int sampleRate, AudioRender render, void* user)
{
    AudioComponentDescription desc = {};
    desc.componentType = kAudioUnitType_Output;
    desc.componentSubType = kAudioUnitSubType_DefaultOutput;
    desc.componentManufacturer = kAudioUnitManufacturer_Apple;
    AudioComponent component = AudioComponentFindNext(nullptr, &desc);
    if (!component || AudioComponentInstanceNew(component, &GUnit) != noErr)
        return false;

    AudioStreamBasicDescription format = {};
    format.mSampleRate = sampleRate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    format.mFramesPerPacket = 1;
    format.mChannelsPerFrame = 2;
    format.mBitsPerChannel = 32;
    format.mBytesPerFrame = 8;
    format.mBytesPerPacket = 8;

    GRender = render;
    GUser = user;
    AURenderCallbackStruct callback = { RenderCallback, nullptr };
    if (AudioUnitSetProperty(GUnit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, sizeof(format)) != noErr
        || AudioUnitSetProperty(GUnit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &callback, sizeof(callback)) != noErr
        || AudioUnitInitialize(GUnit) != noErr
        || AudioOutputUnitStart(GUnit) != noErr)
    {
        AudioComponentInstanceDispose(GUnit);
        GUnit = nullptr;
        return false;
    }
    return true;
}

void StopAudio()
{
    if (!GUnit)
        return;
    AudioOutputUnitStop(GUnit);
    AudioUnitUninitialize(GUnit);
    AudioComponentInstanceDispose(GUnit);
    GUnit = nullptr;
}

}
