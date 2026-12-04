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
import time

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
        net_btn = Gtk.Button(icon_name="network-server-symbolic",
                             tooltip_text="Add a network source (DLNA/UPnP "
                             "media server)")
        net_btn.connect("clicked", lambda *_: self.add_network_source())
        hb.pack_start(net_btn)
        man_btn = Gtk.Button(icon_name="list-add-symbolic",
                             tooltip_text="Add a movie by hand")
        man_btn.connect("clicked", self.on_add_manual)
        hb.pack_start(man_btn)
        menu = Gio.Menu()
        menu.append("Possible re-releases…", "win.reloads")
        menu.append("Look-alike studio names…", "win.suggest")
        menu.append("Purge missing entries…", "win.purge")
        menu.append("Scan log", "win.scanlog")
        hb.pack_end(Gtk.MenuButton(icon_name="open-menu-symbolic",
                                   menu_model=menu, primary=True,
                                   tooltip_text="Menu"))
        for name, fn in (("reloads", self.show_reloads),
                         ("suggest", self.show_suggestions),
                         ("purge", self.purge_missing),
                         ("scanlog", lambda *_: self._open_log())):
            act = Gio.SimpleAction.new(name, None)
            act.connect("activate", lambda *_a, fn=fn: fn())
            self.add_action(act)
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
        self.sugg_btn = Gtk.Button(margin_start=6, margin_end=6,
                                   margin_bottom=4, visible=False)
        self.sugg_btn.add_css_class("flat")
        self.sugg_btn.connect("clicked", lambda *_: self.show_suggestions())
        sbox.append(self.sugg_btn)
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
        self.move_btn = Gtk.Button(label="Move to studio…", sensitive=False,
                                   tooltip_text="Put the selected movies "
                                   "under another studio")
        self.move_btn.connect("clicked", lambda *_: self.move_selected())
        top.append(self.move_btn)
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
            ("Disk", lambda d: ("✕ " if d["missing"] else
                                "● " if d["online"] else "○ ") + d["disk"]
             + (" (missing)" if d["missing"] else ""), False, 120),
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
        self.sel = Gtk.MultiSelection(model=sm)
        self.sel.connect("selection-changed", self.on_selected)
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
                   [(r["studio"], r["studio"], r["n"], None) for r in studios],
                   studio=True)
        ns = len(core.studio_suggestions(self.db))
        self.sugg_btn.set_label("%d look-alike studio name%s: merge?" % (
            ns, "" if ns == 1 else "s"))
        self.sugg_btn.set_visible(ns > 0)
        self._fill(self.side_lists["performer"],
                   [(k, k, v, None) for k, v in
                    sorted(perf.items(), key=lambda kv: kv[0].lower())])
        self._fill(self.side_lists["disk"],
                   [(r["id"], r["label"], r["n"],
                     "mounted" if r["id"] in self.online else
                     ("by hand" if r["id"] == core.MANUAL else "offline"))
                    for r in disks])

    def _fill(self, lb, items, studio=False):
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
            if studio:
                self._studio_row_actions(row)
            lb.append(row)

    def _studio_row_actions(self, row):
        click = Gtk.GestureClick(button=3)
        click.connect("pressed", lambda g, n, x, y, row=row:
                      self._studio_menu(row, x, y))
        row.add_controller(click)
        src = Gtk.DragSource(actions=Gdk.DragAction.MOVE)
        src.connect("prepare", lambda *_a, v=row.value:
                    Gdk.ContentProvider.new_for_value(v))
        row.add_controller(src)
        dst = Gtk.DropTarget.new(GObject.TYPE_STRING, Gdk.DragAction.MOVE)
        def dropped(_t, value, _x, _y, row=row):
            if value and value != row.value:
                # open the dialog after the drag has finished
                GLib.idle_add(lambda: self.merge_studio(value, row.value)
                              and False)
            return True
        dst.connect("drop", dropped)
        row.add_controller(dst)

    def _studio_menu(self, row, x, y):
        pop = Gtk.Popover()
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        for label, fn in (("Rename…", lambda: self.merge_studio(
                row.value, rename=True)),
                ("Merge into…", lambda: self.merge_studio(row.value))):
            b = Gtk.Button(label=label)
            b.add_css_class("flat")
            b.connect("clicked", lambda *_a, fn=fn: (pop.popdown(), fn()))
            box.append(b)
        pop.set_child(box)
        pop.set_parent(row)
        r = Gdk.Rectangle()
        r.x, r.y, r.width, r.height = int(x), int(y), 1, 1
        pop.set_pointing_to(r)
        pop.connect("closed", lambda p: GLib.idle_add(p.unparent))
        pop.popup()

    def _side_filter(self, row):
        t = core.norm(self.sfilter.get_text())
        return not t or t in core.norm(row.label)

    def query(self):
        text = self.search.get_text().strip()
        if "similar" in self.filters:
            ids = list(self.filters["similar"][0])
            rows = self.db.execute("SELECT * FROM files WHERE id IN (%s)" %
                                   ",".join("?" * len(ids)), ids).fetchall()
        elif text:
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
                    self.sel.select_item(i, True)
                    break
        self.on_selected()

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
        if d["missing"]:
            lab.add_css_class("dim-label")
        elif is_disk:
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
        elif sim := core.similar(self.db, text, 3, 0.5):
            self.answer.set_label("Similar: %s (%d%%)" % (
                sim[0][2]["title"][:40], round(sim[0][0] * 100)))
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
        names = {"studio": "Studio", "performer": "Performer", "disk": "Disk",
                 "similar": "Similar to"}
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

    def selected_all(self):
        bs = self.sel.get_selection()
        m = self.sel.get_model()
        return [m.get_item(bs.get_nth(i)).d for i in range(bs.get_size())]

    def selected(self):
        s = self.selected_all()
        return s[0] if len(s) == 1 else None

    def on_selected(self, *_):
        sel = self.selected_all()
        self.move_btn.set_sensitive(bool(sel))
        if len(sel) > 1:
            self.show_many(sel)
        else:
            self.show_details(sel[0] if sel else None)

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
        fold = Gtk.Button(label="Open folder",
                          sensitive=d["online"] and not d["network"])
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
        btns2 = Gtk.Box(spacing=6)
        fs = Gtk.Button(label="Find similar")
        fs.connect("clicked", lambda *_: self.find_similar(d))
        mv = Gtk.Button(label="Move to studio…")
        mv.connect("clicked", lambda *_: self.move_selected([d]))
        btns2.append(fs)
        btns2.append(mv)
        self.details.append(btns2)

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
            ("Disk" if not d["network"] else "Media server",
             d["disk"] + ("  (reachable)" if d["online"] and d["network"]
                          else "  (mounted)" if d["online"] else
                          "" if d["manual"] else "  (offline)")),
            ("Path" if not d["manual"] else "Location",
             d["relpath"] if d["network"] else d["path"]),
            ("Stream", d["path"] if d["network"] else ""),
            ("File", d["name"] if not d["manual"] else ""),
            ("Notes", d["notes"]),
            ("Missing", time.strftime(
                "not found by the scan of %Y-%m-%d %H:%M", time.localtime(
                    d["missing_since"])) if d["missing"] else ""),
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
        if full is not None:
            self._similar_panel(full)

    def _similar_panel(self, full):
        grp = core.same_group(self.db, full["id"])
        if grp:
            g = Adw.PreferencesGroup(title="Marked as the same movie")
            for r, best in grp:
                if r["id"] == full["id"]:
                    continue
                cd = core.row_dict(r, self.online, self.labels)
                g.add(Adw.ActionRow(
                    title=GLib.markup_escape_text(cd["title"]),
                    subtitle=GLib.markup_escape_text(
                        "%s  %s  %s%s" % (cd["disk"], cd["resolution"],
                                          core.human(cd["size"]),
                                          "  · keep this copy" if best
                                          else ""))))
            self.details.append(g)
        sim = core.similar(self.db, full, 5)
        g = Adw.PreferencesGroup(
            title="Similar",
            description="re-releases, other versions" if sim
            else "nothing similar in the catalog")
        for score, why, r in sim:
            cd = core.row_dict(r, self.online, self.labels)
            ar = Adw.ActionRow(
                title=GLib.markup_escape_text(
                    "%d%%  %s" % (round(score * 100), cd["title"])),
                subtitle=GLib.markup_escape_text(
                    ", ".join(why) + "\n%s  %s" % (cd["disk"],
                                                   cd["resolution"])))
            ar.set_activatable(True)
            ar.connect("activated", lambda *_a, i=r["id"]: self.goto(i))
            same = Gtk.Button(label="Same", valign=Gtk.Align.CENTER,
                              tooltip_text="Mark as the same movie")
            same.add_css_class("flat")
            same.connect("clicked", lambda *_a, a=full["id"], b=r["id"]:
                         self.mark_same([a, b]))
            diff = Gtk.Button(label="Different", valign=Gtk.Align.CENTER,
                              tooltip_text="Never suggest this pair again")
            diff.add_css_class("flat")
            diff.connect("clicked", lambda *_a, a=full["id"], b=r["id"]:
                         self.mark_different([a, b]))
            ar.add_suffix(same)
            ar.add_suffix(diff)
            g.add(ar)
        self.details.append(g)

    def show_many(self, sel):
        while (c := self.details.get_first_child()) is not None:
            self.details.remove(c)
        t = Gtk.Label(label="%d movies selected" % len(sel), xalign=0)
        t.add_css_class("title-2")
        self.details.append(t)
        studios = sorted({d["studio"] or "(none)" for d in sel})
        self.details.append(Gtk.Label(
            label="Studios: " + ", ".join(studios)[:300], xalign=0,
            wrap=True))
        b = Gtk.Button(label="Move to studio…", halign=Gtk.Align.START)
        b.add_css_class("suggested-action")
        b.connect("clicked", lambda *_: self.move_selected(sel))
        self.details.append(b)
        b2 = Gtk.Button(label="Mark as the same movie",
                        halign=Gtk.Align.START)
        b2.connect("clicked", lambda *_: self.mark_same(
            [d["id"] for d in sel]))
        self.details.append(b2)

    def goto(self, fid):
        self.filters.pop("similar", None)
        self.search.set_text("")
        self.filters = {}
        self.update_chips()
        self.refresh_results(keep_id=fid)

    def find_similar(self, d):
        full = self.db.execute("SELECT * FROM files WHERE id=?",
                               (d["id"],)).fetchone()
        sim = core.similar(self.db, full, 200)
        self.filters = {"similar": ({d["id"]} | {r["id"] for _s, _w, r in
                                                 sim}, d["title"][:40])}
        self.update_chips()
        self.refresh_results(keep_id=d["id"])
        self.toast("%d similar" % len(sim))

    def mark_same(self, ids):
        g = core.mark_same(self.db, ids)
        keep = [r for r, b in core.same_group(self.db, g) if b] if g else []
        self.on_selected()
        if keep:
            self.toast("Marked as the same movie; keep: %s %s" % (
                self.labels.get(keep[0]["disk_id"], ""),
                keep[0]["resolution"]))

    def mark_different(self, ids):
        for i, a in enumerate(ids):
            for b in ids[i + 1:]:
                core.mark_different(self.db, a, b)
        self.on_selected()
        self.toast("Will not be suggested again")

    # ---- studios

    def _studio_picker(self, heading, body, initial, ok_label, on_ok,
                       check_label=None):
        dlg = Adw.AlertDialog(heading=heading, body=body)
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        entry = Gtk.Entry(text=initial, placeholder_text="studio name",
                          activates_default=True)
        box.append(entry)
        lb = Gtk.ListBox(selection_mode=Gtk.SelectionMode.NONE)
        lb.add_css_class("boxed-list")
        studios = [r[0] for r in self.db.execute(
            "SELECT studio FROM files WHERE studio != '' GROUP BY studio "
            "ORDER BY count(*) DESC")]
        for st in studios:
            row = Gtk.ListBoxRow(child=Gtk.Label(label=st, xalign=0,
                                                 margin_start=8, margin_top=4,
                                                 margin_bottom=4))
            row.value = st
            lb.append(row)
        lb.set_filter_func(lambda r: not entry.get_text().strip() or
                           core.norm(entry.get_text()) in core.norm(r.value)
                           or r.value == initial)
        entry.connect("changed", lambda *_: lb.invalidate_filter())
        lb.connect("row-activated", lambda _l, r: entry.set_text(r.value))
        box.append(Gtk.ScrolledWindow(child=lb, min_content_height=180,
                                      max_content_height=240,
                                      propagate_natural_height=True))
        chk = None
        if check_label:
            chk = Gtk.CheckButton(label=check_label, active=False)
            box.append(chk)
        dlg.set_extra_child(box)
        dlg.add_response("cancel", "Cancel")
        dlg.add_response("ok", ok_label)
        dlg.set_response_appearance("ok", Adw.ResponseAppearance.SUGGESTED)
        dlg.set_default_response("ok")

        def done(dl, res):
            if dl.choose_finish(res) == "ok" and entry.get_text().strip():
                on_ok(entry.get_text().strip(),
                      chk.get_active() if chk else False)
        dlg.choose(self, None, done)

    def move_selected(self, sel=None):
        sel = sel or self.selected_all()
        if not sel:
            return
        cur = sel[0]["studio"] if len({d["studio"] for d in sel}) == 1 else ""

        def ok(studio, _chk):
            n = core.studio_move(self.db, [d["id"] for d in sel], studio)
            self.refresh_all()
            self.toast("%d movie(s) moved to %s" % (n, studio))
        self._studio_picker(
            "Move %d movie(s) to studio" % len(sel),
            "Pick a studio or type a new name. These movies keep it in "
            "later scans.", cur, "Move", ok)

    def merge_studio(self, src, dst=None, rename=False):
        n = core.studio_count(self.db, src)
        verb = "Rename" if rename else "Merge"

        def ok(target, also_folders):
            if target == src:
                return
            if also_folders:
                self._confirm_folders(src, target, n)
            else:
                m = core.studio_merge(self.db, src, target)
                self.refresh_all()
                self.toast("%d movie(s): %s → %s" % (m, src, target))
        self._studio_picker(
            "%s studio “%s”" % (verb, src),
            "%d movie(s) of “%s” go to the studio below, now and in every "
            "later scan of any disk (folders named “%s” included)."
            % (n, src, src), dst or (src if rename else ""), verb, ok,
            "Also rename the folder “%s” on the mounted disks" % src)

    def _confirm_folders(self, src, dst, n):
        plan = core.plan_folder_renames(self.db, src, dst, self.online)
        lines = []
        for did, o, nw, a, b, prob in plan:
            lines.append("%s → %s%s" % (a or "%s: %s" % (
                self.labels.get(did, did), o), os.path.basename(b or nw),
                "   (skipped: %s)" % prob if prob else ""))
        doable = [t for t in plan if not t[5]]
        dlg = Adw.AlertDialog(
            heading="Rename folders on the disk?",
            body=("These folders would be renamed:\n\n" + "\n".join(lines)
                  if lines else "No folder named “%s” on the mounted disks."
                  % src) + "\n\nThe %d movie(s) are merged into “%s” "
            "either way." % (n, dst))
        dlg.add_response("cancel", "Cancel")
        dlg.add_response("merge", "Merge only")
        if doable:
            dlg.add_response("rename", "Rename %d folder(s)" % len(doable))
            dlg.set_response_appearance("rename",
                                        Adw.ResponseAppearance.DESTRUCTIVE)

        def done(dl, res):
            r = dl.choose_finish(res)
            if r in ("merge", "rename"):
                core.studio_merge(self.db, src, dst)
                msg = "%s → %s" % (src, dst)
                if r == "rename":
                    try:
                        k = core.rename_folders(self.db, plan, src, dst)
                        msg += ", %d folder(s) renamed" % k
                    except OSError as e:
                        msg += ", rename failed: %s" % e.strerror
                self.refresh_all()
                self.toast(msg)
        dlg.choose(self, None, done)

    def show_suggestions(self):
        sug = core.studio_suggestions(self.db)
        dlg = Adw.Dialog(title="Look-alike studio names",
                         content_width=560, content_height=480)
        tv = Adw.ToolbarView()
        tv.add_top_bar(Adw.HeaderBar())
        page = Adw.PreferencesPage()
        g = Adw.PreferencesGroup(
            description="Probably the same studio, spelled differently. "
            "Merging keeps working for later scans." if sug else
            "No studio names look alike.")
        for x, nx, y, ny, sc in sug:
            ar = Adw.ActionRow(
                title=GLib.markup_escape_text("%s (%d)  ↔  %s (%d)" % (
                    x, nx, y, ny)),
                subtitle="%d%% alike" % round(sc * 100))
            for a, b in ((x, y), (y, x)):
                btn = Gtk.Button(label="→ %s" % b[:24],
                                 valign=Gtk.Align.CENTER,
                                 tooltip_text="Merge %s into %s" % (a, b))
                btn.add_css_class("flat")
                btn.connect("clicked", lambda *_x, a=a, b=b: (
                    dlg.close(), self.merge_studio(a, b)))
                ar.add_suffix(btn)
            g.add(ar)
        page.add(g)
        tv.set_content(page)
        dlg.set_child(tv)
        dlg.present(self)

    def show_reloads(self):
        groups = core.rereleases(self.db)
        dlg = Adw.Dialog(title="Possible re-releases",
                         content_width=760, content_height=640)
        tv = Adw.ToolbarView()
        tv.add_top_bar(Adw.HeaderBar())
        page = Adw.PreferencesPage()
        if not groups:
            page.add(Adw.PreferencesGroup(
                description="No probable re-releases found."))
        for gi_, grp in enumerate(groups[:300]):
            ids = [r["id"] for r in grp["rows"]]
            g = Adw.PreferencesGroup(
                title=GLib.markup_escape_text("%d%%  %s" % (
                    round(grp["score"] * 100), grp["rows"][0]["title"][:60])),
                description=GLib.markup_escape_text(
                    ", ".join(grp["why"]) +
                    ("  · marked as the same" if grp["confirmed"] else "")))
            hdr = Gtk.Box(spacing=4)
            for label, fn in (("Show", lambda ids=ids, t=grp["rows"][0][
                    "title"]: (dlg.close(), self._show_ids(ids, t))),
                    ("Same", lambda ids=ids: self.mark_same(ids)),
                    ("Different", lambda ids=ids: self.mark_different(ids))):
                b = Gtk.Button(label=label)
                b.add_css_class("flat")
                b.connect("clicked", lambda *_x, fn=fn: fn())
                hdr.append(b)
            g.set_header_suffix(hdr)
            best = core.best_copy(grp["rows"])["id"]
            for r in grp["rows"]:
                cd = core.row_dict(r, self.online, self.labels)
                g.add(Adw.ActionRow(
                    title=GLib.markup_escape_text(cd["title"]),
                    subtitle=GLib.markup_escape_text(
                        "#%d  %s  %s  %s%s" % (
                            cd["id"], cd["disk"], cd["resolution"] or "?",
                            core.human(cd["size"]),
                            "  · best copy" if r["id"] == best else ""))))
            page.add(g)
        tv.set_content(page)
        dlg.set_child(tv)
        dlg.present(self)

    def _show_ids(self, ids, title):
        self.filters = {"similar": (set(ids), title[:40])}
        self.update_chips()
        self.refresh_results()

    def purge_missing(self):
        n = self.db.execute("SELECT count(*) FROM files WHERE missing_since "
                            "IS NOT NULL").fetchone()[0]
        if not n:
            self.toast("No entries are marked missing")
            return
        dlg = Adw.AlertDialog(
            heading="Delete %d missing entr%s?" % (n, "y" if n == 1
                                                   else "ies"),
            body="These files were not found by the last error-free scan "
            "of their disk. Only the catalog entries are deleted; this "
            "cannot be undone (a later scan adds files that are back).")
        dlg.add_response("cancel", "Cancel")
        dlg.add_response("purge", "Delete entries")
        dlg.set_response_appearance("purge",
                                    Adw.ResponseAppearance.DESTRUCTIVE)

        def done(dl, res):
            if dl.choose_finish(res) == "purge":
                k = core.purge_missing(self.db)
                self.refresh_all()
                self.toast("%d entries deleted" % k)
        dlg.choose(self, None, done)

    def _open_log(self):
        p = core.log_path(self.db)
        if os.path.exists(p):
            self._launch(p)
        else:
            self.toast("No scan log yet")

    def _launch(self, path):
        try:
            Gio.AppInfo.launch_default_for_uri(
                Gio.File.new_for_path(path).get_uri(), None)
        except GLib.Error as e:
            self.toast("Cannot open: %s" % e.message)

    def play(self, d):
        if d.get("network") and d["online"]:
            try:
                Gio.AppInfo.launch_default_for_uri(d["path"], None)
            except GLib.Error as e:
                self.toast("Cannot play: %s" % e.message)
        elif d["online"] and os.path.exists(d["path"]):
            self._launch(d["path"])
        else:
            self.toast("%s is not %s" % (d["disk"], "reachable" if
                                          d.get("network") else "mounted"))

    def open_folder(self, d):
        if d["online"] and not d.get("network"):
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

    def add_network_source(self):
        dlg = Adw.Dialog(title="Add network source", content_width=560,
                         content_height=440)
        tv = Adw.ToolbarView()
        tv.add_top_bar(Adw.HeaderBar())
        page = Adw.PreferencesPage()
        found = Adw.PreferencesGroup(
            title="Media servers on the network",
            description="Searching (SSDP)…")
        spin = Gtk.Spinner(spinning=True)
        found.set_header_suffix(spin)
        page.add(found)
        manual = Adw.PreferencesGroup(title="Or by address")
        addr = Adw.EntryRow(title="Address of the media server (e.g. "
                            "192.168.0.50)")
        go = Gtk.Button(label="Scan", valign=Gtk.Align.CENTER)
        go.add_css_class("suggested-action")
        addr.add_suffix(go)
        manual.add(addr)
        page.add(manual)
        tv.set_content(page)
        dlg.set_child(tv)

        def start(host):
            if host:
                dlg.close()
                self.run_scan([host], "scan-dlna")
        go.connect("clicked", lambda *_: start(addr.get_text().strip()))
        addr.connect("entry-activated",
                     lambda *_: start(addr.get_text().strip()))

        def show(servers):
            spin.set_spinning(False)
            found.set_description(
                "Pick one to add its videos to the catalog." if servers
                else "None answered. Enter the address below.")
            import urllib.parse
            for d in servers:
                host = urllib.parse.urlparse(d["location"]).hostname
                row = Adw.ActionRow(
                    title=GLib.markup_escape_text(d["name"]),
                    subtitle=GLib.markup_escape_text(
                        "%s  ·  %s" % (d["model"], d["location"])))
                b = Gtk.Button(label="Scan", valign=Gtk.Align.CENTER)
                b.connect("clicked", lambda *_a, h=host: start(h))
                row.add_suffix(b)
                found.add(row)
            return False

        def work():
            try:
                servers = core.find_dlna_server(None, 3.0)
            except OSError:
                servers = []
            GLib.idle_add(show, servers)
        threading.Thread(target=work, daemon=True).start()
        dlg.present(self)

    def run_scan(self, roots, command="scan"):
        if self.scanning:
            self.toast("A scan is already running")
            return
        self.scanning = True
        self.spinner.start()
        self.rescan_btn.set_sensitive(False)
        self.wtitle.set_subtitle("Scanning…")
        cmd = ["nice", "-n", "19", sys.executable, CORE, "--db", self.dbpath,
               command] + roots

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
        elif rc == 3:
            t = Adw.Toast(title=GLib.markup_escape_text(
                "Scan done with errors, nothing was removed: " +
                "; ".join(msg)), timeout=0, button_label="Scan log")
            t.connect("button-clicked", lambda *_: self._open_log())
            self.toasts.add_toast(t)
        elif rc == 75:
            self.toast("Another scan of the catalog is running")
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
