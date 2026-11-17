"""Chromium sources on illumos (C/C++ side; GN files: illumos-gn.py, libc++:
libcxx-illumos.py). Edits the tree in argv[1]; originals as *.illumos-orig."""
import os
import shutil
import sys


def put(p, s, **kw):
    """Writes s to p only if it differs: unchanged files keep their mtime,
    so a rerun does not make ninja rebuild what depends on them."""
    try:
        if open(p, **kw).read() == s:
            return
    except FileNotFoundError:
        pass
    open(p, "w", **kw).write(s)

root = sys.argv[1]


def edit(rel, pairs):
    p = os.path.join(root, rel)
    if not os.path.exists(p + ".illumos-orig"):
        shutil.copy2(p, p + ".illumos-orig")
    s = open(p).read()
    for old, new in pairs:
        if new in s:
            continue
        if s.count(old) != 1:
            sys.exit("%s: found %d times: %r" % (rel, s.count(old), old[:70]))
        s = s.replace(old, new)
    put(p, s)


# Perfetto: illumos like the BSDs (LINUX for the POSIX paths, BSD to skip the
# Linux-only ones). No CLOCK_BOOTTIME / CLOCK_MONOTONIC_RAW on illumos.
edit("third_party/perfetto/include/perfetto/base/build_config.h", [
    ("""#else
#error OS not supported (see build_config.h)""", """#elif defined(__sun)
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_ANDROID() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_LINUX() 1
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_LINUX_BUT_NOT_QNX() 1
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_WIN() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_APPLE() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_MAC() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_IOS() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_WASM() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_FUCHSIA() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_NACL() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_QNX() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_APPLE_TVOS() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_FREEBSD() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_OPENBSD() 0
#define PERFETTO_BUILDFLAG_DEFINE_PERFETTO_OS_BSD() 1
#if !defined(CLOCK_BOOTTIME)
#define CLOCK_BOOTTIME CLOCK_MONOTONIC
#endif
#if !defined(CLOCK_MONOTONIC_RAW)
#define CLOCK_MONOTONIC_RAW CLOCK_MONOTONIC
#endif
#else
#error OS not supported (see build_config.h)"""),
])

# PartitionAlloc stack top: illumos has FreeBSD's pthread_attr_get_np().
edit("base/allocator/partition_allocator/src/partition_alloc/stack/stack.cc", [
    ("#elif PA_BUILDFLAG(IS_FREEBSD)\n\nvoid* GetStackTop() {",
     "#elif PA_BUILDFLAG(IS_FREEBSD) || defined(__sun)\n\nvoid* GetStackTop() {"),
])
# Perfetto: pthread_t is an integer on illumos (a pointer on the BSDs).
edit("third_party/perfetto/include/perfetto/base/thread_utils.h", [
    ("return reinterpret_cast<uint64_t>(pthread_self());",
     "return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(\n      (void*)(uintptr_t)pthread_self()));"),
])

# Perfetto: the FreeBSD patches exclude Linux-only parts with
# !PERFETTO_OS_FREEBSD; illumos needs the same exclusions.
import re
for base in ("third_party/perfetto/src", "third_party/perfetto/include"):
    for dp, dn, fn in os.walk(os.path.join(root, base)):
        for f in fn:
            if not f.endswith((".h", ".cc")):
                continue
            p = os.path.join(dp, f)
            s = open(p, errors="surrogateescape").read()
            if "!PERFETTO_BUILDFLAG(PERFETTO_OS_FREEBSD)" not in s or "!defined(__sun))" in s:
                continue
            if not os.path.exists(p + ".illumos-orig"):
                shutil.copy2(p, p + ".illumos-orig")
            s = s.replace("!PERFETTO_BUILDFLAG(PERFETTO_OS_FREEBSD)",
                          "(!PERFETTO_BUILDFLAG(PERFETTO_OS_FREEBSD) && !defined(__sun))")
            put(p, s, errors="surrogateescape")

# PartitionAlloc test support: <inttypes.h> for SCNxPTR.
edit("base/allocator/partition_allocator/src/partition_alloc/partition_alloc_base/debug/proc_maps_linux.cc", [
    ("    PA_BUILDFLAG(IS_ANDROID) || PA_BUILDFLAG(IS_BSD)\n#include <inttypes.h>",
     "    PA_BUILDFLAG(IS_ANDROID) || PA_BUILDFLAG(IS_BSD) || defined(__sun)\n#include <inttypes.h>"),
])
# fontconfig's config (FreeBSD-patched): illumos has fstatvfs, but no
# fstatfs, struct statfs or dirent d_type.
p = os.path.join(root, "third_party/fontconfig/include/meson-config.h")
s = open(p).read()
if "defined(__sun)" not in s:
    if not os.path.exists(p + ".illumos-orig"):
        shutil.copy2(p, p + ".illumos-orig")
    s += """
#if defined(__sun)
#undef HAVE_FSTATFS
#undef HAVE_STRUCT_DIRENT_D_TYPE
#undef HAVE_STRUCT_STATFS_F_FLAGS
#undef HAVE_SYS_MOUNT_H
#endif
"""
    put(p, s)
# The running executable's path: illumos has /proc/self/path/a.out, not
# Linux's /proc/self/exe.
edit("third_party/test_fonts/fontconfig/fontconfig_util_linux.cc", [
    ('auto count = readlink("/proc/self/exe", buf, PATH_MAX);',
     '#if defined(__sun)\n  auto count = readlink("/proc/self/path/a.out", buf, PATH_MAX);\n#else\n'
     '  auto count = readlink("/proc/self/exe", buf, PATH_MAX);\n#endif'),
])


# New illumos sources (ports/chromium/files/<tree path>), copied in.
import filecmp

files = os.path.join(os.path.dirname(os.path.abspath(__file__)), "files")
for dp, dn, fn in os.walk(files):
    for f in fn:
        src = os.path.join(dp, f)
        dst = os.path.join(root, os.path.relpath(src, files))
        if not os.path.exists(dst) or not filecmp.cmp(src, dst, shallow=False):
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copy2(src, dst)


PLAIN_BSD_LIKE = {"base/process/process_metrics.h"}


