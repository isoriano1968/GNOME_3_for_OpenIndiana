#!/usr/bin/python3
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

"""Movie Catalog: GTK 4 + libadwaita front end of moviecat.

Same database and code as the moviecat command (moviecat.py next to this
file).  Everything stays on this machine; scans run as a niced
`moviecat scan` subprocess so the desktop stays responsive.
"""

import os
import subprocess
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.realpath(__file__)))
import moviecat as core  # noqa: E402

import gi  # noqa: E402
gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, Gdk, Gio, GLib, GObject, Gtk  # noqa: E402

APP_ID = "io.github.isoriano1968.MovieCat"
CORE = os.path.join(os.path.dirname(os.path.realpath(__file__)),
                    "moviecat.py")
CSS = b"""
.chip { border-radius: 999px; padding: 2px 10px; min-height: 0;
        background: alpha(@accent_bg_color, 0.18); }
.answer { font-weight: bold; padding: 4px 10px; border-radius: 6px; }
.answer.yes { background: alpha(@success_bg_color, 0.25); }
.answer.maybe { background: alpha(@warning_bg_color, 0.25); }
.answer.no { background: alpha(@error_bg_color, 0.20); }
.count { opacity: 0.6; font-feature-settings: "tnum"; }
"""


def fmt_dur(s):
    if not s:
        return ""
    s = int(s)
    return "%d:%02d:%02d" % (s // 3600, s // 60 % 60, s % 60)


def stars(n):
    n = int(n or 0)
    return "★" * n + "☆" * (5 - n) if n else ""


def cmp(a, b):
    a = a if a is not None else ""
    b = b if b is not None else ""
    if isinstance(a, str):
        a, b = a.lower(), str(b).lower()
    if a < b:
        return Gtk.Ordering.SMALLER
    if a > b:
        return Gtk.Ordering.LARGER
    return Gtk.Ordering.EQUAL


class MovieItem(GObject.Object):
    def __init__(self, d):
        super().__init__()
        self.d = d


class EditDialog(Adw.Dialog):
    """Edit a catalog entry, or enter a movie by hand (row None)."""

    def __init__(self, row, on_save):
        super().__init__()
        self.on_save = on_save
        self.manual = row is None
        self.set_title("Add movie by hand" if self.manual else "Edit movie")
        self.set_content_width(520)
        tv = Adw.ToolbarView()
        hb = Adw.HeaderBar(show_end_title_buttons=False,
                           show_start_title_buttons=False)
        cancel = Gtk.Button(label="Cancel")
        cancel.connect("clicked", lambda *_: self.close())
        save = Gtk.Button(label="Add" if self.manual else "Save")
        save.add_css_class("suggested-action")
        save.connect("clicked", self._save)
        hb.pack_start(cancel)
        hb.pack_end(save)
        tv.add_top_bar(hb)
        page = Adw.PreferencesPage()
        grp = Adw.PreferencesGroup()
        if row is not None and not self.manual:
            grp.set_description(row["name"])
        page.add(grp)
        g = (lambda k: (row[k] or "") if row is not None else "")
        self.rows = {}
        fields = [("title", "Title"), ("studio", "Studio"),
                  ("site", "Site / channel"),
                  ("performers", "Performers (separate with ;)"),
                  ("tags", "Tags (separate with ,)")]
        if self.manual:
            fields += [("location", "Where is it (disk, shelf, path)"),
                       ("resolution", "Resolution (4K, 1080p ...)")]
        for key, label in fields:
            er = Adw.EntryRow(title=label)
            er.set_text(g(key) if key in ("title", "studio", "site",
                                          "performers", "tags") else "")
            grp.add(er)
            self.rows[key] = er
        self.rating = Adw.SpinRow.new_with_range(0, 5, 1)
        self.rating.set_title("Rating (0-5 stars)")
        self.rating.set_value(int(g("rating") or 0) if row is not None else 0)
        grp.add(self.rating)
        ngrp = Adw.PreferencesGroup(title="Notes")
        self.notes = Gtk.TextView(wrap_mode=Gtk.WrapMode.WORD_CHAR,
                                  top_margin=8, bottom_margin=8,
                                  left_margin=8, right_margin=8)
        self.notes.get_buffer().set_text(g("notes"))
        self.notes.set_size_request(-1, 90)
        fr = Gtk.Frame(child=self.notes)
        ngrp.add(fr)
        page.add(ngrp)
        tv.set_content(page)
        self.set_child(tv)

    def _save(self, *_):
        f = {k: r.get_text().strip() for k, r in self.rows.items()}
        f["performers"] = "; ".join(p.strip() for p in
                                    f["performers"].split(";") if p.strip())
        b = self.notes.get_buffer()
        f["notes"] = b.get_text(b.get_start_iter(), b.get_end_iter(), False)
        f["rating"] = int(self.rating.get_value())
        if self.manual and not f["title"]:
            self.rows["title"].add_css_class("error")
            return
        self.on_save(f)
        self.close()


class Window(Adw.ApplicationWindow):
    def __init__(self, app, dbpath):
        super().__init__(application=app, title="Movie Catalog")
        self.set_default_size(1400, 860)
        self.dbpath = dbpath
        self.db = core.open_db(dbpath)
        self.online = {}
        self.labels = {}
        self.filters = {}            # kind -> (value, shown)
        self._search_tag = 0
        self._check_tag = 0
        self.scanning = False

        self.toasts = Adw.ToastOverlay()
        tv = Adw.ToolbarView()
        self.toasts.set_child(tv)
        self.set_content(self.toasts)

        # header
        hb = Adw.HeaderBar()
        self.wtitle = Adw.WindowTitle(title="Movie Catalog")
        hb.set_title_widget(self.wtitle)
        side_btn = Gtk.ToggleButton(icon_name="sidebar-show-symbolic",
                                    active=True,
                                    tooltip_text="Studios, performers, disks")
        hb.pack_start(side_btn)
        add_btn = Gtk.Button(icon_name="folder-new-symbolic",
                             tooltip_text="Add a folder or disk and scan it")
        add_btn.connect("clicked", self.on_add_folder)
        hb.pack_start(add_btn)
        self.rescan_btn = Gtk.Button(icon_name="view-refresh-symbolic",
                                     tooltip_text="Re-scan the mounted disks "
                                     "(new and changed files only)")
        self.rescan_btn.connect("clicked", lambda *_: self.run_scan([]))
        hb.pack_start(self.rescan_btn)
        man_btn = Gtk.Button(icon_name="list-add-symbolic",
                             tooltip_text="Add a movie by hand")
        man_btn.connect("clicked", self.on_add_manual)
        hb.pack_start(man_btn)
        self.spinner = Gtk.Spinner()
        hb.pack_end(self.spinner)
        tv.add_top_bar(hb)

        # "Do I have it?"
        qbox = Gtk.Box(spacing=10, margin_start=12, margin_end=12,
                       margin_top=6, margin_bottom=6)
        ql = Gtk.Label(label="Do I have it?")
        ql.add_css_class("heading")
        self.check = Gtk.Entry(placeholder_text="type a title, a performer "
                               "or a scene code", hexpand=True,
                               primary_icon_name="system-search-symbolic")
        self.check.connect("changed", self.on_check_changed)
        self.check.connect("activate", self.on_check_show)
        self.answer = Gtk.Label(label="", xalign=0)
        self.answer.add_css_class("answer")
        self.answer.set_visible(False)
        show = Gtk.Button(label="Show")
        show.connect("clicked", self.on_check_show)
        qbox.append(ql)
        qbox.append(self.check)
        qbox.append(self.answer)
        qbox.append(show)
        tv.add_top_bar(qbox)

        # sidebar
        split = Adw.OverlaySplitView(min_sidebar_width=220,
                                     max_sidebar_width=320)
        side_btn.bind_property("active", split, "show-sidebar",
                               GObject.BindingFlags.BIDIRECTIONAL)
        sbox = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.sstack = Adw.ViewStack()
        sw = Adw.ViewSwitcher(stack=self.sstack,
                              policy=Adw.ViewSwitcherPolicy.NARROW)
        sbox.append(sw)
        self.sfilter = Gtk.SearchEntry(placeholder_text="Filter list",
                                       margin_start=6, margin_end=6,
                                       margin_top=6, margin_bottom=6)
        self.sfilter.connect("search-changed",
                             lambda *_: [lb.invalidate_filter() for lb in
                                         self.side_lists.values()])
        sbox.append(self.sfilter)
        self.side_lists = {}
        for kind, title, icon in (("studio", "Studios", "video-x-generic-symbolic"),
                                  ("performer", "Performers",
                                   "avatar-default-symbolic"),
                                  ("disk", "Disks", "drive-harddisk-symbolic")):
            lb = Gtk.ListBox(selection_mode=Gtk.SelectionMode.NONE)
            lb.add_css_class("navigation-sidebar")
            lb.set_filter_func(self._side_filter)
            lb.connect("row-activated", self.on_side_row, kind)
            scr = Gtk.ScrolledWindow(child=lb, vexpand=True)
            self.sstack.add_titled_with_icon(scr, kind, title, icon)
            self.side_lists[kind] = lb
        sbox.append(self.sstack)
        split.set_sidebar(sbox)

        # results
        center = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6,
                         margin_start=6, margin_end=6, margin_top=6)
        top = Gtk.Box(spacing=6)
        self.search = Gtk.SearchEntry(placeholder_text="Search title, studio, "
                                      "performer, tags ... (typos are OK)",
                                      hexpand=True)
        self.search.connect("search-changed", self.on_search_changed)
        top.append(self.search)
        self.fuzzy = Gtk.CheckButton(label="Fuzzy")
        self.fuzzy.connect("toggled", lambda *_: self.refresh_results())
        top.append(self.fuzzy)
        center.append(top)
        self.chips = Gtk.Box(spacing=6)
        center.append(self.chips)

        self.store = Gio.ListStore(item_type=MovieItem)
        self.cv = Gtk.ColumnView(show_row_separators=True,
                                 show_column_separators=False)
        self.cv.add_css_class("data-table")
        cols = [
            ("Title", lambda d: d["title"], True, 260),
            ("Studio", lambda d: d["studio"] + (" / " + d["site"]
                                                if d["site"] else ""), False, 150),
            ("Performers", lambda d: d["performers"], False, 150),
            ("Disk", lambda d: ("● " if d["online"] else "○ ")
             + d["disk"], False, 120),
            ("Size", lambda d: core.human(d["size"]) if d["size"] else "",
             False, 75),
            ("Duration", lambda d: fmt_dur(d["duration"]), False, 70),
            ("Res", lambda d: d["resolution"], False, 55),
        ]
        sortkeys = {"Size": lambda d: d["size"] or 0,
                    "Duration": lambda d: d["duration"] or 0}
        for title, fn, expand, width in cols:
            f = Gtk.SignalListItemFactory()
            f.connect("setup", self._cell_setup)
            f.connect("bind", self._cell_bind, fn, title == "Disk")
            c = Gtk.ColumnViewColumn(title=title, factory=f, expand=expand,
                                     resizable=True, fixed_width=width)
            key = sortkeys.get(title, fn)
            c.set_sorter(Gtk.CustomSorter.new(
                lambda a, b, _u, key=key: cmp(key(a.d), key(b.d)), None))
            self.cv.append_column(c)
            if title == "Duration":
                self.dur_col = c
        sm = Gtk.SortListModel(model=self.store, sorter=self.cv.get_sorter())
        self.sel = Gtk.SingleSelection(model=sm, autoselect=False)
        self.sel.connect("notify::selected-item", self.on_selected)
        self.cv.set_model(self.sel)
        self.cv.connect("activate", self.on_activate)
        scr = Gtk.ScrolledWindow(child=self.cv, vexpand=True, hexpand=True)
        center.append(scr)
        self.status = Gtk.Label(xalign=0, margin_bottom=4)
        self.status.add_css_class("dim-label")
        center.append(self.status)

        # details
        self.details = Gtk.Box(orientation=Gtk.Orientation.VERTICAL,
                               spacing=12, margin_start=12, margin_end=12,
                               margin_top=12, margin_bottom=12)
        dscr = Gtk.ScrolledWindow(child=self.details,
                                  hscrollbar_policy=Gtk.PolicyType.NEVER)
        dscr.set_size_request(340, -1)
        paned = Gtk.Paned(start_child=center, end_child=dscr,
                          resize_start_child=True, resize_end_child=False,
                          shrink_end_child=False, shrink_start_child=False)
        split.set_content(paned)
        tv.set_content(split)
        self.show_details(None)

        self.refresh_all()
        GLib.timeout_add_seconds(30, self._tick)

    # ---- data

    def refresh_all(self):
        self.online = core.online_disks(self.db)
        self.labels = core.labels_of(self.db)
        self.fill_sidebar()
        self.refresh_results()
        n, s = self.db.execute("SELECT count(*), sum(size) FROM files"
                               ).fetchone()
        self.wtitle.set_subtitle("%d movies, %s, %d disks (%d mounted)" % (
            n, core.human(s), len(self.labels) -
            (1 if core.MANUAL in self.labels else 0), len(self.online)))

    def _tick(self):
        old = dict(self.online)
        self.online = core.online_disks(self.db)
        if old != self.online:
            self.refresh_all()
        return True

    def fill_sidebar(self):
        studios = self.db.execute(
            "SELECT studio, count(*) n FROM files WHERE studio != '' "
            "GROUP BY studio ORDER BY lower(studio)").fetchall()
        perf = {}
        for (p,) in self.db.execute("SELECT performers FROM files "
                                    "WHERE performers != ''"):
            for one in p.split(";"):
                one = one.strip()
                if one:
                    perf[one] = perf.get(one, 0) + 1
        disks = self.db.execute(
            "SELECT d.id, d.label, (SELECT count(*) FROM files f WHERE "
            "f.disk_id=d.id) n FROM disks d ORDER BY d.label").fetchall()
        self._fill(self.side_lists["studio"],
                   [(r["studio"], r["studio"], r["n"], None) for r in studios])
        self._fill(self.side_lists["performer"],
                   [(k, k, v, None) for k, v in
                    sorted(perf.items(), key=lambda kv: kv[0].lower())])
        self._fill(self.side_lists["disk"],
                   [(r["id"], r["label"], r["n"],
                     "mounted" if r["id"] in self.online else
                     ("by hand" if r["id"] == core.MANUAL else "offline"))
                    for r in disks])

    def _fill(self, lb, items):
        while (row := lb.get_row_at_index(0)) is not None:
            lb.remove(row)
        for value, label, n, state in items:
            box = Gtk.Box(spacing=6, margin_top=2, margin_bottom=2)
            if state:
                icon = Gtk.Image(icon_name="drive-harddisk-symbolic")
                icon.add_css_class("success" if state == "mounted"
                                   else "dim-label")
                box.append(icon)
            text = Gtk.Label(label=label, xalign=0, hexpand=True,
                             ellipsize=3)
            box.append(text)
            if state:
                st = Gtk.Label(label=state)
                st.add_css_class("caption")
                st.add_css_class("success" if state == "mounted"
                                 else "dim-label")
                box.append(st)
            c = Gtk.Label(label=str(n))
            c.add_css_class("count")
            box.append(c)
            row = Gtk.ListBoxRow(child=box)
            row.value, row.label = value, label
            lb.append(row)

    def _side_filter(self, row):
        t = core.norm(self.sfilter.get_text())
        return not t or t in core.norm(row.label)

    def query(self):
        text = self.search.get_text().strip()
        if text:
            rows = [r for _s, r in core.find(
                self.db, text, 20000, True if self.fuzzy.get_active() else None)]
        else:
            rows = self.db.execute("SELECT * FROM files").fetchall()
        st = self.filters.get("studio")
        pf = self.filters.get("performer")
        dk = self.filters.get("disk")
        out = []
        for r in rows:
            if st and r["studio"] != st[0]:
                continue
            if dk and r["disk_id"] != dk[0]:
                continue
            if pf and pf[0] not in [p.strip() for p in
                                    (r["performers"] or "").split(";")]:
                continue
            out.append(r)
        return out

    def refresh_results(self, keep_id=None):
        rows = self.query()
        items = [MovieItem(core.row_dict(r, self.online, self.labels))
                 for r in rows]
        self.store.splice(0, self.store.get_n_items(), items)
        self.status.set_label("%d shown" % len(items))
        # without ffprobe there are no durations: no empty column then
        self.dur_col.set_visible(any(it.d["duration"] for it in items))
        if keep_id is not None:
            m = self.sel.get_model()
            for i in range(m.get_n_items()):
                if m.get_item(i).d["id"] == keep_id:
                    self.sel.set_selected(i)
                    break

    # ---- cells

    def _cell_setup(self, _f, li):
        li.set_child(Gtk.Label(xalign=0, ellipsize=3))

    def _cell_bind(self, _f, li, fn, is_disk):
        lab = li.get_child()
        d = li.get_item().d
        lab.set_label(fn(d) or "")
        lab.set_tooltip_text(d["path"] if is_disk else None)
        for c in ("success", "dim-label"):
            lab.remove_css_class(c)
        if is_disk:
            lab.add_css_class("success" if d["online"] else "dim-label")

    # ---- events

    def on_search_changed(self, *_):
        if self._search_tag:
            GLib.source_remove(self._search_tag)
        self._search_tag = GLib.timeout_add(150, self._do_search)

    def _do_search(self):
        self._search_tag = 0
        self.refresh_results()
        return False

    def on_check_changed(self, *_):
        if self._check_tag:
            GLib.source_remove(self._check_tag)
        self._check_tag = GLib.timeout_add(200, self._do_check)

    def _do_check(self):
        self._check_tag = 0
        text = self.check.get_text().strip()
        for c in ("yes", "no", "maybe"):
            self.answer.remove_css_class(c)
        if not text:
            self.answer.set_visible(False)
            return False
        rows = core.find(self.db, text, 50)
        exact = [r for s, r in rows if s >= 1.0]
        if exact:
            d = core.row_dict(exact[0], self.online, self.labels)
            disks = sorted({core.row_dict(r, self.online, self.labels)["disk"]
                            for r in exact})
            self.answer.set_label("Yes: %d match%s on %s%s" % (
                len(exact), "" if len(exact) == 1 else "es",
                ", ".join(disks)[:60],
                "" if d["online"] else " (offline)"))
            self.answer.add_css_class("yes")
        elif rows:
            self.answer.set_label("Maybe: %d similar, e.g. %s" % (
                len(rows), rows[0][1]["title"][:40]))
            self.answer.add_css_class("maybe")
        else:
            self.answer.set_label("No, not in the catalog")
            self.answer.add_css_class("no")
        self.answer.set_visible(True)
        return False

    def on_check_show(self, *_):
        self.search.set_text(self.check.get_text())

    def on_side_row(self, _lb, row, kind):
        self.filters[kind] = (row.value, row.label)
        self.update_chips()
        self.refresh_results()

    def update_chips(self):
        while (c := self.chips.get_first_child()) is not None:
            self.chips.remove(c)
        names = {"studio": "Studio", "performer": "Performer", "disk": "Disk"}
        for kind, (_v, shown) in self.filters.items():
            b = Gtk.Button()
            box = Gtk.Box(spacing=4)
            box.append(Gtk.Label(label="%s: %s" % (names[kind], shown)))
            box.append(Gtk.Image(icon_name="window-close-symbolic"))
            b.set_child(box)
            b.add_css_class("chip")
            b.add_css_class("flat")
            b.set_tooltip_text("Remove this filter")
            b.connect("clicked", self.on_chip, kind)
            self.chips.append(b)

    def on_chip(self, _b, kind):
        self.filters.pop(kind, None)
        self.update_chips()
        self.refresh_results()

    def selected(self):
        it = self.sel.get_selected_item()
        return it.d if it else None

    def on_selected(self, *_):
        self.show_details(self.selected())

    def on_activate(self, _cv, _pos):
        d = self.selected()
        if d:
            self.play(d)

    # ---- details

    def show_details(self, d):
        while (c := self.details.get_first_child()) is not None:
            self.details.remove(c)
        if d is None:
            sp = Adw.StatusPage(icon_name="video-x-generic-symbolic",
                                title="No movie selected",
                                description="Search, or pick a studio, "
                                "performer or disk on the left.")
            sp.set_vexpand(True)
            self.details.append(sp)
            return
        t = Gtk.Label(label=d["title"], wrap=True, xalign=0, selectable=True)
        t.add_css_class("title-2")
        self.details.append(t)
        btns = Gtk.Box(spacing=6)
        play = Gtk.Button(label="Play", sensitive=d["online"])
        play.add_css_class("suggested-action")
        play.connect("clicked", lambda *_: self.play(d))
        fold = Gtk.Button(label="Open folder", sensitive=d["online"])
        fold.connect("clicked", lambda *_: self.open_folder(d))
        edit = Gtk.Button(label="Edit…")
        edit.connect("clicked", lambda *_: self.edit(d))
        forget = Gtk.Button(icon_name="user-trash-symbolic",
                            tooltip_text="Remove from the catalog "
                            "(the file stays where it is)")
        forget.add_css_class("flat")
        forget.connect("clicked", lambda *_: self.forget(d))
        for b in (play, fold, edit, forget):
            btns.append(b)
        self.details.append(btns)

        grp = Adw.PreferencesGroup()
        rows = [
            ("Studio", d["studio"] + (" / " + d["site"] if d["site"] else "")),
            ("Performers", d["performers"]),
            ("Tags", d["tags"]),
            ("Rating", stars(d["rating"])),
            ("Resolution", d["resolution"]),
            ("Duration", fmt_dur(d["duration"])),
            ("Size", core.human(d["size"]) if d["size"] else ""),
            ("Scene code", d["code"]),
            ("Disk", d["disk"] + ("  (mounted)" if d["online"] else
                                  "" if d["manual"] else "  (offline)")),
            ("Path" if not d["manual"] else "Location", d["path"]),
            ("File", d["name"] if not d["manual"] else ""),
            ("Notes", d["notes"]),
        ]
        for k, v in rows:
            if not v:
                continue
            r = Adw.ActionRow(title=k, subtitle=GLib.markup_escape_text(v),
                              subtitle_selectable=True)
            r.add_css_class("property")
            grp.add(r)
        self.details.append(grp)

        full = self.db.execute("SELECT * FROM files WHERE id=?",
                               (d["id"],)).fetchone()
        copies = core.copies_of(self.db, full) if full else []
        cg = Adw.PreferencesGroup(title="Other copies",
                                  description="same file, or same scene "
                                  "code" if copies else
                                  "none in the catalog")
        for r in copies:
            cd = core.row_dict(r, self.online, self.labels)
            same = r["fingerprint"] == full["fingerprint"]
            ar = Adw.ActionRow(
                title=GLib.markup_escape_text(
                    "%s  %s  %s" % (cd["disk"], core.human(cd["size"]),
                                    "identical" if same else
                                    cd["resolution"] or "other version")),
                subtitle=GLib.markup_escape_text(cd["path"]),
                subtitle_selectable=True)
            img = Gtk.Image(icon_name="drive-harddisk-symbolic")
            img.add_css_class("success" if cd["online"] else "dim-label")
            ar.add_prefix(img)
            if cd["online"]:
                pb = Gtk.Button(icon_name="media-playback-start-symbolic",
                                valign=Gtk.Align.CENTER,
                                tooltip_text="Play this copy")
                pb.add_css_class("flat")
                pb.connect("clicked", lambda *_a, cd=cd: self.play(cd))
                ar.add_suffix(pb)
            cg.add(ar)
        self.details.append(cg)

    def _launch(self, path):
        try:
            Gio.AppInfo.launch_default_for_uri(
                Gio.File.new_for_path(path).get_uri(), None)
        except GLib.Error as e:
            self.toast("Cannot open: %s" % e.message)

    def play(self, d):
        if d["online"] and os.path.exists(d["path"]):
            self._launch(d["path"])
        else:
            self.toast("Disk %s is not mounted" % d["disk"])

    def open_folder(self, d):
        if d["online"]:
            self._launch(os.path.dirname(d["path"]))

    def edit(self, d):
        row = self.db.execute("SELECT * FROM files WHERE id=?",
                              (d["id"],)).fetchone()
        if row is None:
            return

        def save(f):
            core.update_meta(self.db, d["id"], f)
            self.fill_sidebar()
            self.refresh_results(keep_id=d["id"])
            self.toast("Saved")
        EditDialog(row, save).present(self)

    def on_add_manual(self, *_):
        def save(f):
            fid = core.add_manual(self.db, f)
            self.refresh_all()
            self.refresh_results(keep_id=fid)
            self.toast("Added “%s”" % f["title"])
        EditDialog(None, save).present(self)

    def forget(self, d):
        dlg = Adw.AlertDialog(
            heading="Remove from the catalog?",
            body="Only the catalog entry goes; the file itself is not "
            "touched. A re-scan of its disk adds it again.")
        dlg.add_response("cancel", "Cancel")
        dlg.add_response("remove", "Remove")
        dlg.set_response_appearance("remove",
                                    Adw.ResponseAppearance.DESTRUCTIVE)

        def done(dl, res):
            if dl.choose_finish(res) == "remove":
                core.delete_entry(self.db, d["id"])
                self.refresh_all()
        dlg.choose(self, None, done)

    # ---- scanning

    def on_add_folder(self, *_):
        fd = Gtk.FileDialog(title="Folder or disk to add to the catalog")
        if os.path.isdir("/media"):
            fd.set_initial_folder(Gio.File.new_for_path("/media"))

        def done(dlg, res):
            try:
                f = dlg.select_folder_finish(res)
            except GLib.Error:
                return
            if f and f.get_path():
                self.run_scan([f.get_path()])
        fd.select_folder(self, None, done)

    def run_scan(self, roots):
        if self.scanning:
            self.toast("A scan is already running")
            return
        self.scanning = True
        self.spinner.start()
        self.rescan_btn.set_sensitive(False)
        self.wtitle.set_subtitle("Scanning…")
        cmd = ["nice", "-n", "19", sys.executable, CORE, "--db", self.dbpath,
               "scan"] + roots

        def work():
            try:
                p = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE, text=True)
            except OSError as e:
                GLib.idle_add(self.scan_done, 1, [], [str(e)])
                return
            err = []
            for line in p.stderr:
                line = line.strip()
                err.append(line)
                if line.startswith("..."):
                    GLib.idle_add(self.wtitle.set_subtitle,
                                  "Scanning… " + line.strip(". "))
            out = p.stdout.read().splitlines()
            GLib.idle_add(self.scan_done, p.wait(), out, err)
        threading.Thread(target=work, daemon=True).start()

    def scan_done(self, rc, out, err):
        self.scanning = False
        self.spinner.stop()
        self.rescan_btn.set_sensitive(True)
        self.refresh_all()
        msg = [l.split(": ", 1)[-1] for l in out if l.strip()]
        bad = [e for e in err if not e.startswith("...")]
        if rc == 0:
            self.toast("Scan done: " + ("; ".join(msg) or "nothing new"))
        else:
            self.toast("Scan failed: " + (bad[-1] if bad else "rc %d" % rc))
        return False

    def toast(self, text):
        self.toasts.add_toast(Adw.Toast(title=GLib.markup_escape_text(text),
                                        timeout=5))


