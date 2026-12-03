#!/usr/bin/python3.9
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# A full copy of the text of the CDDL should have accompanied this
# source.  A copy of the CDDL is also available via the Internet at
# http://www.illumos.org/license/CDDL.
#

#
# Copyright 2026 isoriano1968
#

"""MacBook Keyboard & Trackpad: settings of the internal keyboard and
trackpad of the 2015-2017 MacBooks (atopcase(4D)), the screen and keyboard
backlight, and the keyboard layout.

The trackpad and keyboard settings are atopcasectl(8) settings, changed
with pfexec(1) through the rights profile "MacBook Input" and saved in
/etc/atopcase/settings.  The Touch Bar (appletb(4D), MacBook Pros 2016-2020) is appletbctl(8), same
profile, saved in /etc/appletb/settings.  The screen brightness is
gmuxctl(8) (applegmux).
The layout is the GNOME input source of the user, set at once with
setxkbmap, and with "For the whole system" also the console keymap and the
login screen (@LIBDIR@/mac-input/set-system-layout, same profile).
"""

import os
import re
import subprocess
import sys

import gi
gi.require_version("Gtk", "4.0")
from gi.repository import Gtk, GLib, Gio  # noqa: E402

APP_ID = "org.openindiana.MacInput"
PFEXEC = "/usr/bin/pfexec"
ATOPCASECTL = "/usr/sbin/atopcasectl"
ATOPCASE_CTL = "/dev/atopcase/ctl"
APPLETPCTL = "/usr/sbin/appletpctl"
APPLETP_CTL = "/dev/appletp/ctl"
GMUXCTL = "/usr/sbin/gmuxctl"
APPLETBCTL = "/usr/sbin/appletbctl"
APPLETB_CTL = "/dev/appletb/ctl"

# appletbctl modes shown: mode, label
TB_MODES = [
    ("fn", "Function keys (Esc, F1-F12)"),
    ("media", "Media keys (volume, playback, brightness)"),
]
GMUX_DEV = "/dev/applegmux"
SET_SYSTEM_LAYOUT = "@LIBDIR@/mac-input/set-system-layout"
SETXKBMAP = "/usr/bin/setxkbmap"

# label, XKB layout, XKB variant, console layout (kbd -s), ISO keyboard
LAYOUTS = [
    ("English (US)", "us", "", "US-English", False),
    ("English (US, Macintosh)", "us", "mac", "US-English", False),
    ("English (UK)", "gb", "", "UK-English", True),
    ("English (UK, Macintosh)", "gb", "mac", "UK-English", True),
    ("German", "de", "", "German", True),
    ("German (Macintosh)", "de", "mac", "German", True),
    ("German (Macintosh, no dead keys)", "de", "mac_nodeadkeys", "German",
     True),
    ("Swiss German", "ch", "de", "Swiss-German", True),
    ("Swiss German (Macintosh)", "ch", "de_mac", "Swiss-German", True),
    ("Swiss French", "ch", "fr", "Swiss-French", True),
    ("Swiss French (Macintosh)", "ch", "fr_mac", "Swiss-French", True),
    ("French", "fr", "", "French", True),
    ("French (Macintosh)", "fr", "mac", "French", True),
    ("Belgian", "be", "", "Belgian", True),
    ("Dutch", "nl", "", "Dutch", True),
    ("Spanish", "es", "", "Spanish", True),
    ("Spanish (Macintosh)", "es", "mac", "Spanish", True),
    ("Italian", "it", "", "Italian", True),
    ("Italian (Macintosh)", "it", "mac", "Italian", True),
    ("Portuguese", "pt", "", "Portuguese", True),
    ("Portuguese (Macintosh)", "pt", "mac", "Portuguese", True),
    ("Swedish", "se", "", "Swedish", True),
    ("Swedish (Macintosh)", "se", "mac", "Swedish", True),
    ("Norwegian", "no", "", "Norwegian", True),
    ("Norwegian (Macintosh)", "no", "mac", "Norwegian", True),
    ("Danish", "dk", "", "Danish", True),
    ("Danish (Macintosh)", "dk", "mac", "Danish", True),
    ("Finnish", "fi", "", "Finnish", True),
    ("Finnish (Macintosh)", "fi", "mac", "Finnish", True),
    ("Polish", "pl", "", "Polish", False),
    ("Czech", "cz", "", "Czech", True),
    ("Hungarian", "hu", "", "Hungarian", True),
    ("Japanese", "jp", "", "Japanese", False),
]