def bsd_like(rel):
    """In rel, BUILDFLAG(IS_BSD) (not negated) also covers illumos: FreeBSD's
    patches use it for "a non-Linux Unix with the same API set"."""
    p = os.path.join(root, rel)
    s = open(p).read()
    if "BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS)" in s:
        return
    if not os.path.exists(p + ".illumos-orig"):
        shutil.copy2(p, p + ".illumos-orig")
    if rel in PLAIN_BSD_LIKE:  # applied before the parenthesized form
        s = re.sub(r"(?<!!)BUILDFLAG\(IS_BSD\)",
                   "BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS)", s)
    else:
        s = s.replace("BUILDFLAG(IS_BSD)",
                      "(BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS))")
    put(p, s)


bsd_like("base/process/process_metrics.h")
for rel in ("base/debug/stack_trace_posix.cc",
            "base/memory/platform_shared_memory_region.h",
            "base/posix/unix_domain_socket.cc",
            "base/time/time_now_posix.cc",
            "base/memory/platform_shared_memory_region_posix.cc",
            "base/synchronization/cancelable_event.h",
            "base/threading/platform_thread_metrics.h",
            "base/process/process_unittest.cc",
            "base/task/thread_pool/environment_config_unittest.cc",
            "base/threading/platform_thread_internal_posix.cc"):
    bsd_like(rel)

edit("base/debug/elf_reader.cc", [
    ("#include <elf.h>\n", "#include <elf.h>\n#if defined(__sun)\n#include <sys/link.h>  // Elf32_Dyn, Elf64_Dyn\n#endif\n"),
])
edit("base/linux_util.cc", [
    ("#include <iomanip>\n", "#include <iomanip>\n#include <sstream>\n"),
    ('#include "base/files/scoped_file.h"\n', '#include "base/files/scoped_file.h"\n#include "base/logging.h"\n'),
])
edit("base/process/memory.h", [
    ("    BUILDFLAG(IS_AIX)\n// The maximum allowed value for the OOM score.",
     "    BUILDFLAG(IS_AIX) || BUILDFLAG(IS_SOLARIS)\n// The maximum allowed value for the OOM score."),
])
edit("base/posix/can_lower_nice_to.cc", [
    ("  struct rlimit rlim;\n  if (getrlimit(RLIMIT_NICE, &rlim) != 0) {",
     "#if defined(__sun)\n  // illumos has no RLIMIT_NICE: only root may lower niceness.\n  return false;\n#else\n"
     "  struct rlimit rlim;\n  if (getrlimit(RLIMIT_NICE, &rlim) != 0) {"),
    ("  return nice_value >= lowest_nice_allowed;\n}",
     "  return nice_value >= lowest_nice_allowed;\n#endif\n}"),
])
# illumos dladdr() takes a non-const void*.
edit("base/profiler/module_cache_posix.cc", [
    ("if (!dladdr(reinterpret_cast<const void*>(address), &info)) {",
     "if (!dladdr(const_cast<void*>(reinterpret_cast<const void*>(address)), &info)) {"),
])
edit("base/profiler/stack_base_address_posix.cc", [
    ("#if BUILDFLAG(IS_FREEBSD)\n  int result;\n  pthread_attr_init(&attr);",
     "#if BUILDFLAG(IS_FREEBSD) || BUILDFLAG(IS_SOLARIS)\n  int result;\n  pthread_attr_init(&attr);"),
])
# pthread_t is unsigned int on illumos.
edit("base/threading/platform_thread_posix.cc", [
    ("#elif BUILDFLAG(IS_SOLARIS) || BUILDFLAG(IS_QNX)\n  return PlatformThreadId(pthread_self());",
     "#elif BUILDFLAG(IS_SOLARIS) || BUILDFLAG(IS_QNX)\n  return PlatformThreadId(static_cast<pid_t>(pthread_self()));"),
])
# illumos mincore() has the AIX signature (caddr_t, size_t, char*).
edit("base/trace_event/process_memory_dump.cc", [
    ("#if BUILDFLAG(IS_AIX)\n          mincore(reinterpret_cast<char*>(chunk_start)",
     "#if BUILDFLAG(IS_AIX) || BUILDFLAG(IS_SOLARIS)\n          mincore(reinterpret_cast<char*>(chunk_start)"),
])
# Perfetto's BSD thread id is uint64_t; base's is a signed int.
edit("base/tracing/perfetto_platform.cc", [
    ("  return base::strict_cast<perfetto::base::PlatformThreadId>(\n      base::PlatformThread::CurrentId().raw());",
     "  return base::checked_cast<perfetto::base::PlatformThreadId>(\n      base::PlatformThread::CurrentId().raw());"),
])
# Process: the BSD stubs for priority and creation time, but not their kqueue
# (illumos has no <sys/event.h>).
p = os.path.join(root, "base/process/process_posix.cc")
s = open(p).read()
if "IS_SOLARIS" not in s:
    if not os.path.exists(p + ".illumos-orig"):
        shutil.copy2(p, p + ".illumos-orig")
    for old, new, n in [
        ("// avoid pledge(2) violation\n#if BUILDFLAG(IS_BSD)",
         "// avoid pledge(2) violation\n#if BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS)", 1),
        ("#if !BUILDFLAG(IS_BSD)\n", "#if !BUILDFLAG(IS_BSD) && !BUILDFLAG(IS_SOLARIS)\n", 2),
        ("#if BUILDFLAG(IS_BSD)\nProcess::Priority Process::GetPriority",
         "#if BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS)\nProcess::Priority Process::GetPriority", 1),
    ]:
        assert s.count(old) == n, (old, s.count(old))
        s = s.replace(old, new)
    put(p, s)
# The crash address: illumos fills in si_addr, as FreeBSD does.
edit("base/logging_unittest.cc", [
    ("#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_FREEBSD)\n  crash_addr = reinterpret_cast<uintptr_t>(info->si_addr);",
     "#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_FREEBSD) || BUILDFLAG(IS_SOLARIS)\n  crash_addr = reinterpret_cast<uintptr_t>(info->si_addr);"),
])
# Thread priorities: the BSD stubs, without <pthread_np.h> (illumos has
# pthread_setname_np in <pthread.h>).
p = os.path.join(root, "base/threading/platform_thread_posix.cc")
s = open(p).read()
if "BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS)" not in s:
    if not os.path.exists(p + ".illumos-orig"):
        shutil.copy2(p, p + ".illumos-orig")
    s = s.replace("#if BUILDFLAG(IS_BSD)\n#include <pthread_np.h>", "#if BUILDFLAG(IS_BSD_NP_PLACEHOLDER)\n#include <pthread_np.h>")
    s = s.replace("BUILDFLAG(IS_BSD)", "(BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS))")
    s = s.replace("BUILDFLAG(IS_BSD_NP_PLACEHOLDER)", "BUILDFLAG(IS_BSD)")
    put(p, s)

