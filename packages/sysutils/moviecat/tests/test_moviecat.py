#!/usr/bin/python3
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
#
# Copyright 2026 isoriano1968
#
# Tests for moviecat with synthetic file names only.
#   python3 tests/test_moviecat.py

import os
import shutil
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "files"))
import moviecat as mc  # noqa: E402


def touch(path, data=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="moviecat-test-")
        self.root = os.path.join(self.tmp, "disk")
        os.makedirs(self.root)
        self.db = mc.open_db(os.path.join(self.tmp, "cat", "movies.db"))

    def tearDown(self):
        self.db.close()
        for dp, dn, fn in os.walk(self.tmp):
            for d in dn:
                os.chmod(os.path.join(dp, d), 0o755)
        shutil.rmtree(self.tmp)

    def scan(self):
        return mc.scan_many(self.db, [self.root], quiet=True)[0][0]

    def rows(self):
        return {r["name"]: r for r in self.db.execute("SELECT * FROM files")}


class ScanSafety(Base):
    def setUp(self):
        super().setUp()
        touch(os.path.join(self.root, "StudioA", "first film.mp4"))
        touch(os.path.join(self.root, "StudioB", "second film.mkv"))
        touch(os.path.join(self.root, "StudioB", "deep", "third film.avi"))

    @unittest.skipIf(os.geteuid() == 0, "root reads everything")
    def test_unreadable_dir_keeps_entries(self):
        self.assertEqual(self.scan()["new"], 3)
        os.chmod(os.path.join(self.root, "StudioB"), 0)
        res = self.scan()
        self.assertTrue(res["errors"], "walk error must be reported")
        self.assertEqual(res["missing"], 0)
        rows = self.rows()
        self.assertEqual(len(rows), 3)
        self.assertTrue(all(r["missing_since"] is None
                            for r in rows.values()))
        with open(mc.log_path(self.db)) as f:
            log = f.read()
        self.assertIn("NOT marked missing", log)
        self.assertIn("error:", log)

    def test_removed_file_is_marked_not_deleted(self):
        self.scan()
        os.rename(os.path.join(self.root, "StudioA", "first film.mp4"),
                  os.path.join(self.tmp, "away.mp4"))
        res = self.scan()
        self.assertEqual(res["missing"], 1)
        rows = self.rows()
        self.assertEqual(len(rows), 3)
        self.assertIsNotNone(rows["first film.mp4"]["missing_since"])
        # it comes back
        os.rename(os.path.join(self.tmp, "away.mp4"),
                  os.path.join(self.root, "StudioA", "first film.mp4"))
        res = self.scan()
        self.assertEqual(res["back"], 1)
        self.assertIsNone(self.rows()["first film.mp4"]["missing_since"])
        # purge only on request
        os.remove(os.path.join(self.root, "StudioA", "first film.mp4"))
        self.scan()
        self.assertEqual(mc.purge_missing(self.db), 1)
        self.assertEqual(len(self.rows()), 2)

    def test_empty_root_marks_nothing(self):
        self.scan()
        for d in ("StudioA", "StudioB"):
            shutil.move(os.path.join(self.root, d), self.tmp)
        res = self.scan()
        self.assertEqual(res["missing"], 0)
        self.assertIn("no video files", res["note"])
        self.assertEqual(len(self.rows()), 3)

    def test_missing_root_refused(self):
        self.scan()
        shutil.rmtree(self.root)
        with self.assertRaises(mc.ScanError):
            mc.scan_root(self.db, self.root, quiet=True)
        self.assertEqual(len(self.rows()), 3)

    def test_scan_lock(self):
        import subprocess
        lock = mc.ScanLock(self.db)
        try:
            # POSIX record locks are per process: try from a second one
            code = ("import sys; sys.path.insert(0, %r); import moviecat as m;"
                    "db = m.open_db(%r)\ntry:\n m.ScanLock(db)\n"
                    "except m.ScanError:\n sys.exit(7)" % (
                        os.path.join(HERE, "..", "files"),
                        os.path.join(self.tmp, "cat", "movies.db")))
            rc = subprocess.run([sys.executable, "-c", code]).returncode
            self.assertEqual(rc, 7)
        finally:
            lock.release()