# atopcasectl keys shown as switches: key, label, help
SWITCHES = [
    ("multitouch", "Multitouch gestures",
     "Off: the trackpad is a plain mouse (move and click), as before"),
    ("tap", "Tap to click",
     "A short tap is a click; two fingers right click, three middle click"),
    ("twofinger", "Two-finger click is a right click",
     "Press the trackpad with two fingers resting on it, or tap with two"),
    ("ctrl-click", "Control + click is a right click", "As on macOS"),
    ("natural", "Natural scrolling",
     "The content follows the fingers, as on macOS"),
    ("horizontal", "Horizontal scrolling", "Two fingers moving sideways"),
    ("dwt", "Disable while typing",
     "No pointer motion, scrolling or taps for a moment after a key press; "
     "clicking the pad still works"),
]


def run(argv, root=False):
    """Run a command (with pfexec for root); (ok, output)."""
    if root:
        argv = [PFEXEC] + argv
    try:
        p = subprocess.run(argv, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=15)
    except (OSError, subprocess.TimeoutExpired) as e:
        return False, str(e)
    return p.returncode == 0, p.stdout.decode("utf-8", "replace").strip()


def read_atopcase(tool=ATOPCASECTL):
    ok, out = run([tool])
    if not ok:
        return None
    vals = {}
    for line in out.splitlines():
        k, _, v = line.partition("=")
        try:
            vals[k.strip()] = int(v)
        except ValueError:
            pass
    return vals


def read_gmux():
    if not os.path.exists(GMUX_DEV):
        return None
    ok, out = run([GMUXCTL, "-b"])
    try:
        return int(out) if ok else None
    except ValueError:
        return None


def read_appletb():
    if not os.path.exists(APPLETB_CTL):
        return None
    ok, out = run([APPLETBCTL])
    if not ok:
        return None
    vals = {}
    for line in out.splitlines():
        k, _, v = line.partition("=")
        vals[k.strip()] = v.strip()
    return vals


def current_layout():
    """(layout, variant) of the user's first GNOME input source."""
    try:
        s = Gio.Settings.new("org.gnome.desktop.input-sources")
        for kind, ident in s.get_value("sources").unpack():
            if kind == "xkb":
                lay, _, var = ident.partition("+")
                return lay, var
    except Exception:
        pass
    return "us", ""


class Debounce:
    """Call fn(value) once the value has not changed for a moment."""

    def __init__(self, fn, ms=350):
        self.fn, self.ms, self.src, self.value = fn, ms, 0, None

    def __call__(self, value):
        self.value = value
        if self.src:
            GLib.source_remove(self.src)
        self.src = GLib.timeout_add(self.ms, self._fire)

    def _fire(self):
        self.src = 0
        self.fn(self.value)
        return False


def section(title):
    box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
    lab = Gtk.Label(xalign=0)
    lab.set_markup("<b>%s</b>" % GLib.markup_escape_text(title))
    lab.set_margin_top(12)
    box.append(lab)
    frame = Gtk.Frame()
    inner = Gtk.ListBox()
    inner.set_selection_mode(Gtk.SelectionMode.NONE)
    inner.add_css_class("boxed-list")
    frame.set_child(inner)
    box.append(frame)
    return box, inner


def row(title, subtitle, widget):
    r = Gtk.Box(spacing=12)
    r.set_margin_top(8)
    r.set_margin_bottom(8)
    r.set_margin_start(12)
    r.set_margin_end(12)
    texts = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, hexpand=True)
    t = Gtk.Label(label=title, xalign=0)
    texts.append(t)
    if subtitle:
        s = Gtk.Label(label=subtitle, xalign=0, wrap=True)
        s.add_css_class("dim-label")
        s.add_css_class("caption")
        texts.append(s)
    r.append(texts)
    widget.set_valign(Gtk.Align.CENTER)
    r.append(widget)
    return r