class App(Adw.Application):
    def __init__(self):
        super().__init__(application_id=APP_ID,
                         flags=Gio.ApplicationFlags.DEFAULT_FLAGS)
        self.dbpath = os.environ.get("MOVIECAT_DB", core.DEFAULT_DB)

    def do_startup(self):
        Adw.Application.do_startup(self)
        css = Gtk.CssProvider()
        css.load_from_data(CSS, len(CSS))
        Gtk.StyleContext.add_provider_for_display(
            Gdk.Display.get_default(), css,
            Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        for name, fn, accel in (
                ("quit", lambda *_: self.quit(), "<Control>q"),
                ("find", lambda *_: self.props.active_window.search
                 .grab_focus(), "<Control>f"),
                ("check", lambda *_: self.props.active_window.check
                 .grab_focus(), "<Control>l")):
            a = Gio.SimpleAction.new(name, None)
            a.connect("activate", fn)
            self.add_action(a)
            self.set_accels_for_action("app." + name, [accel])

    def do_activate(self):
        w = self.props.active_window or Window(self, self.dbpath)
        w.present()


def main():
    GLib.set_prgname(APP_ID)
    GLib.set_application_name("Movie Catalog")
    return App().run(sys.argv[:1])


if __name__ == "__main__":
    sys.exit(main())