# illumos libc has the glibc-compatible backtrace() in <execinfo.h>.
edit("base/debug/stack_trace_posix.cc", [
    ("#if BUILDFLAG(IS_APPLE) || \\\n    (defined(__GLIBC__)",
     "#if BUILDFLAG(IS_APPLE) || defined(__sun) || \\\n    (defined(__GLIBC__)"),
])
edit("base/threading/platform_thread_metrics.cc", [
    ("#elif BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS) || \\",
     "#elif BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_SOLARIS) || \\"),
])
# ffmpeg: Chromium ships one pregenerated config per OS/CPU. illumos starts
# from Linux x64 with the Linux-only features off (FreeBSD's port runs
# ffmpeg's configure instead; that would be the thorough way).
src = os.path.join(root, "third_party/ffmpeg/chromium/config/Chromium/linux/x64")
dst = os.path.join(root, "third_party/ffmpeg/chromium/config/Chromium/solaris/x64")
if not os.path.exists(dst):
    shutil.copytree(src, dst)
    off = ["HAVE_ASM_TYPES_H", "HAVE_LINUX_PERF_EVENT_H", "HAVE_SYS_SOUNDCARD_H",
           "HAVE_GETAUXVAL", "HAVE_SCHED_GETAFFINITY",
           "HAVE_STRUCT_V4L2_FRMIVALENUM_DISCRETE"]
    for f, prefix in (("config.h", "#define "), ("config.asm", "%define ")):
        p = os.path.join(dst, f)
        s = open(p).read()
        for name in off:
            s = s.replace(prefix + name + " 1", prefix + name + " 0")
        put(p, s)

# Everywhere else FreeBSD's patches touched: illumos takes their IS_BSD
# branches too (base/ is done above, file by file). Exceptions, where the
# BSD branch uses BSD-only interfaces, are in CXX_BSD_KEEP.
def fbsd_patched_cxx():
    work = os.path.dirname(os.path.abspath(root))
    files = []
    for name in open(os.path.join(work, "fbsd-applied.txt")).read().split():
        if name.endswith((".gn", ".gni")):
            continue
        for line in open(os.path.join(work, "fbsd-patches", name), errors="replace"):
            if line.startswith("+++ "):
                f = line[4:].split("\t")[0].strip()
                files.append(f[2:] if f.startswith("b/") else f)
                break
    return files


# FreeBSD patches that did not apply as a whole (fbsd-fail.txt): they are
# made for Electron's tree. Their other hunks are applied here; the failing
# ones (listed) only touch Electron-only code. The IS_BSD pass below then
# covers them like the applied ones.
FBSD_PARTIAL = {
    # hunks 3-4: Electron's allow_new_privs block for zygote-less launches
    "patch-content_browser_child__process__launcher__helper__linux.cc":
        ("content/browser/child_process_launcher_helper_linux.cc", 2,
         "#include \"content/public/common/zygote/sandbox_support_linux.h\"\n#if !"),
}


def fbsd_partial():
    import subprocess
    work = os.path.dirname(os.path.abspath(root))
    files = []
    for name, (rel, nrej, probe) in FBSD_PARTIAL.items():
        files.append(rel)
        p = os.path.join(root, rel)
        if probe in open(p).read():
            continue
        if not os.path.exists(p + ".illumos-orig"):
            shutil.copy2(p, p + ".illumos-orig")
        r = subprocess.run(["gpatch", "-p0", "-N", "--no-backup-if-mismatch",
                            "-r", "-", "-i", os.path.join(work, "fbsd-patches", name)],
                           cwd=root, capture_output=True, text=True)
        if r.stdout.count(" FAILED at ") != nrej:
            sys.exit("%s: expected %d failed hunks:\n%s" % (name, nrej, r.stdout))
    return files


CXX_BSD_KEEP = {
    # stack bounds: FreeBSD's pthread_attr_get_np (below), no <pthread_np.h>
    "third_party/blink/renderer/platform/wtf/stack_util.cc",
}
for rel in fbsd_patched_cxx() + fbsd_partial():
    if rel.startswith("base/") or rel in CXX_BSD_KEEP:
        continue
    if not rel.endswith((".c", ".cc", ".cpp", ".h", ".hpp", ".mm", ".inc")):
        continue
    if os.path.exists(os.path.join(root, rel)):
        bsd_like(rel)

# nasm: FreeBSD's patch gave config-linux.h the BSD endian headers; illumos
# has <endian.h>.
edit("third_party/nasm/config/config-linux.h", [
    ("/* #undef HAVE_ENDIAN_H */", "#ifdef __sun\n#define HAVE_ENDIAN_H 1\n#endif"),
    ("#define HAVE_MACHINE_ENDIAN_H 1", "#ifndef __sun\n#define HAVE_MACHINE_ENDIAN_H 1\n#endif"),
    ("#define HAVE_SYS_ENDIAN_H 1", "#ifndef __sun\n#define HAVE_SYS_ENDIAN_H 1\n#endif"),
])
# Dawn: illumos like the BSDs (the Linux code paths, POSIX).
edit("third_party/dawn/src/utils/platform.h", [
    ("#elif defined(__OpenBSD__) || defined(__FreeBSD__)\n#define DAWN_PLATFORM_IS_LINUX 1",
     "#elif defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__sun)\n#define DAWN_PLATFORM_IS_LINUX 1"),
])
# libsync: no __BEGIN_DECLS in illumos' <sys/cdefs.h>.
edit("third_party/libsync/src/include/android/sync.h", [
    ("__BEGIN_DECLS", "#ifndef __BEGIN_DECLS\n#ifdef __cplusplus\n#define __BEGIN_DECLS extern \"C\" {\n#define __END_DECLS }\n#else\n#define __BEGIN_DECLS\n#define __END_DECLS\n#endif\n#endif\n__BEGIN_DECLS"),
])

