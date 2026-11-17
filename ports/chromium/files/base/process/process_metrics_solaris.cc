// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// illumos: per-process numbers from /proc/<pid>/psinfo (proc(5)), system
// memory from sysconf(3C) and swapctl(2).

#include "base/process/process_metrics.h"

#include <dirent.h>
#include <fcntl.h>
#include <procfs.h>
#include <stddef.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/swap.h>
#include <sys/types.h>
#include <unistd.h>

#include <string>

#include "base/memory/ptr_util.h"
#include "base/notimplemented.h"
#include "base/posix/eintr_wrapper.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"

namespace base {

namespace {

bool ReadPsinfo(ProcessHandle process, psinfo_t* info) {
  std::string path = "/proc/" + NumberToString(process) + "/psinfo";
  int fd = HANDLE_EINTR(open(path.c_str(), O_RDONLY));
  if (fd < 0) {
    return false;
  }
  ssize_t n = HANDLE_EINTR(read(fd, info, sizeof(*info)));
  close(fd);
  return n == static_cast<ssize_t>(sizeof(*info));
}

uint64_t PageSize() {
  long page_size = sysconf(_SC_PAGESIZE);
  return page_size > 0 ? static_cast<uint64_t>(page_size) : 4096;
}

}  // namespace

ProcessMetrics::ProcessMetrics(ProcessHandle process) : process_(process) {}

std::unique_ptr<ProcessMetrics> ProcessMetrics::CreateProcessMetrics(
    ProcessHandle process) {
  return WrapUnique(new ProcessMetrics(process));
}

base::expected<ProcessMemoryInfo, ProcessUsageError>
ProcessMetrics::GetMemoryInfo() const {
  psinfo_t info;
  if (!ReadPsinfo(process_, &info)) {
    return base::unexpected(ProcessUsageError::kProcessNotFound);
  }
  ProcessMemoryInfo memory_info;
  memory_info.resident_set_bytes = static_cast<uint64_t>(info.pr_rssize) * 1024;
  return memory_info;
}

base::expected<TimeDelta, ProcessCPUUsageError>
ProcessMetrics::GetCumulativeCPUUsage() {
  psinfo_t info;
  if (!ReadPsinfo(process_, &info)) {
    return base::unexpected(ProcessCPUUsageError::kProcessNotFound);
  }
  return base::ok(Seconds(info.pr_time.tv_sec) +
                  Nanoseconds(info.pr_time.tv_nsec));
}

size_t GetSystemCommitCharge() {
  // Reserved anonymous memory (swap reservations) is illumos' commit charge.
  struct anoninfo ai;
  if (swapctl(SC_AINFO, &ai) == -1) {
    return 0;
  }
  return static_cast<size_t>(ai.ani_resv * PageSize());
}

int64_t GetNumberOfThreads(ProcessHandle process) {
  psinfo_t info;
  if (!ReadPsinfo(process, &info)) {
    return 0;
  }
  return info.pr_nlwp;
}

bool GetSystemMemoryInfo(SystemMemoryInfo* meminfo) {
  long phys = sysconf(_SC_PHYS_PAGES);
  long avail = sysconf(_SC_AVPHYS_PAGES);
  if (phys < 0 || avail < 0) {
    return false;
  }
  uint64_t page_size = PageSize();
  meminfo->total = ByteSize(static_cast<uint64_t>(phys) * page_size);
  meminfo->free = ByteSize(static_cast<uint64_t>(avail) * page_size);

  struct anoninfo ai;
  if (swapctl(SC_AINFO, &ai) != -1) {
    meminfo->swap_total = ByteSize(ai.ani_max * page_size);
    meminfo->swap_free = ByteSize((ai.ani_max - ai.ani_resv) * page_size);
  }
  return true;
}

int ProcessMetrics::GetOpenFdCount() const {
  std::string path = "/proc/" + NumberToString(process_) + "/fd";
  DIR* dir = opendir(path.c_str());
  if (!dir) {
    return -1;
  }
  int count = 0;
  while (struct dirent* entry = readdir(dir)) {
    if (entry->d_name[0] != '.') {
      ++count;
    }
  }
  closedir(dir);
  return count;
}

int ProcessMetrics::GetOpenFdSoftLimit() const {
  if (process_ != getpid()) {
    return -1;  // Another process' limits need libproc (pr_getrlimit).
  }
  struct rlimit limit;
  if (getrlimit(RLIMIT_NOFILE, &limit) != 0) {
    return -1;
  }
  return static_cast<int>(limit.rlim_cur);
}

ByteSize SystemMemoryInfo::GetAvailablePhysicalMemory() const {
  return free;
}

bool GetSystemDiskInfo(SystemDiskInfo* diskinfo) {
  NOTIMPLEMENTED();
  return false;
}

bool GetVmStatInfo(VmStatInfo* vmstat) {
  NOTIMPLEMENTED();
  return false;
}

SystemDiskInfo::SystemDiskInfo() {
  reads = 0;
  reads_merged = 0;
  sectors_read = 0;
  read_time = 0;
  writes = 0;
  writes_merged = 0;
  sectors_written = 0;
  write_time = 0;
  io = 0;
  io_time = 0;
  weighted_io_time = 0;
}

SystemDiskInfo::SystemDiskInfo(const SystemDiskInfo& other) = default;

SystemDiskInfo& SystemDiskInfo::operator=(const SystemDiskInfo&) = default;

}  // namespace base
