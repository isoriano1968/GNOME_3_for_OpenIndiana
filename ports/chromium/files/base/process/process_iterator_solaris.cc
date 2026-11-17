// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// illumos: walk /proc, one psinfo_t (proc(5)) per process.

#include "base/process/process_iterator.h"

#include <dirent.h>
#include <fcntl.h>
#include <procfs.h>
#include <stddef.h>
#include <unistd.h>

#include <string>

#include "base/files/file_util.h"
#include "base/posix/eintr_wrapper.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"

namespace base {

ProcessIterator::ProcessIterator(const ProcessFilter* filter)
    : procfs_dir_(opendir("/proc")), filter_(filter) {}

ProcessIterator::~ProcessIterator() = default;

bool ProcessIterator::CheckForNextProcess() {
  if (!procfs_dir_) {
    return false;
  }
  while (struct dirent* slot = readdir(procfs_dir_.get())) {
    ProcessId pid;
    if (!StringToInt(slot->d_name, &pid)) {
      continue;
    }
    std::string base = std::string("/proc/") + slot->d_name;
    int fd = HANDLE_EINTR(open((base + "/psinfo").c_str(), O_RDONLY));
    if (fd < 0) {
      continue;
    }
    psinfo_t info;
    ssize_t n = HANDLE_EINTR(read(fd, &info, sizeof(info)));
    close(fd);
    if (n != static_cast<ssize_t>(sizeof(info)) || info.pr_nlwp == 0) {
      continue;  // Gone, or a zombie.
    }

    entry_.pid_ = pid;
    entry_.ppid_ = info.pr_ppid;
    entry_.gid_ = info.pr_pgid;
    // pr_psargs holds the first PRARGSZ bytes of the argument list, space
    // separated; pr_fname the executable's base name (PRFNSZ).
    entry_.cmd_line_args_ = SplitString(info.pr_psargs, " ", KEEP_WHITESPACE,
                                        SPLIT_WANT_NONEMPTY);
    FilePath exe;
    if (ReadSymbolicLink(FilePath(base + "/path/a.out"), &exe)) {
      entry_.exe_file_ = exe.BaseName().value();
    } else {
      entry_.exe_file_ = info.pr_fname;
    }
    return true;
  }
  return false;
}

bool NamedProcessIterator::IncludeEntry() {
  if (executable_name_ != entry().exe_file()) {
    return false;
  }
  return ProcessIterator::IncludeEntry();
}

}  // namespace base
