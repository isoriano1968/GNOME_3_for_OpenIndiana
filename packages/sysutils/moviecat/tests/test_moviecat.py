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


if __name__ == "__main__":
    unittest.main(verbosity=2)
