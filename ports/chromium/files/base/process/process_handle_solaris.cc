// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// illumos: process information from /proc/<pid>/psinfo and
// /proc/<pid>/path/a.out (proc(5)).

#include "base/process/process_handle.h"

#include <fcntl.h>
#include <procfs.h>
#include <unistd.h>

#include <string>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/posix/eintr_wrapper.h"
#include "base/strings/string_number_conversions.h"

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

}  // namespace

ProcessId GetParentProcessId(ProcessHandle process) {
  psinfo_t info;
  if (!ReadPsinfo(process, &info)) {
    return -1;
  }
  return info.pr_ppid;
}

FilePath GetProcessExecutablePath(ProcessHandle process) {
  FilePath link("/proc/" + NumberToString(process) + "/path/a.out");
  FilePath target;
  if (!ReadSymbolicLink(link, &target)) {
    return FilePath();
  }
  return target;
}

}  // namespace base