# Node (web UI and DevTools build steps): the system node, as FreeBSD's port
# links its own into third_party/node/freebsd.
edit("third_party/node/node.py", [
    ("    'FreeBSD': ('freebsd', 'node-freebsd', 'bin', 'node'),\n",
     "    'FreeBSD': ('freebsd', 'node-freebsd', 'bin', 'node'),\n"
     "    'SunOS': ('solaris', 'node-solaris', 'bin', 'node'),\n"),
])
d = os.path.join(root, "third_party/node/solaris/node-solaris/bin")
os.makedirs(d, exist_ok=True)
if not os.path.lexists(os.path.join(d, "node")):
    os.symlink("/usr/bin/node", os.path.join(d, "node"))

# Peer credentials: illumos has getpeerucred(3C), not SO_PEERCRED/getpeereid.
edit("components/named_mojo_ipc_server/connection_info.h", [
    ("#include <sys/ucred.h>\n#include <sys/socket.h>\n#endif",
     "#if BUILDFLAG(IS_SOLARIS)\n#include <ucred.h>\n#else\n#include <sys/ucred.h>\n#endif\n#include <sys/socket.h>\n#endif"),
])
edit("components/named_mojo_ipc_server/named_mojo_server_endpoint_connector_linux.cc", [
    ("  auto info = std::make_unique<ConnectionInfo>();\n  socklen_t len = sizeof(info->credentials);",
     "  auto info = std::make_unique<ConnectionInfo>();\n#if BUILDFLAG(IS_SOLARIS)\n"
     "  ucred_t* peer = nullptr;\n  if (getpeerucred(connection_fd.get(), &peer) != 0) {\n"
     "    PLOG(ERROR) << \"getpeerucred failed.\";\n    return;\n  }\n"
     "  info->pid = ucred_getpid(peer);\n  ucred_free(peer);\n#else\n"
     "  socklen_t len = sizeof(info->credentials);"),
    ("#elif !BUILDFLAG(IS_OPENBSD)\n  info->pid = info->credentials.pid;\n#endif\n",
     "#elif !BUILDFLAG(IS_OPENBSD)\n  info->pid = info->credentials.pid;\n#endif\n#endif  // BUILDFLAG(IS_SOLARIS)\n"),
])
edit("mojo/public/cpp/platform/socket_utils_posix.cc", [
    ("  *peer_euid = socket_euid;\n  return true;\n#else\n  struct ucred cred;",
     "  *peer_euid = socket_euid;\n  return true;\n#elif defined(__sun)\n"
     "  ucred_t* cred = nullptr;\n  if (getpeerucred(fd, &cred) != 0) {\n"
     "    PLOG(ERROR) << \"getpeerucred \" << fd;\n    return false;\n  }\n"
     "  *peer_euid = ucred_geteuid(cred);\n  ucred_free(cred);\n  return true;\n"
     "#else\n  struct ucred cred;"),
    ('#include "mojo/public/cpp/platform/socket_utils_posix.h"\n',
     '#include "mojo/public/cpp/platform/socket_utils_posix.h"\n\n#if defined(__sun)\n#include <ucred.h>\n#endif\n'),
])
# No HOST_NAME_MAX on illumos (MAXHOSTNAMELEN is 256).
edit("components/policy/core/common/cloud/cloud_policy_util.cc", [
    ("const int kMinimumVersionForExtensionInstallPolicy = 146;",
     "#if defined(__sun) && !defined(HOST_NAME_MAX)\n#define HOST_NAME_MAX 256\n#endif\n\n"
     "const int kMinimumVersionForExtensionInstallPolicy = 146;"),
])
# illumos' struct tm has no tm_gmtoff / tm_zone; keep the pickle layout.
edit("sandbox/linux/services/libc_interceptor.cc", [
    ("  output->tm_gmtoff = result;\n",
     "#if !defined(__sun)  // no tm_gmtoff / tm_zone in illumos' struct tm\n  output->tm_gmtoff = result;\n#endif\n"),
    ("    output->tm_zone = timezone_out;\n",
     "#if !defined(__sun)\n    output->tm_zone = timezone_out;\n#endif\n"),
    ("    output->tm_zone = (char *)ret_pair.first->c_str();\n",
     "#if !defined(__sun)\n    output->tm_zone = (char *)ret_pair.first->c_str();\n#else\n    (void)ret_pair;\n#endif\n"),
    ("  pickle->WriteInt(time.tm_gmtoff);\n  pickle->WriteString(time.tm_zone);\n",
     "#if defined(__sun)\n  pickle->WriteInt(0);\n  pickle->WriteString(\"\");\n#else\n"
     "  pickle->WriteInt(time.tm_gmtoff);\n  pickle->WriteString(time.tm_zone);\n#endif\n"),
])
# No d_type in illumos' dirent: ask lstat.
edit("sandbox/linux/services/proc_util.cc", [
    ("    if (stat_res == -1 && errno == ESTALE && de->d_type == DT_LNK &&",
     "#if defined(__sun)\n    struct stat ls;\n    const bool is_link =\n"
     "        fstatat(proc_self_fd, de->d_name, &ls, AT_SYMLINK_NOFOLLOW) == 0 &&\n"
     "        S_ISLNK(ls.st_mode);\n#else\n    const bool is_link = de->d_type == DT_LNK;\n#endif\n"
     "    if (stat_res == -1 && errno == ESTALE && is_link &&"),
])
# illumos' <sys/mman.h> declares madvise(void*, size_t, int) itself.
edit("v8/src/base/platform/platform-posix.cc", [
    ("#if defined(V8_OS_SOLARIS)\n#if (defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE > 2) || defined(__EXTENSIONS__)\nextern \"C\" int madvise(caddr_t, size_t, int);",
     "#if defined(V8_OS_SOLARIS) && !defined(__sun)\n#if (defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE > 2) || defined(__EXTENSIONS__)\nextern \"C\" int madvise(caddr_t, size_t, int);"),
])
# WebRTC: illumos is WEBRTC_BSD for the code paths, but has <endian.h>.
edit("third_party/webrtc/rtc_base/byte_order.h", [
    ("#elif defined(WEBRTC_BSD)\n#include <sys/endian.h>",
     "#elif defined(WEBRTC_BSD) && !defined(__sun)\n#include <sys/endian.h>"),
])


def freebsd_like(rel):
    """In rel, BUILDFLAG(IS_FREEBSD) also covers illumos."""
    p = os.path.join(root, rel)
    s = open(p).read()
    if "BUILDFLAG(IS_FREEBSD) || BUILDFLAG(IS_SOLARIS))" in s:
        return
    if not os.path.exists(p + ".illumos-orig"):
        shutil.copy2(p, p + ".illumos-orig")
    s = s.replace("BUILDFLAG(IS_FREEBSD)", "(BUILDFLAG(IS_FREEBSD) || BUILDFLAG(IS_SOLARIS))")
    put(p, s)


