// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// illumos: sysconf(3C) for CPUs and memory, the cpu_info kstat for the model.

#include "base/system/sys_info.h"

#include <kstat.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include <limits>
#include <string>

#include "base/strings/string_util.h"

namespace base {

// NumberOfProcessors(): the sysconf() one in sys_info_posix.cc.

ByteSize SysInfo::AmountOfTotalPhysicalMemoryImpl() {
  long pages = sysconf(_SC_PHYS_PAGES);
  long page_size = sysconf(_SC_PAGESIZE);
  if (pages < 0 || page_size < 0) {
    return ByteSize(0);
  }
  return ByteSize(static_cast<uint64_t>(pages) *
                  static_cast<uint64_t>(page_size));
}

ByteSize SysInfo::AmountOfAvailablePhysicalMemoryImpl() {
  long pages = sysconf(_SC_AVPHYS_PAGES);
  long page_size = sysconf(_SC_PAGESIZE);
  if (pages < 0 || page_size < 0) {
    return ByteSize(0);
  }
  return ByteSize(static_cast<uint64_t>(pages) *
                  static_cast<uint64_t>(page_size));
}

std::string SysInfo::CPUModelName() {
  std::string model;
  kstat_ctl_t* kc = kstat_open();
  if (!kc) {
    return model;
  }
  kstat_t* ks = kstat_lookup(kc, const_cast<char*>("cpu_info"), -1, nullptr);
  if (ks && kstat_read(kc, ks, nullptr) != -1) {
    kstat_named_t* kn = static_cast<kstat_named_t*>(
        kstat_data_lookup(ks, const_cast<char*>("brand")));
    if (kn && kn->data_type == KSTAT_DATA_STRING) {
      model = KSTAT_NAMED_STR_PTR(kn);
    }
  }
  kstat_close(kc);
  return model;
}

uint64_t SysInfo::MaxSharedMemorySize() {
  // illumos limits System V shared memory per project (project.max-shm-
  // memory); Chromium uses POSIX shared memory, which has no separate limit.
  return std::numeric_limits<uint64_t>::max();
}

SysInfo::HardwareInfo SysInfo::GetHardwareInfoSync() {
  HardwareInfo info;
  info.manufacturer = "illumos";
  info.model = HardwareModelName();
  DCHECK(IsStringUTF8(info.manufacturer));
  DCHECK(IsStringUTF8(info.model));
  return info;
}

}  // namespace base
