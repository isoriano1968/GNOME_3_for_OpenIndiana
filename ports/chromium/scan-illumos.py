"""Scan Chromium sources for code illumos will not compile, before the build
gets there. Evaluates #if/#elif with the illumos view (IS_SOLARIS, IS_POSIX,
__sun true; Linux, BSD, Apple, Windows, Android, Fuchsia false; anything
else undecided) and reports, on active or undecided lines:
  - <...> system includes that illumos' /usr/include does not have,
  - Linux/BSD-only identifiers that illumos' headers do not declare.

usage: scan-illumos.py TREE OI_INCLUDE [FILE_LIST]
FILE_LIST: paths relative to TREE (default: every C/C++ file in TREE).
Output: "path:line: [A|?] message"; A = active on illumos, ? = undecided.
"""
import os
import re
import sys

tree, inc = sys.argv[1], sys.argv[2]

TRUE = {"__sun", "__sun__", "__unix__", "__unix", "__ELF__", "__clang__",
        "__GNUC__", "__x86_64__", "__amd64__", "__LP64__", "_LP64",
        "IS_SOLARIS", "IS_POSIX"}
FALSE = {"__linux__", "__linux", "linux", "__FreeBSD__", "__OpenBSD__",
         "__NetBSD__", "__DragonFly__", "__APPLE__", "__MACH__", "_WIN32",
         "_WIN64", "_MSC_VER", "__ANDROID__", "__Fuchsia__", "__GLIBC__",
         "__EMSCRIPTEN__", "__native_client__", "__MINGW32__", "__CYGWIN__",
         "__aarch64__", "__arm__", "__i386__", "_M_IX86", "_M_X64",
         "__riscv", "__mips__", "__powerpc64__", "__s390x__", "__loongarch64",
         "__BIONIC__", "__UCLIBC__", "__QNX__", "__HAIKU__", "_AIX",
         "__ZOS__", "__wasm__"}
FALSE_IS = {"LINUX", "CHROMEOS", "BSD", "FREEBSD", "OPENBSD", "NETBSD",
            "APPLE", "MAC", "IOS", "WIN", "ANDROID", "FUCHSIA", "NACL", "AIX",
            "ASMJS", "CHROMEOS_ASH", "CHROMEOS_LACROS", "CHROMEOS_DEVICE",
            "IOS_TVOS", "TVOS", "WATCHOS", "QNX", "ZOS", "DESKTOP_ANDROID",
            "ANDROID_DESKTOP", "IOS_MACCATALYST", "VISIONOS"}

# Header names illumos has: every suffix path of every file in /usr/include.
have_hdr = set()
for d, _, fs in os.walk(inc):
    rel = os.path.relpath(d, inc)
    parts = [] if rel == "." else rel.split(os.sep)
    for f in fs:
        p = parts + [f]
        for i in range(len(p)):
            have_hdr.add("/".join(p[i:]))