# FreeBSD's sandbox policy, X11 (evdev) key codes, TCP keepalive
# (TCP_KEEPIDLE/TCP_KEEPINTVL), res_getservers(): as on FreeBSD.
for rel in ("sandbox/policy/sandbox.h",
            "ui/events/keycodes/dom/keycode_converter.cc",
            "ui/events/keycodes/dom/keycode_converter.h",
            "net/socket/tcp_socket_posix.cc",
            "net/dns/public/resolv_reader.cc",
            "third_party/blink/renderer/platform/wtf/stack_util.cc"):
    freebsd_like(rel)
bsd_like("base/files/drive_info.h")
bsd_like("base/files/drive_info_posix.cc")

edit("media/base/media_switches.cc", [
    ("#elif BUILDFLAG(IS_FREEBSD)\n        AudioBackend::kAuto,\n#endif\n        &kAudioBackendOptions};",
     "#elif BUILDFLAG(IS_FREEBSD) || BUILDFLAG(IS_SOLARIS)\n        AudioBackend::kAuto,\n#endif\n        &kAudioBackendOptions};"),
])
edit("components/update_client/update_query_params.cc", [
    ('#elif defined(OS_FREEBSD)\n    "freebsd";\n',
     '#elif defined(OS_FREEBSD)\n    "freebsd";\n#elif BUILDFLAG(IS_SOLARIS)\n    "solaris";\n'),
])
# Policy templates: illumos gets the Linux policies, as the BSDs do.
p = os.path.join(root, "components/policy/tools/generate_policy_source.py")
s = open(p).read()
if "'solaris'" not in s:
    if not os.path.exists(p + ".illumos-orig"):
        shutil.copy2(p, p + ".illumos-orig")
    assert s.count("'openbsd', 'freebsd']") == 2, s.count("'openbsd', 'freebsd']")
    s = s.replace("'openbsd', 'freebsd']", "'openbsd', 'freebsd', 'solaris']")
    put(p, s)
