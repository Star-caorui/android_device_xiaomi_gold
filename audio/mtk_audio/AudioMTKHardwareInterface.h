/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstddef>
#include <cstdint>

#include <utils/Errors.h>
#include <utils/String16.h>
#include <utils/String8.h>
#include <utils/Vector.h>

class AudioMTKStreamOutInterface;
class AudioMTKStreamInInterface;

using AudioParameterChangedCallback = int (*)(const char* param, void* cookie);

/*
 * Exact vtable layout matching android::AudioALSAHardware in audio.primary.mt6833.so:
 *   slot 43 (+0x158): setAudioParameterChangedCallback
 *   slot 44 (+0x160): clearAudioParameterChangedCallback
 */
class AudioMTKHardwareInterface {
  public:
    virtual ~AudioMTKHardwareInterface() = default;                                       // 0, 1
    virtual android::status_t initCheck() = 0;                                            // 2
    virtual android::status_t setVoiceVolume(float volume) = 0;                           // 3
    virtual android::status_t setMasterVolume(float volume) = 0;                          // 4
    virtual android::status_t getMasterVolume(float* volume) = 0;                         // 5
    virtual android::status_t setMode(int mode) = 0;                                      // 6
    virtual android::status_t setMicMute(bool state) = 0;                                 // 7
    virtual android::status_t getMicMute(bool* state) = 0;                                // 8
    virtual android::status_t setParameters(const android::String8& keyValuePairs) = 0;   // 9
    virtual android::String8 getParameters(const android::String8& keys) = 0;             // 10
    virtual size_t getInputBufferSize(uint32_t sampleRate, int format,
                                      int channelCount) = 0;                              // 11
    virtual AudioMTKStreamOutInterface* openOutputStream(uint32_t devices, int* format,
                                                         uint32_t* channels,
                                                         uint32_t* sampleRate,
                                                         android::status_t* status) = 0;  // 12
    virtual AudioMTKStreamOutInterface* openOutputStreamWithFlags(uint32_t devices,
                                                                  uint32_t flags,
                                                                  int* format,
                                                                  void* config) = 0;      // 13
    virtual void closeOutputStream(AudioMTKStreamOutInterface* out) = 0;                  // 14
    virtual AudioMTKStreamInInterface* openInputStream(uint32_t devices, int* format,
                                                       uint32_t* channels,
                                                       uint32_t* sampleRate,
                                                       android::status_t* status,
                                                       uint32_t acoustics) = 0;           // 15
    virtual AudioMTKStreamInInterface* openInputStreamWithFlags(
            uint32_t devices, int* format, uint32_t* channels, uint32_t* sampleRate,
            android::status_t* status, uint32_t acoustics, uint32_t flags) = 0;           // 16
    virtual void closeInputStream(AudioMTKStreamInInterface* in) = 0;                     // 17
    virtual android::status_t getMicrophones(void* microphones, size_t* count) = 0;       // 18
    virtual android::status_t dumpState(int fd,
                                        const android::Vector<android::String16>& args) = 0; // 19
    virtual android::status_t setMasterMute(bool muted) = 0;                              // 20
    virtual android::status_t createAudioPatch(unsigned int num_sources, const void* sources,
                                               unsigned int num_sinks, const void* sinks,
                                               int* handle) = 0;                          // 21
    virtual android::status_t releaseAudioPatch(int handle) = 0;                          // 22
    virtual android::status_t getAudioPort(void* port) = 0;                               // 23
    virtual android::status_t setAudioPortConfig(const void* config) = 0;                 // 24
    virtual android::status_t getAudioPortV7(void* port) = 0;                             // 25
    virtual android::status_t setDeviceConnectedStateV7(void* port, bool state) = 0;      // 26
    virtual android::status_t SetEMParameter(void* ptr, int len) = 0;                     // 27
    virtual android::status_t GetEMParameter(void* ptr, int len) = 0;                     // 28
    virtual android::status_t SetAudioCommand(int par1, int par2) = 0;                    // 29
    virtual int GetAudioCommand(int par1) = 0;                                            // 30
    virtual android::status_t SetAudioData(int par1, size_t len, void* ptr) = 0;          // 31
    virtual android::status_t GetAudioData(int par1, size_t len, void* ptr) = 0;          // 32
    virtual android::status_t SetACFPreviewParameter(void* ptr, int len) = 0;             // 33
    virtual android::status_t SetHCFPreviewParameter(void* ptr, int len) = 0;             // 34
    virtual int xWayPlay_Start(int sample_rate) = 0;                                      // 35
    virtual int xWayPlay_Stop() = 0;                                                      // 36
    virtual int xWayPlay_Write(void* buffer, int size_bytes) = 0;                         // 37
    virtual int xWayPlay_GetFreeBufferCount() = 0;                                        // 38
    virtual int xWayRec_Start(int sample_rate) = 0;                                       // 39
    virtual int xWayRec_Stop() = 0;                                                       // 40
    virtual int xWayRec_Read(void* buffer, int size_bytes) = 0;                           // 41
    virtual int setupParametersCallback(void* callback, void* cookie) = 0;                // 42
    virtual android::status_t setAudioParameterChangedCallback(
            AudioParameterChangedCallback callback, void* cookie) = 0;                    // 43 (+0x158)
    virtual android::status_t clearAudioParameterChangedCallback(void* cookie) = 0;       // 44 (+0x160)
    virtual android::status_t calculateOutLatencyAndFrames(const void* config, uint32_t flags,
                                                           uint32_t devices, uint32_t* latency,
                                                           uint32_t* frames) = 0;         // 45
    virtual android::status_t calculateInLatencyAndFrames(const void* config, uint32_t flags,
                                                          uint32_t* latency,
                                                          uint32_t* frames) = 0;          // 46
    virtual uint32_t getFmUplinkSamplingRate() = 0;                                       // 47
    virtual void* getTvOutDescriptor(const char* param) = 0;                              // 48
    virtual android::status_t dump(int fd,
                                   const android::Vector<android::String16>& args) = 0;   // 49
    virtual int SetTDMrecordEnable(uint32_t sampleRate) = 0;                              // 50
    virtual int SetTDMrecordDisable() = 0;                                                // 51
    virtual int setTDMRecord(int samplerate) = 0;                                         // 52
    virtual void* GetAudioEncodedBuffer(int type, size_t len) = 0;                        // 53
    virtual int setRttEnabled(bool enable) = 0;                                           // 54
};