IDENTS = ["SO_REUSEPORT", "HOST_NAME_MAX", "pthread_getattr_np", "gettid",
          "prctl", "SO_PEERCRED", "getpeereid", "tm_gmtoff", "tm_zone",
          "d_type", "ip_mreqn", "sched_getaffinity", "CLOCK_BOOTTIME",
          "CLOCK_MONOTONIC_RAW", "MAP_POPULATE", "O_PATH", "MADV_DONTDUMP",
          "MADV_REMOVE", "MADV_DONTFORK", "epoll_create1", "epoll_wait",
          "inotify_init", "inotify_add_watch", "eventfd", "timerfd_create",
          "statfs", "fstatfs", "sysinfo", "__libc_stack_end",
          "program_invocation_short_name", "malloc_usable_size", "mallinfo",
          "secure_getenv", "getauxval", "PR_SET_NAME", "PR_SET_DUMPABLE",
          "AT_EMPTY_PATH", "O_TMPFILE", "renameat2", "copy_file_range",
          "splice", "MSG_CMSG_CLOEXEC", "SCM_CREDENTIALS", "ifr_ifindex",
          "SIOCGIFINDEX", "IFF_LOWER_UP", "RTM_NEWADDR", "NETLINK_ROUTE",
          "AF_NETLINK", "AF_PACKET", "TCP_USER_TIMEOUT", "TCP_FASTOPEN_CONNECT",
          "SO_BINDTODEVICE", "SO_PRIORITY", "IP_RECVERR", "IP_MTU_DISCOVER",
          "IPV6_MTU_DISCOVER", "pthread_setname_np", "pthread_attr_get_np",
          "pthread_set_name_np", "pthread_getname_np", "sysctl", "sysctlbyname",
          "kqueue", "kevent", "getprogname", "mempcpy", "SO_NOSIGPIPE",
          "MSG_NOSIGNAL", "KERN_PROC", "sysctlnametomib", "procctl",
          "issetugid", "getentropy", "elf_aux_info", "cap_enter", "MAXHOSTNAMELEN", "SYS_gettid",
          "__NR_", "syscall", "ucred", "XATTR_CREATE", "setxattr",
          "getxattr", "fsetxattr", "lgetxattr", "memfd_create", "MFD_CLOEXEC",
          "F_ADD_SEALS", "sendmmsg", "recvmmsg", "UDP_SEGMENT", "UDP_GRO",
          "IP_PMTUDISC_DO", "SOL_UDP", "SIOCGIWNAME", "getmntent",
          "setmntent", "MNTOPT_RO", "posix_fadvise", "fallocate",
          "sync_file_range", "ppoll", "mremap", "MREMAP_MAYMOVE",
          "IN_CLOSE_WRITE", "pipe2", "accept4", "dup3", "SOCK_CLOEXEC",
          "strerror_r", "basename", "qsort_r", "strchrnul", "rawmemchr",
          "mempcpy", "explicit_bzero", "reallocarray", "arc4random",
          "MAP_NORESERVE", "MAP_STACK", "MAP_GROWSDOWN", "SIGRTMIN",
          "sched_setaffinity", "cpu_set_t", "CPU_SET", "ioprio_set",
          "setresuid", "setresgid", "getresuid", "capget", "unshare",
          "clone", "CLONE_NEWUSER", "pivot_root", "__WALL", "WEXITED"]
IDENT_RE = re.compile(r"(?<![\w.>])(" + "|".join(map(re.escape, IDENTS)) + r")(?!\w)")

# Which identifiers illumos' own (libc, kernel) headers mention; headers of
# other libraries (boost, libevent, ...) do not count.
SYSDIRS = {".", "sys", "net", "netinet", "arpa", "iso", "inet", "vm", "rpc"}
hdr_text_ids = set()
pat = re.compile(r"\b(" + "|".join(map(re.escape, IDENTS)) + r")\b")
for d, _, fs in os.walk(inc):
    if os.path.relpath(d, inc) not in SYSDIRS:
        continue
    for f in fs:
        try:
            for m in pat.finditer(open(os.path.join(d, f), errors="replace").read()):
                hdr_text_ids.add(m.group(1))
        except OSError:
            pass
missing_ids = [i for i in IDENTS if i not in hdr_text_ids and i != "__NR_"] + ["__NR_"]
MISS_RE = re.compile(r"(?<![\w.>:])(" + "|".join(map(re.escape, missing_ids)) + r")(?!\w)")


class U:  # undecided
    pass


UNDEC = U()


def tri_not(a):
    return UNDEC if a is UNDEC else (not a)


def tri_and(a, b):
    if a is False or b is False:
        return False
    if a is UNDEC or b is UNDEC:
        return UNDEC
    return True


def tri_or(a, b):
    if a is True or b is True:
        return True
    if a is UNDEC or b is UNDEC:
        return UNDEC
    return False


TOK = re.compile(r"\s*(defined\s*\(\s*\w+\s*\)|defined\s+\w+|BUILDFLAG\s*\(\s*\w+\s*\)|"
                 r"&&|\|\||!=|==|>=|<=|[!()<>]|0x[0-9a-fA-F]+[uUlL]*|\d+[uUlL]*|\w+|.)")