# ANGLE: illumos takes the BSD (Linux-like) paths.
edit("third_party/angle/src/common/platform.h", [
    ("#elif defined(__NetBSD__) ||              \\\n    defined(__DragonFly__) || defined(__sun) ||",
     "#elif defined(__sun)\n#    define ANGLE_PLATFORM_SOLARIS 1\n#    define ANGLE_PLATFORM_POSIX 1\n#    define ANGLE_PLATFORM_BSD 1\n"
     "#elif defined(__NetBSD__) ||              \\\n    defined(__DragonFly__) || defined(__sun) ||"),
])
# USB: no libusb-1.0 / usbfs on illumos yet.
edit("services/device/usb/usb_service.cc", [
    ("#elif (BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS))\n  return base::WrapUnique(new UsbServiceImpl());",
     "#elif BUILDFLAG(IS_BSD)\n  return base::WrapUnique(new UsbServiceImpl());"),
])
# Cameras: V4L2 on usbvc(4D) through the BSD branches (illumos-gn.py adds
# <linux/videodev2.h>).
# v8: the out-of-bounds signal (the trap handler itself stays off: not in
# V8_TRAP_HANDLER_SUPPORTED for illumos).
edit("v8/src/trap-handler/handler-inside-posix.h", [
    ("#if V8_OS_LINUX || V8_OS_FREEBSD || V8_OS_OPENBSD\nconstexpr int kOobSignal = SIGSEGV;",
     "#if V8_OS_LINUX || V8_OS_FREEBSD || V8_OS_OPENBSD || V8_OS_SOLARIS\nconstexpr int kOobSignal = SIGSEGV;"),
])
# IPv6 source address info: illumos' getifaddrs() has the address flags
# (IFF_DEPRECATED) and no sa_len; no <netinet6/in6_var.h>.
edit("net/dns/address_sorter_posix.cc", [
    ("#else\n#include <netinet/in_var.h>\n#include <netinet6/in6_var.h>\n#endif  // BUILDFLAG(IS_IOS)",
     "#elif !BUILDFLAG(IS_SOLARIS)\n#include <netinet/in_var.h>\n#include <netinet6/in6_var.h>\n#endif  // BUILDFLAG(IS_IOS)"),
    ("#elif BUILDFLAG(IS_APPLE) || (BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS))\n  // It's not clear we will receive notification when deprecated flag changes.",
     """#elif BUILDFLAG(IS_SOLARIS)
  struct ifaddrs* addrs;
  if (getifaddrs(&addrs) < 0) {
    LOG(WARNING) << "getifaddrs failed";
    return;
  }
  for (struct ifaddrs* ifa = addrs; ifa != nullptr; ifa = ifa->ifa_next) {
    if (!ifa->ifa_addr) {
      continue;
    }
    socklen_t len;
    if (ifa->ifa_addr->sa_family == AF_INET6) {
      len = sizeof(struct sockaddr_in6);
    } else if (ifa->ifa_addr->sa_family == AF_INET) {
      len = sizeof(struct sockaddr_in);
    } else {
      continue;
    }
    IPEndPoint src;
    if (!src.FromSockAddr(ifa->ifa_addr, len)) {
      continue;
    }
    SourceAddressInfo& info = source_map_[src.address()];
    info.native = info.home = false;
    info.deprecated = (ifa->ifa_flags & IFF_DEPRECATED) != 0;
    if (ifa->ifa_netmask) {
      IPEndPoint netmask;
      if (netmask.FromSockAddr(ifa->ifa_netmask, len)) {
        info.prefix_length = MaskPrefixLength(netmask.address());
      }
    }
    FillPolicy(src.address(), &info);
  }
  freeifaddrs(addrs);
#elif BUILDFLAG(IS_APPLE) || (BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS))
  // It's not clear we will receive notification when deprecated flag changes."""),
])
# IPv4 multicast: no ip_mreqn on illumos. IP_MULTICAST_IF takes the
# interface's address; membership goes through MCAST_JOIN/LEAVE_GROUP
# (RFC 3678), which take the interface index.
edit("net/socket/udp_socket_posix.cc", [
    ("#include <sys/socket.h>\n", "#include <sys/socket.h>\n#if BUILDFLAG(IS_SOLARIS)\n#include <sys/sockio.h>\n#endif\n"),
    ("""        ip_mreqn mreq = {};
        mreq.imr_ifindex = multicast_interface_;
        mreq.imr_address.s_addr = htonl(INADDR_ANY);
        int rv = setsockopt(socket_, IPPROTO_IP, IP_MULTICAST_IF,
                            reinterpret_cast<const char*>(&mreq), sizeof(mreq));""",
     """#if BUILDFLAG(IS_SOLARIS)
        struct ifreq ifr = {};
        if (!if_indextoname(multicast_interface_, ifr.ifr_name)) {
          return MapSystemError(errno);
        }
        if (ioctl(socket_, SIOCGIFADDR, &ifr) < 0) {
          return MapSystemError(errno);
        }
        struct in_addr if_addr =
            reinterpret_cast<struct sockaddr_in*>(&ifr.ifr_addr)->sin_addr;
        int rv = setsockopt(socket_, IPPROTO_IP, IP_MULTICAST_IF,
                            reinterpret_cast<const char*>(&if_addr),
                            sizeof(if_addr));
#else
        ip_mreqn mreq = {};
        mreq.imr_ifindex = multicast_interface_;
        mreq.imr_address.s_addr = htonl(INADDR_ANY);
        int rv = setsockopt(socket_, IPPROTO_IP, IP_MULTICAST_IF,
                            reinterpret_cast<const char*>(&mreq), sizeof(mreq));
#endif"""),
    ("""      ip_mreqn mreq = {};
      mreq.imr_ifindex = multicast_interface_;
      mreq.imr_address.s_addr = htonl(INADDR_ANY);
      mreq.imr_multiaddr = ToInAddr(group_address);
      int rv = setsockopt(socket_, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                          &mreq, sizeof(mreq));""",
     """#if BUILDFLAG(IS_SOLARIS)
      group_req mreq = {};
      mreq.gr_interface = multicast_interface_;
      reinterpret_cast<sockaddr_in*>(&mreq.gr_group)->sin_family = AF_INET;
      reinterpret_cast<sockaddr_in*>(&mreq.gr_group)->sin_addr =
          ToInAddr(group_address);
      int rv = setsockopt(socket_, IPPROTO_IP, MCAST_JOIN_GROUP,
                          &mreq, sizeof(mreq));
#else
      ip_mreqn mreq = {};
      mreq.imr_ifindex = multicast_interface_;
      mreq.imr_address.s_addr = htonl(INADDR_ANY);
      mreq.imr_multiaddr = ToInAddr(group_address);
      int rv = setsockopt(socket_, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                          &mreq, sizeof(mreq));
#endif"""),
    ("""      ip_mreqn mreq = {};
      mreq.imr_ifindex = multicast_interface_;
      mreq.imr_address.s_addr = INADDR_ANY;
      mreq.imr_multiaddr = ToInAddr(group_address);
      int rv = setsockopt(socket_, IPPROTO_IP, IP_DROP_MEMBERSHIP,
                          &mreq, sizeof(mreq));""",
     """#if BUILDFLAG(IS_SOLARIS)
      group_req mreq = {};
      mreq.gr_interface = multicast_interface_;
      reinterpret_cast<sockaddr_in*>(&mreq.gr_group)->sin_family = AF_INET;
      reinterpret_cast<sockaddr_in*>(&mreq.gr_group)->sin_addr =
          ToInAddr(group_address);
      int rv = setsockopt(socket_, IPPROTO_IP, MCAST_LEAVE_GROUP,
                          &mreq, sizeof(mreq));
#else
      ip_mreqn mreq = {};
      mreq.imr_ifindex = multicast_interface_;
      mreq.imr_address.s_addr = INADDR_ANY;
      mreq.imr_multiaddr = ToInAddr(group_address);
      int rv = setsockopt(socket_, IPPROTO_IP, IP_DROP_MEMBERSHIP,
                          &mreq, sizeof(mreq));
#endif"""),
])
# Unix socket peer: getpeerucred(3C).
edit("net/socket/unix_domain_server_socket_posix.cc", [
    ("#include <sys/un.h>\n", "#include <sys/un.h>\n#if defined(__sun)\n#include <ucred.h>\n#endif\n"),
    ("""#else
  return getpeereid(
      socket, &credentials->user_id, &credentials->group_id) == 0;
#endif""",
     """#elif BUILDFLAG(IS_SOLARIS)
  ucred_t* cred = nullptr;
  if (getpeerucred(socket, &cred) != 0) {
    return false;
  }
  credentials->user_id = ucred_geteuid(cred);
  credentials->group_id = ucred_getegid(cred);
  ucred_free(cred);
  return true;
#else
  return getpeereid(
      socket, &credentials->user_id, &credentials->group_id) == 0;
#endif"""),
])
# WebRTC thread id: pthread_t is an unsigned int on illumos.
edit("third_party/webrtc/rtc_base/platform_thread_types.cc", [
    ("#elif defined(WEBRTC_BSD)\n  return reinterpret_cast<uint64_t>(pthread_self());",
     "#elif defined(__sun)\n  return static_cast<PlatformThreadId>(pthread_self());\n"
     "#elif defined(WEBRTC_BSD)\n  return reinterpret_cast<uint64_t>(pthread_self());"),
])
# Blink: the system gperf instead of the prebuilt Linux one (as FreeBSD).
g = os.path.join(root, "third_party/gperf/cipd/bin/gperf")
if not os.path.islink(g):
    if os.path.exists(g):
        os.rename(g, g + ".illumos-orig")
    os.symlink("/usr/bin/gperf", g)

# libsync: _IOW and friends are in <sys/ioccom.h> on illumos.
edit("third_party/libsync/src/sync.c", [
    ("#include <sys/ioctl.h>\n", "#include <sys/ioctl.h>\n#if defined(__sun)\n#include <sys/ioccom.h>\n#endif\n"),
])
# Field trial configs: a platform name for illumos.
edit("tools/variations/fieldtrial_to_struct.py", [
    ("    'openbsd',\n    'freebsd',\n]", "    'openbsd',\n    'freebsd',\n    'solaris',\n]"),
])

