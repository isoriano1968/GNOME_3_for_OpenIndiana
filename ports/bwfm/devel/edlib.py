import re, sys
class Ed:
    def __init__(self, path):
        self.path = path
        self.s = open(path).read()
    def rep(self, a, b, cnt=1):
        n = self.s.count(a)
        if n != cnt:
            raise SystemExit("%s: %d matches for %r" % (self.path, n, a[:80]))
        self.s = self.s.replace(a, b)
    def func_span(self, name, rtype_re=r"[^\n]*"):
        # a function definition: "<type>\nname(" at line start, to "\n}\n"
        m = re.search(r"\n(" + rtype_re + r")\n" + re.escape(name) + r"\(", self.s)
        if not m:
            raise SystemExit("%s: function %s not found" % (self.path, name))
        start = m.start() + 1
        end = self.s.index("\n}\n", m.end()) + 3
        return start, end
    def func_replace(self, name, new):
        a, b = self.func_span(name)
        if not new.endswith("\n"):
            new += "\n"
        self.s = self.s[:a] + new + self.s[b:]
    def func_delete(self, name):
        a, b = self.func_span(name)
        # also eat one following blank line
        if self.s[b:b+1] == "\n":
            b += 1
        self.s = self.s[:a] + self.s[b:]
    def save(self):
        open(self.path, "w").write(self.s)
