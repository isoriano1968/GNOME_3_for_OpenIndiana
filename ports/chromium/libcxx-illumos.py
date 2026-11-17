"""libc++ (Chromium's third_party/libc++) on illumos. Upstream libc++ had
Solaris support until LLVM 17 and dropped it; these restore what Chromium
needs. Edits the Chromium tree in argv[1]; originals as *.illumos-orig."""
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

root = os.path.join(sys.argv[1], "third_party/libc++/src")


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


# <sys/ccompile.h> defines __sentinel(n) (an attribute macro); libc++ has
# classes named __sentinel. Treat it like min/max.
edit("include/__config", [
    ('''_Pragma("push_macro(\\"erase\\")")''',
     '''_Pragma("push_macro(\\"erase\\")") _Pragma("push_macro(\\"__sentinel\\")")'''),
    ('''_Pragma("pop_macro(\\"erase\\")")''',
     '''_Pragma("pop_macro(\\"erase\\")") _Pragma("pop_macro(\\"__sentinel\\")")'''),
])
edit("include/__undef_macros", [
    ("""#ifdef erase
#  undef erase
#endif
""", """#ifdef erase
#  undef erase
#endif

#ifdef __sentinel
#  undef __sentinel
#endif
"""),
])

# ctype masks: illumos <iso/ctype_iso.h>. _ISPRINT is 0x8000, so
# __regex_word takes a free bit above 16.
edit("include/__locale", [
    ("""#  elif defined(_AIX)
  typedef unsigned int mask;""", """#  elif defined(__sun__)
  typedef unsigned int mask;
  static const mask space        = _ISSPACE;
  static const mask print        = _ISPRINT;
  static const mask cntrl        = _ISCNTRL;
  static const mask upper        = _ISUPPER;
  static const mask lower        = _ISLOWER;
  static const mask alpha        = _ISALPHA;
  static const mask digit        = _ISDIGIT;
  static const mask punct        = _ISPUNCT;
  static const mask xdigit       = _ISXDIGIT;
  static const mask blank        = _ISBLANK;
  static const mask __regex_word = 0x10000;
#  elif defined(_AIX)
  typedef unsigned int mask;"""),
])
edit("src/locale.cpp", [
    ("""#  elif defined(_AIX)
  return (const unsigned int*)__lc_ctype_ptr->obj->mask;""",
     """#  elif defined(__sun__)
  return __ctype_mask;
#  elif defined(_AIX)
  return (const unsigned int*)__lc_ctype_ptr->obj->mask;"""),
])

# illumos <iso/stdlib_iso.h> already declares std::div(long, long) and, unless
# _CXX_ABS_FLOAT_DEFINED, the floating abs() overloads (for GCC/libstdc++).
_abs_guard = """#  if defined(__sun__) && !defined(_CXX_ABS_FLOAT_DEFINED)
#    define _CXX_ABS_FLOAT_DEFINED // libc++ provides these; see illumos <iso/stdlib_iso.h>
#  endif
"""
edit("include/stdlib.h", [
    ("#  if __has_include_next(<stdlib.h>)\n",
     _abs_guard + "#  if __has_include_next(<stdlib.h>)\n"),
    ("""#      if !defined(_LIBCPP_MSVCRT)
inline _LIBCPP_HIDE_FROM_ABI ldiv_t div(long __x, long __y) _NOEXCEPT { return ::ldiv(__x, __y); }""",
     """#      if !defined(_LIBCPP_MSVCRT)
#        if !defined(__sun__) // illumos <iso/stdlib_iso.h> has it
inline _LIBCPP_HIDE_FROM_ABI ldiv_t div(long __x, long __y) _NOEXCEPT { return ::ldiv(__x, __y); }
#        endif"""),
])
edit("include/math.h", [
    ("#    if __has_include_next(<math.h>)\n",
     _abs_guard.replace("#  ", "#    ", 1).replace("#    define", "#      define").replace("#  endif", "#    endif")
     + "#    if __has_include_next(<math.h>)\n"),
])
# illumos <iso/math_iso.h> defines, in std, inline float and long double
# overloads of the C90 math functions (no guard macro). libc++'s own make the
# calls ambiguous: keep illumos's on illumos, and make them global in math.h
# (illumos' <math.h> does not hoist them).
import re


