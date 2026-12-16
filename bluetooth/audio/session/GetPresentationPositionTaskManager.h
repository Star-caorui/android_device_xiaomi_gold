/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <type_traits>

#include <aidl/android/hardware/bluetooth/audio/PresentationPosition.h>
#include <aidl/android/hardware/bluetooth/audio/SessionType.h>

namespace aidl {
namespace android {
namespace hardware {
namespace bluetooth {
namespace audio {

// Matches the 40-byte sret tuple/struct layout expected by
// BluetoothAudioPortAidl::getPresentationPosition() in MediaTek's
// android.hardware.audio.core-impl-mediatek.so.
struct PresentationPositionResult {
  bool is_finished = false;
  bool status = false;
  PresentationPosition::TimeSpec transmitted_octets_timestamp;
  int64_t remote_device_audio_delay_nanos = 0;
  int64_t transmitted_octets = 0;
};

static_assert(std::is_standard_layout_v<PresentationPositionResult>);
static_assert(sizeof(PresentationPositionResult) == 40);
static_assert(offsetof(PresentationPositionResult, is_finished) == 0x00);
static_assert(offsetof(PresentationPositionResult, status) == 0x01);
static_assert(offsetof(PresentationPositionResult,
                       transmitted_octets_timestamp) == 0x08);
static_assert(offsetof(PresentationPositionResult,
                       remote_device_audio_delay_nanos) == 0x18);
static_assert(offsetof(PresentationPositionResult, transmitted_octets) == 0x20);

class __attribute__((visibility("default")))
GetPresentationPositionTaskManager {
 public:
  static GetPresentationPositionTaskManager* Get();

  PresentationPositionResult GetPresentationPosition(SessionType session_type);

 private:
  struct SessionSlot {
    bool pending = false;
    uint64_t completed_seq = 0;
    PresentationPositionResult latest;
  };

  GetPresentationPositionTaskManager();
  ~GetPresentationPositionTaskManager();

  void Run();

  std::mutex mutex_;
  std::condition_variable task_cv_;
  std::condition_variable done_cv_;
  std::deque<SessionType> queue_;
  std::map<SessionType, SessionSlot> slots_;
  bool stop_ = false;
  std::thread worker_;
};

}  // namespace audio
}  // namespace bluetooth
}  // namespace hardware
}  // namespace android
}  // namespace aidl