class Window(Gtk.ApplicationWindow):

    def __init__(self, app):
        super().__init__(application=app, title="Keyboard & Trackpad")
        self.set_default_size(560, 720)
        self.loading = True
        # the trackpad: atopcase (2015-2017) or appletp (T2 Macs), with
        # the same setting keys
        self.tpctl = ATOPCASECTL
        self.atopcase = read_atopcase() if os.path.exists(ATOPCASE_CTL) \
            else None
        self.trackpad = self.atopcase
        if self.trackpad is None and os.path.exists(APPLETP_CTL):
            self.tpctl = APPLETPCTL
            self.trackpad = read_atopcase(APPLETPCTL)

        scroll = Gtk.ScrolledWindow(vexpand=True)
        outer = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        for m in ("top", "bottom", "start", "end"):
            getattr(outer, "set_margin_" + m)(18)
        scroll.set_child(outer)

        self.status = Gtk.Label(xalign=0, wrap=True)
        self.status.add_css_class("dim-label")

        self._trackpad(outer)
        self._keyboard(outer)
        self._touchbar(outer)
        self._display(outer)
        outer.append(self.status)
        self.set_child(scroll)
        self.loading = False

    # --- trackpad ---

    def _trackpad(self, outer):
        box, lst = section("Trackpad")
        outer.append(box)
        a = self.trackpad
        if a is None:
            lst.append(row("No MacBook trackpad",
                           "neither atopcase(4D) nor appletp(4D) runs on "
                           "this machine", Gtk.Box()))
            return
        for key, label, help_ in SWITCHES:
            if key not in a:
                continue
            sw = Gtk.Switch(active=bool(a.get(key, 0)))
            sw.connect("notify::active",
                       lambda w, _p, k=key: self.set_trackpad(
                           {k: int(w.get_active())}))
            lst.append(row(label, help_, sw))
        for key, label in (("speed", "Pointer speed"),
                           ("scroll-speed", "Scroll speed")):
            sc = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 1, 10,
                                          1)
            sc.set_size_request(220, -1)
            sc.set_value(a.get(key, 5))
            sc.set_draw_value(False)
            deb = Debounce(lambda v, k=key: self.set_trackpad({k: int(v)}))
            sc.connect("value-changed", lambda w, d=deb: d(round(w.get_value())))
            lst.append(row(label, None, sc))
        if self.tpctl == APPLETPCTL:
            # appletp: palm detection is not calibrated for the T2 pads
            # yet (its units differ from the 2015-2017 MacBooks')
            return
        palm = Gtk.SpinButton.new_with_range(0, 30000, 50)
        palm.set_value(a.get("palm", 0))
        deb = Debounce(lambda v: self.set_trackpad({"palm": int(v)}), 600)
        palm.connect("value-changed", lambda w: deb(w.get_value_as_int()))
        lst.append(row("Ignore wide touches (palm)",
                       "Contacts wider than this are ignored; 0 = off. "
                       "The width is in the driver's debug log", palm))

    def set_trackpad(self, kv):
        if self.loading:
            return
        args = ["%s=%d" % (k, v) for k, v in kv.items()]
        ok, out = run([self.tpctl, "set"] + args, root=True)
        self.say("Saved" if ok else "Not saved: " + out)

    def set_atopcase(self, kv):
        if self.loading:
            return
        args = ["%s=%d" % (k, v) for k, v in kv.items()]
        ok, out = run([ATOPCASECTL, "set"] + args, root=True)
        self.say("Saved" if ok else "Not saved: " + out)

    # --- keyboard ---

    def _keyboard(self, outer):
        box, lst = section("Keyboard")
        outer.append(box)
        a = self.atopcase
        if a is not None:
            sc = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0, 100,
                                          5)
            sc.set_size_request(220, -1)
            sc.set_value(a.get("backlight", 0))
            deb = Debounce(lambda v: self.set_atopcase({"backlight": int(v)}))
            sc.connect("value-changed", lambda w: deb(round(w.get_value())))
            lst.append(row("Keyboard backlight", None, sc))

        names = Gtk.StringList()
        for lab, *_ in LAYOUTS:
            names.append(lab)
        self.layout = Gtk.DropDown(model=names)
        lay, var = current_layout()
        for i, (_lab, l2, v2, _c, _iso) in enumerate(LAYOUTS):
            if (l2, v2) == (lay, var):
                self.layout.set_selected(i)
                break
        lst.append(row("Layout", "Used at once in this session", self.layout))

        self.iso = None
        if a is not None:
            self.iso = Gtk.Switch(active=bool(a.get("iso-swap", 0)))
            self.iso.connect("notify::active", lambda w, _p: self.set_atopcase(
                {"iso-swap": int(w.get_active())}))
            lst.append(row("Apple ISO keyboard",
                           "Swap the key left of 1 and the key right of the "
                           "left Shift (the ^ and < keys on German Macs)",
                           self.iso))

        self.system = Gtk.CheckButton(
            label="For the whole system: console and login screen too")
        self.system.set_active(True)
        lst.append(row("", None, self.system))
        apply_ = Gtk.Button(label="Use this layout")
        apply_.add_css_class("suggested-action")
        apply_.connect("clicked", self.apply_layout)
        lst.append(row("", None, apply_))

    def apply_layout(self, _b):
        lab, lay, var, cons, iso = LAYOUTS[self.layout.get_selected()]
        msgs = []
        ident = lay + ("+" + var if var else "")
        try:
            s = Gio.Settings.new("org.gnome.desktop.input-sources")
            s.set_value("sources", GLib.Variant("a(ss)", [("xkb", ident)]))
            Gio.Settings.sync()
        except Exception as e:
            msgs.append("GNOME input source: %s" % e)
        if os.path.exists(SETXKBMAP) and os.environ.get("DISPLAY"):
            argv = [SETXKBMAP, "-layout", lay]
            if var:
                argv += ["-variant", var]
            ok, out = run(argv)
            if not ok:
                msgs.append("setxkbmap: " + out)
        if self.iso is not None and self.iso.get_active() != iso:
            self.iso.set_active(iso)        # saves through atopcasectl
        if self.system.get_active():
            ok, out = run([SET_SYSTEM_LAYOUT, lay, var or "-", cons],
                          root=True)
            if not ok:
                msgs.append("system: " + out)
        self.say("%s: %s" % (lab, "; ".join(msgs) if msgs else "in use"))

    # --- Touch Bar ---

    def _touchbar(self, outer):
        t = read_appletb()
        if t is None:
            return
        box, lst = section("Touch Bar")
        outer.append(box)
        names = Gtk.StringList()
        for _m, lab in TB_MODES:
            names.append(lab)
        mode = Gtk.DropDown(model=names)
        for i, (m, _lab) in enumerate(TB_MODES):
            if t.get("mode") == m:
                mode.set_selected(i)
        mode.connect("notify::selected", lambda w, _p: self.set_appletb(
            {"mode": TB_MODES[w.get_selected()][0]}))
        lst.append(row("The Touch Bar shows",
                       "Media keys: its volume keys work as the keyboard's "
                       "volume keys", mode))
        for key, label, help_ in (
                ("dim-timeout", "Dim after", "Seconds without keyboard or "
                 "pointer input; 0 = never"),
                ("off-timeout", "Turn off after dimming",
                 "Seconds; 0 = never.  Any input turns it on again")):
            sp = Gtk.SpinButton.new_with_range(0, 3600, 5)
            try:
                sp.set_value(int(t.get(key, "0")))
            except ValueError:
                pass
            deb = Debounce(lambda v, k=key: self.set_appletb({k: v}), 600)
            sp.connect("value-changed",
                       lambda w, d=deb: d(w.get_value_as_int()))
            lst.append(row(label, help_, sp))

    def set_appletb(self, kv):
        if self.loading:
            return
        args = ["%s=%s" % (k, v) for k, v in kv.items()]
        ok, out = run([APPLETBCTL, "set"] + args, root=True)
        self.say("Saved" if ok else "Not saved: " + out)

    # --- display ---

    def _display(self, outer):
        b = read_gmux()
        if b is None:
            return
        box, lst = section("Display")
        outer.append(box)
        sc = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 5, 100, 5)
        sc.set_size_request(220, -1)
        sc.set_value(max(5, b))
        sc.set_draw_value(False)
        deb = Debounce(self.set_brightness, 200)
        sc.connect("value-changed", lambda w: deb(round(w.get_value())))
        lst.append(row("Screen brightness", None, sc))

    def set_brightness(self, v):
        if self.loading:
            return
        ok, out = run([GMUXCTL, "-s", "%d%%" % v], root=True)
        if not ok:
            self.say("Brightness: " + out)

    def say(self, text):
        self.status.set_text(text)


class App(Gtk.Application):

    def __init__(self):
        super().__init__(application_id=APP_ID,
                         flags=Gio.ApplicationFlags.FLAGS_NONE)

    def do_activate(self):
        w = self.get_active_window() or Window(self)
        w.present()


def main():
    if len(sys.argv) > 1 and sys.argv[1] in ("-h", "--help"):
        print(__doc__)
        return 0
    return App().run(sys.argv[:1])


if __name__ == "__main__":
    sys.exit(main())