class DiskIdentity(Base):
    def add(self, did, label, total, uuid=None):
        self.db.execute("INSERT INTO disks (id, label, fstype, mountpoint, "
                        "total, uuid) VALUES (?,?,?,?,?,?)",
                        (did, label, "fuse", "/media/" + label, total, uuid))

    def vol(self, label, total, uuid=None):
        return {"id": uuid or "vol:%s:%dG" % (label, round(total / 1e9)),
                "uuid": uuid, "label": label, "fstype": "fuse",
                "mountpoint": "/media/" + label, "total": total}

    def test_size_rounding_does_not_split(self):
        self.add("vol:DATA:2000G", "DATA", 2000346411008)
        # a size that rounds to another GB value is still the same disk
        self.assertEqual(mc.resolve_disk(self.db, self.vol(
            "DATA", 2000600000000)), "vol:DATA:2000G")

    def test_uuid_learned_and_preferred(self):
        self.add("vol:DATA:2000G", "DATA", 2000346411008)
        v = self.vol("DATA", 2000346411008, "uuid:1234ABCD")
        self.assertEqual(mc.resolve_disk(self.db, v), "vol:DATA:2000G")
        self.db.execute("UPDATE disks SET uuid=? WHERE id=?",
                        ("uuid:1234ABCD", "vol:DATA:2000G"))
        # relabelled disk: found by uuid
        self.assertEqual(mc.resolve_disk(self.db, self.vol(
            "RENAMED", 2000346411008, "uuid:1234ABCD")), "vol:DATA:2000G")
        # same label and size, other serial: another disk
        self.assertIsNone(mc.resolve_disk(self.db, self.vol(
            "DATA", 2000346411008, "uuid:99999999")))


class Studios(Base):
    def test_alias_persists_across_rescans(self):
        touch(os.path.join(self.root, "AcmeFilms", "one.mp4"))
        touch(os.path.join(self.root, "AcmeFlims", "two.mp4"))
        self.scan()
        sug = mc.studio_suggestions(self.db)
        self.assertTrue(any({x, y} == {"AcmeFilms", "AcmeFlims"}
                            for x, _, y, _, _ in sug))
        self.assertEqual(mc.studio_merge(self.db, "AcmeFlims", "AcmeFilms"),
                         1)
        # a changed file and a new file in the misspelled folder
        time.sleep(1.1)
        touch(os.path.join(self.root, "AcmeFlims", "two.mp4"), b"changed")
        touch(os.path.join(self.root, "AcmeFlims", "three.mp4"))
        self.scan()
        rows = self.rows()
        for n in ("one.mp4", "two.mp4", "three.mp4"):
            self.assertEqual(rows[n]["studio"], "AcmeFilms", n)
        # on another disk too
        other = os.path.join(self.tmp, "disk2")
        touch(os.path.join(other, "AcmeFlims", "four.mp4"))
        mc.scan_many(self.db, [other], quiet=True)
        self.assertEqual(self.rows()["four.mp4"]["studio"], "AcmeFilms")
        # chained: merge the target again, the first alias follows
        mc.studio_merge(self.db, "AcmeFilms", "Acme Films")
        self.scan()
        self.assertEqual({r["studio"] for r in self.rows().values()},
                         {"Acme Films"})

    def test_studio_move_survives_rescan(self):
        touch(os.path.join(self.root, "Mixed", "a.mp4"))
        self.scan()
        fid = self.rows()["a.mp4"]["id"]
        mc.studio_move(self.db, [fid], "Right Studio")
        time.sleep(1.1)
        touch(os.path.join(self.root, "Mixed", "a.mp4"), b"new")
        self.scan()
        self.assertEqual(self.rows()["a.mp4"]["studio"], "Right Studio")

    def test_spacing_variants_suggested(self):
        touch(os.path.join(self.root, "Angel Films Original", "a.mp4"))
        touch(os.path.join(self.root, "AngelFilmsOriginal", "b.mp4"))
        self.scan()
        sug = mc.studio_suggestions(self.db)
        self.assertEqual(round(sug[0][4], 2), 1.0)

    def test_folder_rename_plan_and_apply(self):
        touch(os.path.join(self.root, "AcmeFlims", "two.mp4"))
        res = self.scan()
        online = {res["disk"]:
            mc.volume_info(self.root)["mountpoint"]}
        plan = mc.plan_folder_renames(self.db, "AcmeFlims", "AcmeFilms",
                                      online)
        self.assertEqual(len(plan), 1)
        self.assertEqual(plan[0][5], "")
        self.assertTrue(os.path.isdir(os.path.join(self.root, "AcmeFlims")))
        mc.studio_merge(self.db, "AcmeFlims", "AcmeFilms")
        self.assertEqual(mc.rename_folders(self.db, plan, "AcmeFlims",
                                           "AcmeFilms"), 1)
        self.assertTrue(os.path.isdir(os.path.join(self.root, "AcmeFilms")))
        r = self.rows()["two.mp4"]
        self.assertTrue(r["relpath"].endswith("AcmeFilms/two.mp4"))
        self.assertEqual(self.scan()["missing"], 0)
        self.assertEqual(self.scan()["new"], 0)


