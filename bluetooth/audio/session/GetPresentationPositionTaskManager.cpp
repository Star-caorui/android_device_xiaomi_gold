/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "BTAudioPosTaskMgr"

#include "GetPresentationPositionTaskManager.h"

#include <pthread.h>

#include <chrono>

#include <log/log.h>

#include "BluetoothAudioSession.h"

namespace aidl {
namespace android {
namespace hardware {
namespace bluetooth {
namespace audio {

namespace {

constexpr auto kWaitTimeout = std::chrono::milliseconds(5);
constexpr auto kSlowCallWarnThreshold = std::chrono::milliseconds(10);

}  // namespace

GetPresentationPositionTaskManager* GetPresentationPositionTaskManager::Get() {
  static auto* instance = new GetPresentationPositionTaskManager();
  return instance;
}

GetPresentationPositionTaskManager::GetPresentationPositionTaskManager()
    : worker_(&GetPresentationPositionTaskManager::Run, this) {}

GetPresentationPositionTaskManager::~GetPresentationPositionTaskManager() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
    queue_.clear();
  }
  task_cv_.notify_all();
  if (worker_.joinable()) {
    worker_.join();
  }
}

PresentationPositionResult
GetPresentationPositionTaskManager::GetPresentationPosition(
    SessionType session_type) {
  std::unique_lock<std::mutex> lock(mutex_);
  SessionSlot& slot = slots_[session_type];
  const uint64_t target_seq = slot.completed_seq + 1;

  if (!slot.pending) {
    slot.pending = true;
    queue_.push_back(session_type);
    task_cv_.notify_one();
  }

  if (!done_cv_.wait_for(lock, kWaitTimeout,
                         [&]() { return slot.completed_seq >= target_seq; })) {
    ALOGW("%s: timed out waiting for SessionType=%s", __func__,
          toString(session_type).c_str());
    return {};
  }

  return slot.latest;
}

void GetPresentationPositionTaskManager::Run() {
  pthread_setname_np(pthread_self(), "BtAudioPosTask");

  while (true) {
    SessionType session_type = SessionType::UNKNOWN;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      task_cv_.wait(lock, [&]() { return stop_ || !queue_.empty(); });
      if (stop_) {
        return;
      }
      session_type = queue_.front();
      queue_.pop_front();
    }

    const auto start = std::chrono::steady_clock::now();
    PresentationPosition pos{};
    bool ok = false;
    auto session =
        BluetoothAudioSessionInstance::GetSessionInstance(session_type);
    if (session != nullptr) {
      ok = session->GetPresentationPosition(pos);
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    if (elapsed >= kSlowCallWarnThreshold) {
      const auto elapsed_ms =
          std::chrono::duration_cast<std::chrono::milliseconds>(elapsed)
              .count();
      ALOGD("%s: SessionType=%s took %lld ms", __func__,
            toString(session_type).c_str(),
            static_cast<long long>(elapsed_ms));
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      SessionSlot& slot = slots_[session_type];
      slot.pending = false;
      slot.latest.is_finished = true;
      slot.latest.status = ok;
      slot.latest.transmitted_octets_timestamp =
          pos.transmittedOctetsTimestamp;
      slot.latest.remote_device_audio_delay_nanos =
          pos.remoteDeviceAudioDelayNanos;
      slot.latest.transmitted_octets = pos.transmittedOctets;
      ++slot.completed_seq;
    }
    done_cv_.notify_all();
  }
}

}  // namespace audio
}  // namespace bluetooth
}  // namespace hardware
}  // namespace android
}  // namespace aidl
