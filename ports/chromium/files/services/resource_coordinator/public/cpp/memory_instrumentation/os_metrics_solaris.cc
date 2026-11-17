// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// illumos: the resident set from /proc/<pid>/psinfo (proc(5)), as the BSD
// version takes it from sysctl(KERN_PROC).

#include "services/resource_coordinator/public/cpp/memory_instrumentation/os_metrics.h"

#include <fcntl.h>
#include <procfs.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "base/notimplemented.h"
#include "base/posix/eintr_wrapper.h"
#include "base/process/process_handle.h"
#include "base/strings/string_number_conversions.h"

namespace memory_instrumentation {

// static
bool OSMetrics::FillOSMemoryDump(base::ProcessId pid,
                                 const MemDumpFlagSet& flags,
                                 mojom::RawOSMemDump* dump) {
  if (pid == base::kNullProcessId) {
    pid = base::GetCurrentProcId();
  }
  std::string path = "/proc/" + base::NumberToString(pid) + "/psinfo";
  int fd = HANDLE_EINTR(open(path.c_str(), O_RDONLY));
  if (fd < 0) {
    return false;
  }
  psinfo_t info;
  ssize_t n = HANDLE_EINTR(read(fd, &info, sizeof(info)));
  close(fd);
  if (n != static_cast<ssize_t>(sizeof(info))) {
    return false;
  }

  // pr_rssize is in kilobytes.
  dump->resident_set_kb = static_cast<uint32_t>(info.pr_rssize);
  dump->platform_private_footprint->rss_anon_bytes =
      static_cast<uint64_t>(info.pr_rssize) * 1024;
  dump->platform_private_footprint->vm_swap_bytes = 0;
  return true;
}

// static
std::vector<mojom::VmRegionPtr> OSMetrics::GetProcessMemoryMaps(
    base::ProcessId) {
  NOTIMPLEMENTED();
  return std::vector<mojom::VmRegionPtr>();
}

}  // namespace memory_instrumentation
