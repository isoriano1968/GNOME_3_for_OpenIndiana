// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// illumos: thread types are not mapped to scheduling classes yet (as on the
// BSDs); the nice-value table and helpers are what platform_thread_posix.cc
// and its tests expect.

#include <optional>
#include <string>

#include "base/notimplemented.h"
#include "base/threading/platform_thread.h"
#include "base/threading/platform_thread_internal_posix.h"

namespace base {
namespace internal {

const ThreadTypeToNiceValuePairForTest kThreadTypeToNiceValueMapForTest[7] = {
    {ThreadType::kRealtimeAudio, -10}, {ThreadType::kPresentation, -8},
    {ThreadType::kDefault, 0},         {ThreadType::kUtility, 2},
    {ThreadType::kBackground, 10},
};

int ThreadTypeToNiceValue(const ThreadType thread_type) {
  switch (thread_type) {
    case ThreadType::kBackground:
      return 10;
    case ThreadType::kUtility:
      return 2;
    case ThreadType::kDefault:
      return 0;
    case ThreadType::kPresentation:
    case ThreadType::kAudioProcessing:
      return -8;
    case ThreadType::kRealtimeAudio:
      return -10;
  }
}

std::optional<ThreadType> GetCurrentEffectiveThreadTypeForPlatformForTest() {
  return std::nullopt;
}

void SetCurrentThreadTypeImpl(ThreadType thread_type,
                              MessagePumpType pump_type_hint) {
  NOTIMPLEMENTED();
}

bool CanSetThreadTypeToRealtimeAudio() {
  return false;
}

PlatformPriorityOverride SetThreadTypeOverride(
    PlatformThreadHandle thread_handle,
    ThreadType thread_type) {
  return false;
}

void RemoveThreadTypeOverride(
    PlatformThreadHandle thread_handle,
    const PlatformPriorityOverride& priority_override_handle,
    ThreadType initial_thread_type) {}

}  // namespace internal

void PlatformThreadBase::SetName(const std::string& name) {
  SetNameCommon(name);
}

}  // namespace base