C90 = ["acos", "asin", "atan", "atan2", "ceil", "cos", "cosh", "exp", "fabs",
       "floor", "fmod", "frexp", "ldexp", "log", "log10", "modf", "pow", "sin",
       "sinh", "sqrt", "tan", "tanh"]
sig = re.compile(r"^(\[\[[^\]]*\]\]\s*)?inline _LIBCPP_HIDE_FROM_ABI (float|long double) (%s)\("
                 % "|".join(C90))
mdir = os.path.join(root, "include/__math")
for f in sorted(os.listdir(mdir)):
    p = os.path.join(mdir, f)
    if f.endswith(".illumos-orig") or not f.endswith(".h"):
        continue
    lines = open(p).read().split("\n")
    if any("illumos <iso/math_iso.h>" in l for l in lines):
        continue
    out, i, changed = [], 0, False
    while i < len(lines):
        if sig.match(lines[i]):
            j, depth, seen = i, 0, False
            while True:
                depth += lines[j].count("{") - lines[j].count("}")
                seen = seen or "{" in lines[j]
                if seen and depth == 0:
                    break
                j += 1
            out.append("#  if !defined(__sun__) // in illumos <iso/math_iso.h>")
            out.extend(lines[i:j + 1])
            out.append("#  endif")
            i, changed = j + 1, True
        else:
            out.append(lines[i])
            i += 1
    if changed:
        if not os.path.exists(p + ".illumos-orig"):
            shutil.copy2(p, p + ".illumos-orig")
        put(p, "\n".join(out))
        print("math:", f)

edit("include/math.h", [
    ("""using std::__math::tanh;
""", """using std::__math::tanh;
#    if defined(__sun__) // float/long double overloads from illumos <iso/math_iso.h>
""" + "".join("using std::%s;\n" % n for n in C90) + """#    endif
"""),
])
# The promoting templates (pow(long double, int) and the like) cast and call
# __math::<fn> again; with libc++'s float/long double overloads left out above
# that finds only the template itself. On illumos call the builtins for those
# (std::<fn> from illumos' header is not declared yet in every include order).
call = re.compile(r"^(\s*)return __math::(%s)\(\(__result_type\)" % "|".join(C90))
for f in sorted(os.listdir(mdir)):
    p = os.path.join(mdir, f)
    if f.endswith(".illumos-orig") or not f.endswith(".h"):
        continue
    lines = open(p).read().split("\n")
    if any("are not in __math (builtins)" in l for l in lines):
        continue
    out, changed = [], False
    for line in lines:
        m = call.match(line)
        if m:
            ind, fn = m.group(1), m.group(2)
            args = line[line.index("(", line.index("__math::")):].rstrip().rstrip(";")
            out.append("#  if defined(__sun__) // illumos: float/long double overloads are not in __math (builtins)")
            out.append(ind + "if constexpr (_IsSame<__result_type, float>::value)")
            out.append(ind + "  return __builtin_%sf%s;" % (fn, args))
            out.append(ind + "else if constexpr (_IsSame<__result_type, long double>::value)")
            out.append(ind + "  return __builtin_%sl%s;" % (fn, args))
            out.append(ind + "else")
            out.append(ind + "  " + line.strip())
            out.append("#  else")
            out.append(line)
            out.append("#  endif")
            changed = True
        else:
            out.append(line)
    if changed:
        if not os.path.exists(p + ".illumos-orig"):
            shutil.copy2(p, p + ".illumos-orig")
        put(p, "\n".join(out))
        print("math promote:", f)

print("ok")