class Similarity(Base):
    NAMES = [
        ("StudioX", "RELOAD_Sunny_Day_Jane_Doe_goes_2on1_XY101m_4K.mp4"),
        ("StudioX", "Sunny_Day_Jane_Doe_2on1_XY101_1080p.mp4"),
        ("StudioX", "[RELOAD] Rainy Night with Kim Lee 720p.mp4"),
        ("StudioY", "Rainy Night with Kim Lee - Remastered 4K.mkv"),
        ("StudioY", "Totally Different Story Mary Major 1on1 1080p.mp4"),
        ("StudioX", "Sunny Beach Party Ann Smith 1on1 XY205.mp4"),
    ]

    def setUp(self):
        super().setUp()
        for i, (st, n) in enumerate(self.NAMES):
            touch(os.path.join(self.root, st, n), b"%d" % i * (i + 1))
        self.scan()
        self.ids = {r["name"]: r["id"] for r in self.rows().values()}

    def group_of(self, name, groups):
        for g in groups:
            if self.ids[name] in [r["id"] for r in g["rows"]]:
                return {r["name"] for r in g["rows"]}
        return set()

    def test_reloads_found(self):
        groups = mc.rereleases(self.db)
        a = self.group_of(self.NAMES[0][1], groups)
        self.assertIn(self.NAMES[1][1], a)
        self.assertNotIn(self.NAMES[5][1], a)
        b = self.group_of(self.NAMES[2][1], groups)
        self.assertIn(self.NAMES[3][1], b)
        self.assertEqual(self.group_of(self.NAMES[4][1], groups), set())

    def test_similar_reasons_and_text_query(self):
        r = self.db.execute("SELECT * FROM files WHERE id=?",
                            (self.ids[self.NAMES[0][1]],)).fetchone()
        res = mc.similar(self.db, r)
        self.assertEqual(res[0][2]["name"], self.NAMES[1][1])
        why = " ".join(res[0][1])
        self.assertIn("same scene code", why)
        self.assertIn("same performers", why)
        self.assertIn("RELOAD", why)
        res = mc.similar(self.db, "rainy nite kim lee", 5, 0.5)
        names = {x[2]["name"] for x in res}
        self.assertIn(self.NAMES[3][1], names)

    def test_mark_different_and_same(self):
        a, b = self.ids[self.NAMES[2][1]], self.ids[self.NAMES[3][1]]
        mc.mark_different(self.db, a, b)
        self.assertEqual(self.group_of(self.NAMES[2][1],
                                       mc.rereleases(self.db)), set())
        a, b = self.ids[self.NAMES[0][1]], self.ids[self.NAMES[1][1]]
        g = mc.mark_same(self.db, [a, b])
        keep = [r["name"] for r, best in mc.same_group(self.db, g) if best]
        self.assertEqual(keep, [self.NAMES[0][1]])    # the 4K copy
        grp = [x for x in mc.rereleases(self.db)
               if a in [r["id"] for r in x["rows"]]]
        self.assertTrue(grp[0]["confirmed"])