def evaluate(expr):
    expr = re.sub(r"/\*.*?\*/", " ", expr)
    expr = expr.split("//")[0]
    toks = [t for t in TOK.findall(expr) if t.strip()]
    pos = [0]

    def peek():
        return toks[pos[0]] if pos[0] < len(toks) else None

    def nxt():
        t = peek()
        pos[0] += 1
        return t

    def atom():
        t = nxt()
        if t is None:
            return UNDEC
        if t == "!":
            return tri_not(atom())
        if t == "(":
            v = orx()
            if peek() == ")":
                nxt()
            return v
        m = re.match(r"defined\s*\(?\s*(\w+)", t)
        if m:
            n = m.group(1)
            return True if n in TRUE else False if n in FALSE else UNDEC
        m = re.match(r"BUILDFLAG\s*\(\s*(\w+)", t)
        if m:
            n = m.group(1)
            if n.startswith("IS_"):
                if n in TRUE:
                    return True
                if n[3:] in FALSE_IS:
                    return False
            return UNDEC
        if re.match(r"\d", t):
            try:
                return int(re.sub(r"[uUlL]+$", "", t), 0) != 0
            except ValueError:
                return UNDEC
        if t in TRUE:
            return True
        if t in FALSE:
            return False
        if peek() == "(":  # function-like macro call
            depth = 0
            while peek() is not None:
                x = nxt()
                depth += x == "("
                depth -= x == ")"
                if depth == 0:
                    break
        return UNDEC

    def cmp():
        v = atom()
        while peek() in ("==", "!=", ">=", "<=", "<", ">"):
            nxt()
            atom()
            v = UNDEC
        return v

    def andx():
        v = cmp()
        while peek() == "&&":
            nxt()
            v = tri_and(v, cmp())
        return v

    def orx():
        v = andx()
        while peek() == "||":
            nxt()
            v = tri_or(v, andx())
        return v

    try:
        return orx()
    except RecursionError:
        return UNDEC


def scan(rel, out):
    p = os.path.join(tree, rel)
    try:
        lines = open(p, errors="replace").read().split("\n")
    except OSError:
        return
    # stack of (parent_state, any_branch_taken_state, this_state)
    stack = []
    state = True
    in_comment = False
    i = 0
    while i < len(lines):
        line = lines[i]
        ln = i + 1
        while line.endswith("\\") and i + 1 < len(lines):
            i += 1
            line = line[:-1] + " " + lines[i]
        i += 1
        s = line.strip()
        if in_comment:
            if "*/" in s:
                in_comment = False
                s = s.split("*/", 1)[1].strip()
            else:
                continue
        if s.startswith("/*") and "*/" not in s:
            in_comment = True
            continue
        m = re.match(r"#\s*(if|ifdef|ifndef|elif|else|endif|include)\b(.*)", s)
        if m:
            kw, rest = m.group(1), m.group(2).strip()
            if kw in ("if", "ifdef", "ifndef"):
                if kw == "if":
                    c = evaluate(rest)
                else:
                    n = rest.split()[0] if rest else ""
                    c = True if n in TRUE else False if n in FALSE else UNDEC
                    if kw == "ifndef":
                        c = tri_not(c)
                stack.append((state, c))
                state = tri_and(state, c)
                continue
            if kw == "elif":
                if not stack:
                    continue
                parent, taken = stack[-1]
                c = tri_and(tri_not(taken), evaluate(rest))
                stack[-1] = (parent, tri_or(taken, c))
                state = tri_and(parent, c)
                continue
            if kw == "else":
                if not stack:
                    continue
                parent, taken = stack[-1]
                state = tri_and(parent, tri_not(taken))
                continue
            if kw == "endif":
                if stack:
                    state = stack.pop()[0]
                continue
            if kw == "include" and state is not False:
                mi = re.match(r"<([^>]+)>", rest)
                if mi:
                    h = mi.group(1)
                    if h.endswith(".h") and h not in have_hdr and \
                            not os.path.exists(os.path.join(tree, h)):
                        out.append("%s:%d: [%s] include <%s>" %
                                   (rel, ln, "A" if state is True else "?", h))
                continue
            continue
        if state is False or s.startswith("//") or s.startswith("#"):
            continue
        code = re.sub(r'"(\\.|[^"\\])*"', '""', s.split("//")[0])
        for mm in MISS_RE.finditer(code):
            out.append("%s:%d: [%s] %s" % (rel, ln, "A" if state is True else "?",
                                            mm.group(1)))


if len(sys.argv) > 3:
    files = [l.strip() for l in open(sys.argv[3]) if l.strip()]
else:
    files = []
    for d, _, fs in os.walk(tree):
        for f in fs:
            if f.endswith((".c", ".cc", ".cpp", ".h", ".hpp", ".inc", ".mm")):
                files.append(os.path.relpath(os.path.join(d, f), tree))
out = []
for f in sorted(files):
    scan(f, out)
print("illumos lacks:", " ".join(i for i in missing_ids), file=sys.stderr)
print("\n".join(out))