# X11 key codes: only four evdev constants come from <linux/input.h>.
edit("ui/events/keycodes/dom/keycode_converter.cc", [
    ("#include <linux/input.h>\n#endif",
     "#if BUILDFLAG(IS_SOLARIS)\n// illumos: no <linux/input.h>; the evdev limits used here.\n"
     "#define KEY_RESERVED 0\n#define KEY_PLAYCD 200\n#define KEY_PLAY 207\n#define KEY_MAX 0x2ff\n#else\n#include <linux/input.h>\n#endif\n#endif"),
])
# No SO_REUSEPORT on illumos (the later use is #ifdef SO_REUSEPORT already).
edit("net/socket/udp_socket_posix.cc", [
    ("#if BUILDFLAG(IS_APPLE) || (BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS))\n  // SO_REUSEPORT on OSX",
     "#if BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_BSD)\n  // SO_REUSEPORT on OSX"),
])
# illumos' in6_addr is a union with a 4-byte alignment member, so it has no
# unique object representation: copy into it with allow_nonunique_obj.
edit("net/base/ip_address_util.cc", [
    ("""  in6_addr ret;
  // This CHECKs size the span's size and the size of an in6_addr aren't the
  // same.
  base::byte_span_from_ref(ret).copy_from(span);""",
     """  in6_addr ret;
  // This CHECKs size the span's size and the size of an in6_addr aren't the
  // same.
#if defined(__sun)
  base::byte_span_from_ref(base::allow_nonunique_obj, ret).copy_from(span);
#else
  base::byte_span_from_ref(ret).copy_from(span);
#endif"""),
])
edit("components/webrtc/net_address_utils.cc", [
    ("    base::byte_span_from_ref(address).copy_from(ip_address.bytes().span());",
     """#if defined(__sun)
    base::byte_span_from_ref(base::allow_nonunique_obj, address)
        .copy_from(ip_address.bytes().span());
#else
    base::byte_span_from_ref(address).copy_from(ip_address.bytes().span());
#endif"""),
])

# DevTools: rollup 4 has no native build for sunos. Its WASM build of the
# same version (@rollup/wasm-node, pristine npm tarball next to the tree)
# provides the same parse/xxhash functions.
WASM_TGZ = os.path.join(os.path.dirname(os.path.abspath(root)),
                        "wasm-node-4.60.4.tgz")
WASM_SHA256 = "a70354216d534b0b7cba485954570eea539389459bdf1a4cf02c9514607c74e6"
rd = os.path.join(root, "third_party/devtools-frontend/src/node_modules/rollup/dist")
if not os.path.exists(os.path.join(rd, "wasm-node/bindings_wasm.js")):
    import hashlib
    import tarfile
    if not os.path.exists(WASM_TGZ):
        sys.exit("missing %s (https://registry.npmjs.org/@rollup/wasm-node/-/"
                 "wasm-node-4.60.4.tgz)" % WASM_TGZ)
    if hashlib.sha256(open(WASM_TGZ, "rb").read()).hexdigest() != WASM_SHA256:
        sys.exit("%s: sha256 mismatch" % WASM_TGZ)
    os.makedirs(os.path.join(rd, "wasm-node"), exist_ok=True)
    with tarfile.open(WASM_TGZ) as t:
        for m in t.getmembers():
            if m.isfile() and m.name.startswith("package/dist/wasm-node/"):
                f = t.extractfile(m)
                open(os.path.join(rd, "wasm-node", os.path.basename(m.name)),
                     "wb").write(f.read())
edit("third_party/devtools-frontend/src/node_modules/rollup/dist/native.js", [
    ("const { existsSync } = require('node:fs');\n",
     """if (require('node:process').platform === 'sunos') {
	// illumos: the WASM build of the same rollup version.
	const w = require('./wasm-node/bindings_wasm.js');
	module.exports.parse = w.parse;
	module.exports.parseAsync = async (code, allowReturnOutsideFunction, jsx, _signal) =>
		w.parse(code, allowReturnOutsideFunction, jsx);
	module.exports.xxhashBase64Url = w.xxhashBase64Url;
	module.exports.xxhashBase36 = w.xxhashBase36;
	module.exports.xxhashBase16 = w.xxhashBase16;
	return;
}
const { existsSync } = require('node:fs');
"""),
])

# Blink bindings: sunos uses buildtools/linux64 (the clang-format wrapper
# runs the system clang-format; gn there is ours).
edit("third_party/blink/renderer/bindings/scripts/bind_gen/style_format.py", [
    ('sys.platform.startswith(("linux","openbsd","freebsd"))',
     'sys.platform.startswith(("linux","openbsd","freebsd","sunos"))'),
])
# Sandbox: kVideoCapture (no sandbox for the camera service), as on the BSDs.
edit("sandbox/policy/mojom/sandbox.mojom", [
    ("  [EnableIf=is_freebsd]\n  kVideoCapture,\n",
     "  [EnableIf=is_freebsd]\n  kVideoCapture,\n\n  [EnableIf=is_solaris]\n  kVideoCapture,\n"),
])
# Sync device name: no HOST_NAME_MAX on illumos (256, its MAXHOSTNAMELEN).
edit("components/sync_device_info/local_device_info_util_linux.cc", [
    ("#if defined(__FreeBSD__)\n#include <sys/param.h>\n#define HOST_NAME_MAX MAXHOSTNAMELEN\n#endif",
     "#if defined(__FreeBSD__)\n#include <sys/param.h>\n#define HOST_NAME_MAX MAXHOSTNAMELEN\n#endif\n"
     "#if defined(__sun) && !defined(HOST_NAME_MAX)\n#define HOST_NAME_MAX 256\n#endif"),
])

# FreeBSD guards with raw macros (not BUILDFLAG), which the passes above
# don't see: the sandbox hook takes SandboxLinux from sandbox.h (the
# freebsd/ one), and there is no crashpad handler.
for rel in ("services/network/network_sandbox_hook_linux.h",
            "components/crash/core/app/chrome_crashpad_handler.cc"):
    edit(rel, [("#if defined(__OpenBSD__) || defined(__FreeBSD__)\n",
                "#if defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__sun)\n")])

# base/process: the Linux/BSD launch options (allow_new_privs etc., unused by
# launch_posix.cc outside Linux) and EnsureProcessGetsReaped (plain POSIX).
for rel in ("base/process/launch.h", "base/process/kill.h", "base/process/kill_posix.cc"):
    edit(rel, [("#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_BSD)\n",
                "#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_BSD) || \\\n"
                "    BUILDFLAG(IS_SOLARIS)\n")])