class FakeMediaServer:
    """A tiny UPnP ContentDirectory on 127.0.0.1 with synthetic items."""

    def __init__(self):
        import http.server
        import threading
        self.tree = {
            "0": [("c", "1", "Share")],
            "1": [("c", "10", "AcmeFilms"), ("c", "11", "Other")],
            "10": [("i", "100", "Sunny Day Jane Doe 1on1", 1000, "0:20:00.000"),
                   ("i", "101", "Rainy Night Kim Lee.mp4", 2000, None)],
            "11": [("i", "110", "Blue Lake Ann Smith", 3000, "0:30:00")],
        }
        self.fail = set()
        srv = self

        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def do_GET(self):
                port = self.server.server_address[1]
                body = (
                    '<?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:'
                    'device-1-0"><URLBase>http://127.0.0.1:%d/</URLBase>'
                    '<device><friendlyName>Test Server</friendlyName>'
                    '<UDN>uuid:test-1234</UDN><modelName>fake</modelName>'
                    '<serviceList><service><serviceType>urn:schemas-upnp-org'
                    ':service:ContentDirectory:1</serviceType><controlURL>'
                    '/cds</controlURL></service></serviceList></device>'
                    '</root>' % port).encode()
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_POST(self):
                import re
                from xml.sax.saxutils import escape
                data = self.rfile.read(int(self.headers["Content-Length"]))
                oid = re.search(rb"<ObjectID>(.*?)</ObjectID>", data).group(
                    1).decode()
                start = int(re.search(rb"<StartingIndex>(\d+)", data).group(1))
                if oid in srv.fail:
                    self.send_response(500)
                    self.end_headers()
                    return
                kids = srv.tree.get(oid, [])
                page = kids[start:start + 1]      # one per page: paging
                port = self.server.server_address[1]
                didl = ['<DIDL-Lite xmlns="urn:schemas-upnp-org:metadata-1-0'
                        '/DIDL-Lite/" xmlns:dc="http://purl.org/dc/elements/'
                        '1.1/" xmlns:upnp="urn:schemas-upnp-org:metadata-1-0'
                        '/upnp/">']
                for k in page:
                    if k[0] == "c":
                        didl.append('<container id="%s" parentID="%s"><dc:'
                                    'title>%s</dc:title><upnp:class>object.'
                                    'container.storageFolder</upnp:class>'
                                    '</container>' % (k[1], oid, k[2]))
                    else:
                        dur = ' duration="%s"' % k[4] if k[4] else ""
                        didl.append(
                            '<item id="%s" parentID="%s"><dc:title>%s</dc:'
                            'title><upnp:class>object.item.videoItem</upnp:'
                            'class><res protocolInfo="http-get:*:video/mp4:*"'
                            ' size="%d"%s>http://127.0.0.1:%d/web/%s.mp4</res>'
                            '</item>' % (k[1], oid, k[2], k[3], dur, port,
                                         k[1]))
                didl.append("</DIDL-Lite>")
                body = (
                    '<?xml version="1.0"?><s:Envelope xmlns:s="http://'
                    'schemas.xmlsoap.org/soap/envelope/"><s:Body><u:Browse'
                    'Response xmlns:u="urn:schemas-upnp-org:service:'
                    'ContentDirectory:1"><Result>%s</Result><NumberReturned>'
                    '%d</NumberReturned><TotalMatches>%d</TotalMatches>'
                    '</u:BrowseResponse></s:Body></s:Envelope>' % (
                        escape("".join(didl)), len(page), len(kids))).encode()
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        self.httpd = http.server.HTTPServer(("127.0.0.1", 0), H)
        self.port = self.httpd.server_address[1]
        self.t = threading.Thread(target=self.httpd.serve_forever, daemon=True)
        self.t.start()
        self.location = "http://127.0.0.1:%d/description.xml" % self.port

    def stop(self):
        self.httpd.shutdown()
        self.httpd.server_close()