def edit_n(rel, old, new, n):
    """Replaces all n occurrences of old (done when new is already there)."""
    p = os.path.join(root, rel)
    s = open(p).read()
    if new in s:
        return
    if s.count(old) != n:
        sys.exit("%s: found %d times, expected %d: %r" % (rel, s.count(old), n, old[:70]))
    if not os.path.exists(p + ".illumos-orig"):
        shutil.copy2(p, p + ".illumos-orig")
    put(p, s.replace(old, new))


# Link (run 7): BSD branches whose implementation illumos does not build.
# Dawn on Vulkan images: Vulkan is off on illumos (illumos-gn.py leaves
# external_vk_image_dawn_representation.cc out).
edit_n("gpu/command_buffer/service/shared_image/external_vk_image_backing.cc",
       "#if (BUILDFLAG(IS_LINUX) || (BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS))) && BUILDFLAG(USE_DAWN)\n",
       "#if (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_BSD)) && BUILDFLAG(USE_DAWN)\n", 2)

# FreeBSD patches skipped whole (fbsd-fail.txt), the parts illumos needs.
# Not needed: dns_config_service_posix.cc (OpenBSD pledge), gtk_compat.cc
# (OI has the Linux sonames, libgtk-3.so.0 etc.), select_file_dialog.h
# (Electron's SetButtonLabel), os_crypt.h (gone in this version).
# File System Access: block /dev, /proc, /etc, ~/.config... as on Linux.
edit("chrome/browser/file_system_access/chrome_file_system_access_permission_context.cc", [
    ("#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)\n"
     "      // On Linux also block access to devices via /dev.",
     "#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID) || \\\n"
     "    BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS)\n"
     "      // On Linux also block access to devices via /dev."),
])
# Fonts: early fontconfig initialization, as on Linux.
edit("ui/gfx/font_util.cc", [
    ("#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)\n#include <fontconfig/fontconfig.h>",
     "#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_SOLARIS)\n"
     "#include <fontconfig/fontconfig.h>"),
    ("#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)\n  // Early initialize FontConfig.",
     "#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_SOLARIS)\n"
     "  // Early initialize FontConfig."),
])

# The part of FreeBSD's failed hunk 4 that plain Chromium has (FBSD_PARTIAL).
edit("content/browser/child_process_launcher_helper_linux.cc", [
    ("  } else {\n    DCHECK(GetZygoteForLaunch());\n",
     "  } else {\n#if !(BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS))\n"
     "    DCHECK(GetZygoteForLaunch());\n#endif\n"),
])
# No RLIMIT_NPROC on illumos: the process limit is unknown, as elsewhere.
edit("content/browser/renderer_host/render_process_host_impl.cc", [
    ("#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || (BUILDFLAG(IS_BSD) || BUILDFLAG(IS_SOLARIS))\n"
     "  struct rlimit limit;\n  if (getrlimit(RLIMIT_NPROC,",
     "#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_BSD)\n"
     "  struct rlimit limit;\n  if (getrlimit(RLIMIT_NPROC,"),
])
# Thread ids are 32-bit on illumos (64-bit on the BSDs, for which FreeBSD
# widened ns_tid); the call itself is NOTIMPLEMENTED there anyway.
edit("content/browser/child_thread_type_switcher_linux.cc", [
    ("  static_assert(sizeof(ns_tid) == sizeof(base::PlatformThreadId));\n",
     "#if !defined(__sun)\n"
     "  static_assert(sizeof(ns_tid) == sizeof(base::PlatformThreadId));\n"
     "#endif\n"),
    ("base::PlatformThreadId(ns_tid), thread_type));",
     "base::PlatformThreadId(static_cast<base::PlatformThreadId::UnderlyingType>(ns_tid)),\n"
     "                                thread_type));"),
])
# The audio backend flag: a description for illumos too.
edit("chrome/browser/flag_descriptions.h", [
    ('    "enumerate through the supported backends.";\n#endif\n',
     '    "enumerate through the supported backends.";\n#else\n'
     '    "Select the desired audio backend to use.";\n#endif\n'),
])
# The "profile in use" dialog: process_singleton_posix.cc calls it on the BSDs
# and illumos too.
edit("chrome/browser/process_singleton_posix.cc", [
    ('#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)\n#include "chrome/browser/ui/process_singleton_dialog_linux.h"',
     '#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_BSD) || \\\n'
     '    BUILDFLAG(IS_SOLARIS)\n#include "chrome/browser/ui/process_singleton_dialog_linux.h"'),
])

# PartitionAlloc: illumos reserves swap for every private anonymous mapping,
# even PROT_NONE ones (Linux does not), so reserving the 16/32 GiB pools fails
# with EAGAIN. Inaccessible reservations and decommits use MAP_NORESERVE, as
# V8's own platform-posix.cc does.
edit("base/allocator/partition_allocator/src/partition_alloc/page_allocator_internals_posix.h", [
    ("  int map_flags = MAP_ANONYMOUS | MAP_PRIVATE;\n",
     "  int map_flags = MAP_ANONYMOUS | MAP_PRIVATE;\n"
     "#if defined(__sun)\n"
     "  // illumos reserves swap even for PROT_NONE private mappings.\n"
     "  if (access_flag == PROT_NONE) {\n"
     "    map_flags |= MAP_NORESERVE;\n"
     "  }\n"
     "#endif\n"),
    ("  void* ret = mmap(ptr, length, PROT_NONE,\n"
     "                   MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE, fd, 0);\n",
     "#if defined(__sun)\n"
     "  void* ret = mmap(ptr, length, PROT_NONE,\n"
     "                   MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE | MAP_NORESERVE,\n"
     "                   fd, 0);\n"
     "#else\n"
     "  void* ret = mmap(ptr, length, PROT_NONE,\n"
     "                   MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE, fd, 0);\n"
     "#endif\n"),
])

# DevTools: third_party/esbuild/esbuild is a Linux binary. build-esbuild.sh
# builds the same version (0.25.1, the node module's) from the pristine Go
# module next to the tree; it replaces the prebuilt one.
ESBUILD = os.path.join(os.path.dirname(os.path.abspath(root)), "esbuild-0.25.1")
eb = os.path.join(root, "third_party/devtools-frontend/src/third_party/esbuild/esbuild")
if not os.path.exists(ESBUILD):
    sys.exit("missing %s (run build-esbuild.sh)" % ESBUILD)
if not os.path.exists(eb + ".illumos-orig"):
    shutil.copy2(eb, eb + ".illumos-orig")
shutil.copy2(ESBUILD, eb)

print("ok")