class Dlna(Base):
    def setUp(self):
        super().setUp()
        self.srv = FakeMediaServer()
        self.desc = mc.dlna_description(self.srv.location)

    def tearDown(self):
        self.srv.stop()
        super().tearDown()

    def dscan(self):
        return mc.scan_many(self.db, [self.desc], quiet=True)[0][0]

    def test_scan_incremental_and_safe(self):
        self.assertEqual(self.desc["name"], "Test Server")
        res = self.dscan()
        self.assertEqual((res["found"], res["new"], res["errors"]),
                         (3, 3, []))
        rows = self.rows()
        r = rows["Sunny Day Jane Doe 1on1.mp4"]
        self.assertEqual(r["disk_id"], "dlna:uuid:test-1234")
        self.assertEqual(r["studio"], "AcmeFilms")    # share folder skipped
        self.assertEqual(r["duration"], 1200)
        self.assertTrue(r["url"].endswith("/web/100.mp4"))
        self.assertEqual(self.dscan()["new"], 0)
        # one container fails: nothing marked missing
        self.srv.fail.add("11")
        res = self.dscan()
        self.assertTrue(res["errors"])
        self.assertEqual(res["missing"], 0)
        self.srv.fail.clear()
        # an item really gone: marked missing, not deleted
        del self.srv.tree["11"][0]
        self.assertEqual(self.dscan()["missing"], 1)
        self.assertEqual(len(self.rows()), 3)

    def test_online_play_url_and_dupes(self):
        self.dscan()
        on = mc.online_disks(self.db)
        self.assertIn("dlna:uuid:test-1234", on)
        r = self.rows()["Rainy Night Kim Lee.mp4"]
        d = mc.row_dict(r, on, mc.labels_of(self.db))
        self.assertTrue(d["online"] and d["network"])
        self.assertTrue(d["path"].startswith("http://127.0.0.1:%d/"
                                             % self.srv.port))
        # the server came back on another port
        self.assertEqual(mc.dlna_play_url(
            "http://10.0.0.5:1111/web/1.mp4",
            "http://10.0.0.5:2222/description.xml"),
            "http://10.0.0.5:2222/web/1.mp4")
        # the same file on a disk: same size and name
        touch(os.path.join(self.root, "AcmeFilms", "Rainy Night Kim Lee.mp4"),
              b"y" * 2000)
        self.scan()
        groups = mc.dupe_groups(self.db)
        self.assertTrue(any(len(g) == 2 for g in groups))


    def test_share_and_server_become_one_entry(self):
        self.dscan()
        rows = self.rows()
        dl = rows["Sunny Day Jane Doe 1on1.mp4"]
        mc.update_meta(self.db, dl["id"], {"tags": "fav", "rating": 4})
        # the same storage mounted as a share: same folders, names, sizes
        touch(os.path.join(self.root, "Share", "AcmeFilms",
                           "Sunny Day Jane Doe 1on1.mp4"), b"a" * 1000)
        touch(os.path.join(self.root, "Share", "AcmeFilms",
                           "Rainy Night Kim Lee.mp4"), b"b" * 2000)
        touch(os.path.join(self.root, "Share", "Other",
                           "Blue Lake Ann Smith.mp4"), b"c" * 2999)  # size!
        res = self.scan()
        self.db.execute("UPDATE disks SET host='127.0.0.1' WHERE id=?",
                        (res["disk"],))
        self.assertEqual(mc.link_same_storage(self.db), 2)
        rows = self.db.execute("SELECT * FROM files").fetchall()
        self.assertEqual(len(rows), 4)    # 2 merged, 1 DLNA, 1 file only
        m = [r for r in rows if r["name"] == "Sunny Day Jane Doe 1on1.mp4"]
        self.assertEqual(len(m), 1)
        m = m[0]
        self.assertEqual(m["disk_id"], res["disk"])
        self.assertEqual(m["dlna_disk"], "dlna:uuid:test-1234")
        self.assertTrue(m["url"].endswith("/web/100.mp4"))
        self.assertEqual((m["tags"], m["rating"]), ("fav", 4))
        self.assertFalse(m["fingerprint"].startswith("dlna:"))
        # re-scans of both keep one entry
        self.assertEqual(self.dscan()["new"], 0)
        self.scan()
        self.assertEqual(self.db.execute("SELECT count(*) FROM files")
                         .fetchone()[0], 4)
        on = mc.online_disks(self.db)
        d = mc.row_dict(m, on, mc.labels_of(self.db))
        self.assertFalse(d["network"])           # the file is there: file
        self.assertTrue(d["path"].endswith("Sunny Day Jane Doe 1on1.mp4"))
        on.pop(res["disk"], None)                # share not mounted: stream
        d = mc.row_dict(m, on, mc.labels_of(self.db))
        self.assertTrue(d["network"] and d["path"].startswith("http://"))

    def test_gst_output_parsed(self):
        import unittest.mock as um
        out = ("Properties:\n  Duration: 0:49:43.045000000\n  Seekable: yes\n"
               "  Stream information:\n    container #0: Quicktime\n"
               "      video #1: H.264\n        Width: 1280\n"
               "        Height: 720\n")
        with um.patch.object(mc, "which", lambda n: "/x/" + n
                             if n == "gst-discoverer-1.0" else None), \
                um.patch.object(mc.subprocess, "run",
                                lambda *a, **k: um.Mock(stdout=out)):
            self.assertEqual(mc.probe("/f.mp4"), (2983.045, 1280, 720))


if __name__ == "__main__":
    unittest.main(verbosity=2)
