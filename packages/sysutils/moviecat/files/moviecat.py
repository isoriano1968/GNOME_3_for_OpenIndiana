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

"""moviecat - a private, local catalog of the video files on your disks.

Everything stays on this machine: no network access except the optional
search page, which listens on 127.0.0.1 only.  Python 3.9+ stdlib only.

  moviecat scan [ROOT...]      catalog ROOTs (no ROOT: re-scan known roots)
  moviecat find WORDS...       fuzzy search (case/punctuation/typos)
  moviecat studio NAME         list a studio's / site's movies
  moviecat dupes [--similar]   same file on several disks (or same scene)
  moviecat stats               counts, sizes, top studios
  moviecat disks               known disks, online or not, plus new mounts
  moviecat serve [--open]      search page on http://127.0.0.1:8765/
"""

import argparse
import difflib
import hashlib
import html
import json
import os
import re
import sqlite3
import subprocess
import sys
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, HTTPServer

VERSION = "1.0"
VIDEO_EXT = {".mp4", ".mkv", ".avi", ".wmv", ".mov", ".m4v", ".webm",
             ".mpg", ".mpeg", ".flv", ".ts"}
CHUNK = 1 << 20
MANUAL = "manual"          # disk id of entries added by hand
DEFAULT_DB = os.path.join(os.path.expanduser("~"), "Documents",
                          "MovieCatalog", "movies.db")

# Folder names that say nothing about the studio.
GENERIC_DIRS = {
    "videos", "video", "movies", "movie", "films", "film", "downloads",
    "download", "documents", "media", "misc", "new", "old", "other",
    "others", "temp", "tmp", "sort", "unsorted", "to sort", "incoming",
    "complete", "completed", "torrents", "clips", "scenes", "xxx", "porn",
    "private", "backup", "export", "home", "data", "storage", "files",
}
# Words that are never part of a performer's name.
NOT_NAMES = {
    "the", "a", "an", "and", "with", "in", "on", "at", "of", "for", "to",
    "her", "his", "my", "your", "new", "first", "big", "huge", "hot",
    "sexy", "young", "teen", "milf", "mature", "amateur", "pov", "hd",
    "uhd", "fhd", "sd", "xxx", "anal", "sex", "rough", "hard", "hardcore",
    "deep", "balls", "bbc", "dp", "dap", "dvp", "atm", "gape", "gapes",
    "cum", "creampie", "facial", "swallow", "mouth", "pussy", "no",
    "threesome", "foursome", "gangbang", "interracial", "lesbian", "solo",
    "blowjob", "fuck", "fucked", "fucks", "fucking", "goes", "gets",
    "takes", "loves", "scene", "part", "vol", "episode", "ep", "reload",
    "remastered", "full", "movie", "bonus", "behind", "bts", "intro",
    "casting", "debut", "orgy", "double", "triple",
    "two", "three", "four", "squirt", "squirting", "piss", "feet",
    "fisting", "toys", "outdoor", "public", "massage", "office", "school",
    "wet", "fun", "time", "day", "night", "girl", "girls", "boy", "boys",
    "guy", "guys", "wife", "stepmom", "stepsister", "step", "mom", "sister",
    "slut", "whore", "bitch", "babe", "blonde", "brunette", "redhead",
    "latina", "asian", "ebony", "petite", "busty", "tits", "ass", "booty",
}
RES_PATTERNS = [
    (re.compile(r"(?i)(?<![a-z0-9])(4k|2160p|uhd)(?![a-z0-9])"), "4K"),
    (re.compile(r"(?i)(?<![a-z0-9])(1440p|2k)(?![a-z0-9])"), "1440p"),
    (re.compile(r"(?i)(?<![a-z0-9])(1080p|1080i|fhd|fullhd)(?![a-z0-9])"),
     "1080p"),
    (re.compile(r"(?i)(?<![a-z0-9])(720p|hd)(?![a-z0-9])"), "720p"),
    (re.compile(r"(?i)(?<![a-z0-9])(576p|540p|480p|360p|sd)(?![a-z0-9])"),
     "SD"),
]
RES_WORDS = re.compile(r"(?i)(?<![a-z0-9])(4k|2160p|uhd|1440p|2k|1080p|1080i|"
                       r"fhd|fullhd|720p|hd|576p|540p|480p|360p|sd|"
                       r"x264|x265|h264|h265|hevc|xxx|mp4|web-?dl|webrip|"
                       r"\d+fps)(?![a-z0-9])")
# Scene codes such as AB123, ABC1234, AB613m (letters + digits [+ suffix]).
CODE_RE = re.compile(r"(?<![A-Za-z0-9])([A-Z]{2,5})(\d{2,5})([a-z]?)"
                     r"(?![A-Za-z0-9])")
DATE_RE = re.compile(r"(?<!\d)(\d{2}|\d{4})[._ -](\d{2})[._ -](\d{2})(?!\d)")
XONY_RE = re.compile(r"(?i)^\d+on\d+$")


# ----------------------------------------------------------------- utils

def norm(text):
    """Lower case, ASCII-ish letters and digits, single spaces."""
    text = text.lower()
    text = re.sub(r"[^0-9a-zÀ-ɏ]+", " ", text)
    return " ".join(text.split())


def human(n):
    n = float(n or 0)
    for unit in ("B", "KB", "MB", "GB", "TB"):
        if n < 1024 or unit == "TB":
            return ("%.0f %s" if unit in ("B", "KB") else "%.1f %s") % (n, unit)
        n /= 1024


def split_tokens(stem):
    return [t for t in re.split(r"[\s._\-+,()\[\]{}]+", stem) if t]


def is_name_token(tok):
    return (len(tok) >= 2 and tok[0].isupper() and tok.isalpha()
            and tok.lower() not in NOT_NAMES)


# --------------------------------------------------------------- volumes

def read_mounts():
    """[(special, mountpoint, fstype)] for illumos (/etc/mnttab) or Linux."""
    for path in ("/etc/mnttab", "/proc/self/mounts", "/proc/mounts"):
        try:
            with open(path, "r", errors="replace") as f:
                out = []
                for line in f:
                    p = line.split()
                    if len(p) >= 3:
                        out.append((p[0], p[1].replace("\\040", " "), p[2]))
                return out
        except OSError:
            continue
    return []


def mount_of(path, mounts=None):
    path = os.path.realpath(path)
    best = None
    for special, mp, fstype in mounts or read_mounts():
        if path == mp or path.startswith(mp.rstrip("/") + "/") or mp == "/":
            if best is None or len(mp) > len(best[1]):
                best = (special, mp, fstype)
    return best or ("?", "/", "?")


def _linux_uuid(special):
    d = "/dev/disk/by-uuid"
    try:
        for u in os.listdir(d):
            if os.path.realpath(os.path.join(d, u)) == os.path.realpath(special):
                return u
    except OSError:
        pass
    return None


def volume_info(path, mounts=None):
    """A stable id and a label for the volume that holds PATH.

    ZFS: the dataset GUID.  Linux: the filesystem UUID.  Otherwise
    (pcfs/exfat/ntfs/hfs mounted under /media/<LABEL>): label plus size,
    which stays the same from one mount to the next.  Nothing is written
    to the disk.
    """
    special, mp, fstype = mount_of(path, mounts)
    try:
        st = os.statvfs(mp)
        total = st.f_blocks * st.f_frsize
    except OSError:
        total = 0
    vid = None
    label = os.path.basename(mp.rstrip("/")) or mp
    if fstype == "zfs":
        label = special
        try:
            guid = subprocess.run(
                ["zfs", "get", "-Hp", "-o", "value", "guid", special],
                capture_output=True, text=True, timeout=10).stdout.strip()
            if guid and guid != "-":
                vid = "zfs:" + guid
        except (OSError, subprocess.SubprocessError):
            pass
    elif special.startswith("/dev/"):
        u = _linux_uuid(special)
        if u:
            vid = "uuid:" + u
    if not vid:
        vid = "vol:%s:%dG" % (label, round(total / 1e9))
    return {"id": vid, "label": label, "mountpoint": mp, "fstype": fstype,
            "special": special, "total": total}


# --------------------------------------------------------------- parsing

def parse_name(relpath, root_rel):
    """Metadata from the path below the volume and the file name.

    relpath: path relative to the mount point; root_rel: the scan root
    relative to the mount point (folders above it are not studios).
    """
    parts = relpath.split("/")
    fname = parts[-1]
    stem = os.path.splitext(fname)[0]
    root_depth = len([p for p in root_rel.split("/") if p])
    dirs = [d for d in parts[root_depth:-1]
            if norm(d) and norm(d) not in GENERIC_DIRS]
    studio = dirs[0] if dirs else ""
    site = dirs[1] if len(dirs) > 1 else ""

    resolution = ""
    for rx, tag in RES_PATTERNS:
        if rx.search(stem):
            resolution = tag
            break

    code = ""
    m = CODE_RE.search(stem)
    if m and not re.match(r"(?i)^(x|h)26[45]$", m.group(0)):
        code = (m.group(1) + m.group(2)).upper()

    title = stem
    fn_studio = ""
    performers = []
    raw_perf = []

    # "[Studio] Title"
    m = re.match(r"^\s*\[([^\]]+)\]\s*(.*)$", stem)
    if m:
        fn_studio, title = m.group(1).strip(), m.group(2)
    else:
        # "Studio - Title" or "Studio - Performer - Title"
        segs = [s.strip() for s in re.split(r"\s+-\s+", stem) if s.strip()]
        if len(segs) >= 2:
            fn_studio, title = segs[0], " - ".join(segs[1:])
            if len(segs) >= 3 and looks_like_names(segs[1]):
                raw_perf.append(segs[1])
                title = " - ".join(segs[2:])
        else:
            # Scene release: Site.YY.MM.DD.First.Last.Title...
            m = DATE_RE.search(stem)
            if m and m.start() > 0:
                head = stem[:m.start()].strip("._ -")
                if head and re.match(r"^[A-Za-z0-9]+$", head):
                    fn_studio = head
                    rest = split_tokens(stem[m.end():])
                    names = []
                    for t in rest:
                        if is_name_token(t) and len(names) < 2:
                            names.append(t)
                        elif t.lower() == "and" and len(names) == 2:
                            raw_perf.append(" ".join(names))
                            names = []
                        else:
                            break
                    if len(names) == 2:
                        raw_perf.append(" ".join(names))
                    title = " ".join(rest)
            elif not studio:
                # site_name_title: first token, if the rest is long
                toks = split_tokens(stem)
                if len(toks) >= 4 and toks[0].islower() and toks[0].isalpha():
                    fn_studio = toks[0]

    toks = split_tokens(stem)
    low = [t.lower() for t in toks]
    for i, t in enumerate(low):
        # "<Name> goes ..." / "<Name> 1on1 ..." / "<Name> gets ..."
        if t in ("goes", "gets", "takes") or XONY_RE.match(t):
            raw_perf.extend(names_before(toks, i))
        # "... with <Name>" / "feat <Name>"
        if t in ("with", "feat", "ft", "featuring", "starring"):
            raw_perf.extend(names_after(toks, i + 1))
    seen = set()
    for r in raw_perf:
        for one in re.split(r"\s*(?:&|,|\band\b)\s*", r):
            one = one.replace("_", " ").replace(".", " ").strip()
            key = norm(one)
            if key and key not in seen and looks_like_names(one):
                seen.add(key)
                performers.append(one)
    if not studio:
        studio, site = fn_studio, ""
    elif fn_studio and norm(fn_studio) not in (norm(studio), norm(site)):
        site = site or fn_studio

    clean_title = RES_WORDS.sub(" ", title.replace("_", " ").replace(".", " "))
    clean_title = " ".join(clean_title.split()) or stem
    return {
        "studio": studio, "site": site, "title": clean_title,
        "performers": performers, "performers_raw": raw_perf,
        "resolution": resolution, "code": code,
    }


def looks_like_names(s):
    toks = split_tokens(s.replace("&", " "))
    toks = [t for t in toks if t.lower() != "and"]
    return 1 <= len(toks) <= 6 and all(is_name_token(t) for t in toks)


def names_before(toks, i):
    names = []
    j = i - 1
    while j >= 0 and is_name_token(toks[j]) and len(names) < 3:
        names.insert(0, toks[j])
        j -= 1
    if len(names) == 3:
        names = names[1:]
    if len(names) >= 1:
        return ["_".join(names)]
    return []


def names_after(toks, i):
    names = []
    j = i
    while j < len(toks) and is_name_token(toks[j]) and len(names) < 2:
        names.append(toks[j])
        j += 1
    return ["_".join(names)] if names else []


# -------------------------------------------------------------- database

SCHEMA = """
CREATE TABLE IF NOT EXISTS disks (
  id TEXT PRIMARY KEY, label TEXT, fstype TEXT, mountpoint TEXT,
  total INTEGER, first_seen REAL, last_scan REAL);
CREATE TABLE IF NOT EXISTS roots (
  disk_id TEXT, rel TEXT, path TEXT, PRIMARY KEY (disk_id, rel));
CREATE TABLE IF NOT EXISTS files (
  id INTEGER PRIMARY KEY, disk_id TEXT, relpath TEXT, name TEXT,
  size INTEGER, mtime REAL, fingerprint TEXT, duration REAL,
  width INTEGER, height INTEGER, studio TEXT, site TEXT, title TEXT,
  performers TEXT, performers_raw TEXT, resolution TEXT, code TEXT,
  norm TEXT, added REAL, tags TEXT DEFAULT '', notes TEXT DEFAULT '',
  rating INTEGER DEFAULT 0, edited INTEGER DEFAULT 0,
  UNIQUE (disk_id, relpath));
CREATE INDEX IF NOT EXISTS files_fp ON files (fingerprint);
CREATE INDEX IF NOT EXISTS files_studio ON files (studio);
CREATE TABLE IF NOT EXISTS meta (k TEXT PRIMARY KEY, v TEXT);
"""


def open_db(path):
    os.makedirs(os.path.dirname(os.path.abspath(path)), mode=0o700,
                exist_ok=True)
    db = sqlite3.connect(path, timeout=30)
    db.row_factory = sqlite3.Row
    db.execute("PRAGMA journal_mode=WAL")
    db.executescript(SCHEMA)
    cols = {r[1] for r in db.execute("PRAGMA table_info(files)")}
    for col, decl in (("tags", "TEXT DEFAULT ''"), ("notes", "TEXT DEFAULT ''"),
                      ("rating", "INTEGER DEFAULT 0"),
                      ("edited", "INTEGER DEFAULT 0")):
        if col not in cols:
            db.execute("ALTER TABLE files ADD COLUMN %s %s" % (col, decl))
    try:
        os.chmod(path, 0o600)
    except OSError:
        pass
    have = db.execute("SELECT v FROM meta WHERE k='fts'").fetchone()
    if have is None:
        mode = "like"
        for tok in ("trigram", "unicode61"):
            try:
                db.execute("CREATE VIRTUAL TABLE fts USING fts5(norm, "
                           "content='files', content_rowid='id', "
                           "tokenize='%s')" % tok)
                mode = tok
                break
            except sqlite3.OperationalError:
                continue
        db.execute("INSERT OR REPLACE INTO meta VALUES ('fts', ?)", (mode,))
        db.commit()
    return db


def fts_mode(db):
    r = db.execute("SELECT v FROM meta WHERE k='fts'").fetchone()
    return r[0] if r else "like"


def fts_set(db, rowid, old_norm, new_norm):
    if fts_mode(db) == "like":
        return
    if old_norm is not None:
        db.execute("INSERT INTO fts(fts, rowid, norm) VALUES('delete', ?, ?)",
                   (rowid, old_norm))
    if new_norm is not None:
        db.execute("INSERT INTO fts(rowid, norm) VALUES (?, ?)",
                   (rowid, new_norm))


def search_text(f):
    """The text the search runs on, from a files row (dict-like)."""
    g = lambda k: (f[k] if k in f.keys() and f[k] else "")
    perf = [p for p in g("performers").split(";") if p.strip()]
    base = " ".join([g("relpath"), g("title"), g("studio"), g("site"),
                     g("code"), " ".join(perf), g("resolution"), g("tags"),
                     g("notes")])
    n = norm(base)
    # squashed form too, so "janedoe" finds "Jane_Doe"
    squashed = " ".join(dict.fromkeys(
        norm(x).replace(" ", "") for x in
        [os.path.splitext(os.path.basename(g("relpath")))[0], g("title"),
         g("studio"), g("site")] + perf + g("tags").split(",") if x))
    return n + " | " + squashed


# ------------------------------------------------------------------ scan

def fingerprint(path, size):
    h = hashlib.sha1()
    h.update(str(size).encode())
    with open(path, "rb") as f:
        h.update(f.read(CHUNK))
        if size > 2 * CHUNK:
            f.seek(size - CHUNK)
            h.update(f.read(CHUNK))
    return "%d:%s" % (size, h.hexdigest()[:20])


def probe(path):
    exe = which("ffprobe")
    if not exe:
        return None, None, None
    try:
        out = subprocess.run(
            [exe, "-v", "error", "-select_streams", "v:0", "-show_entries",
             "stream=width,height:format=duration", "-of", "json", path],
            capture_output=True, text=True, timeout=60).stdout
        j = json.loads(out or "{}")
        st = (j.get("streams") or [{}])[0]
        dur = float(j.get("format", {}).get("duration") or 0) or None
        return dur, st.get("width"), st.get("height")
    except (OSError, ValueError, subprocess.SubprocessError):
        return None, None, None


_which = {}


def which(name):
    if name not in _which:
        _which[name] = None
        for d in os.environ.get("PATH", "/usr/bin").split(":") + ["/usr/bin"]:
            p = os.path.join(d, name)
            if os.access(p, os.X_OK):
                _which[name] = p
                break
    return _which[name]


def res_from_height(h):
    if not h:
        return ""
    if h >= 2000:
        return "4K"
    if h >= 1400:
        return "1440p"
    if h >= 1000:
        return "1080p"
    if h >= 700:
        return "720p"
    return "SD"


def scan_root(db, root, quiet=False):
    root = os.path.realpath(root)
    if not os.path.isdir(root):
        print("moviecat: %s: not a directory (disk not mounted?)" % root,
              file=sys.stderr)
        return
    vol = volume_info(root)
    mp = vol["mountpoint"]
    root_rel = os.path.relpath(root, mp) if root != mp else ""
    if root_rel == ".":
        root_rel = ""
    now = time.time()
    db.execute("INSERT INTO disks VALUES (?,?,?,?,?,?,?) ON CONFLICT(id) DO "
               "UPDATE SET label=excluded.label, fstype=excluded.fstype, "
               "mountpoint=excluded.mountpoint, total=excluded.total",
               (vol["id"], vol["label"], vol["fstype"], mp, vol["total"],
                now, None))
    db.execute("INSERT OR REPLACE INTO roots VALUES (?,?,?)",
               (vol["id"], root_rel, root))
    known = {r["relpath"]: r for r in db.execute(
        "SELECT * FROM files WHERE disk_id=?",
        (vol["id"],))}
    prefix = root_rel + "/" if root_rel else ""
    seen = set()
    new = changed = 0
    for dirpath, dirnames, filenames in os.walk(root, onerror=lambda e: None):
        dirnames[:] = sorted(d for d in dirnames if not d.startswith("."))
        for fn in filenames:
            if fn.startswith("._") or \
                    os.path.splitext(fn)[1].lower() not in VIDEO_EXT:
                continue
            full = os.path.join(dirpath, fn)
            try:
                st = os.stat(full)
            except OSError:
                continue
            rel = os.path.relpath(full, mp)
            seen.add(rel)
            old = known.get(rel)
            if old and old["size"] == st.st_size and \
                    abs(old["mtime"] - st.st_mtime) < 1:
                continue
            try:
                fp = fingerprint(full, st.st_size)
            except OSError as e:
                print("moviecat: %s: %s" % (full, e.strerror), file=sys.stderr)
                continue
            meta = parse_name(rel, root_rel)
            dur, w, h = probe(full)
            if h and not meta["resolution"]:
                meta["resolution"] = res_from_height(h)
            if old and old["edited"]:
                # keep what the user typed in
                for k in ("studio", "site", "title"):
                    meta[k] = old[k]
                meta["performers"] = [p.strip() for p in
                                      old["performers"].split(";") if p.strip()]
            f = dict(meta, relpath=rel, performers="; ".join(meta["performers"]),
                     tags=old["tags"] if old else "",
                     notes=old["notes"] if old else "")
            text = search_text(f)
            vals = (fn, st.st_size, st.st_mtime, fp, dur, w, h, meta["studio"],
                    meta["site"], meta["title"],
                    "; ".join(meta["performers"]),
                    "; ".join(meta["performers_raw"]), meta["resolution"],
                    meta["code"], text)
            if old:
                db.execute("UPDATE files SET name=?, size=?, mtime=?, "
                           "fingerprint=?, duration=?, width=?, height=?, "
                           "studio=?, site=?, title=?, performers=?, "
                           "performers_raw=?, resolution=?, code=?, norm=? "
                           "WHERE id=?", vals + (old["id"],))
                fts_set(db, old["id"], old["norm"], text)
                changed += 1
            else:
                cur = db.execute(
                    "INSERT INTO files (disk_id, relpath, name, size, mtime, "
                    "fingerprint, duration, width, height, studio, site, "
                    "title, performers, performers_raw, resolution, code, "
                    "norm, added) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                    (vol["id"], rel) + vals + (now,))
                fts_set(db, cur.lastrowid, None, text)
                new += 1
            if (new + changed) % 200 == 0:
                db.commit()
                if not quiet:
                    print("  ... %d files" % (new + changed), file=sys.stderr)
    gone = 0
    for rel, r in known.items():
        if rel.startswith(prefix) and rel not in seen and not r["edited"]:
            fts_set(db, r["id"], r["norm"], None)
            db.execute("DELETE FROM files WHERE id=?", (r["id"],))
            gone += 1
    db.execute("UPDATE disks SET last_scan=? WHERE id=?", (now, vol["id"]))
    db.commit()
    if not quiet:
        print("%s [%s]: %d new, %d changed, %d removed, %d unchanged"
              % (root, vol["label"], new, changed, gone,
                 len(seen) - new - changed))


def learn_studios(db):
    """Files without a studio get the one other files with the same scene
    code prefix are filed under (from folders or file names)."""
    votes = {}
    for r in db.execute("SELECT code, studio FROM files "
                        "WHERE code != '' AND studio != ''"):
        p = re.match(r"[A-Z]+", r["code"]).group(0)
        votes.setdefault(p, {}).setdefault(r["studio"], 0)
        votes[p][r["studio"]] += 1
    for r in db.execute("SELECT * FROM files "
                        "WHERE code != '' AND studio = ''").fetchall():
        p = re.match(r"[A-Z]+", r["code"]).group(0)
        if p in votes:
            st = max(votes[p].items(), key=lambda kv: kv[1])[0]
            text = search_text(dict(dict(r), studio=st))
            db.execute("UPDATE files SET studio=?, norm=? WHERE id=?",
                       (st, text, r["id"]))
            fts_set(db, r["id"], r["norm"], text)
    db.commit()


# ----------------------------------------------------------------- edits

EDITABLE = ("title", "studio", "site", "performers", "tags", "notes",
            "rating")


def update_meta(db, fid, fields):
    """Store user edits; a re-scan keeps them."""
    old = db.execute("SELECT * FROM files WHERE id=?", (fid,)).fetchone()
    if old is None:
        return
    f = dict(old)
    f.update({k: v for k, v in fields.items() if k in EDITABLE})
    f["rating"] = int(f.get("rating") or 0)
    text = search_text(f)
    db.execute("UPDATE files SET title=?, studio=?, site=?, performers=?, "
               "tags=?, notes=?, rating=?, norm=?, edited=1 WHERE id=?",
               tuple(f[k] for k in EDITABLE) + (text, fid))
    fts_set(db, fid, old["norm"], text)
    db.commit()


def add_manual(db, fields):
    """A movie entered by hand (e.g. on a disk that is never attached
    here, a DVD, or a disk not scanned yet).  Returns its id."""
    db.execute("INSERT OR IGNORE INTO disks VALUES (?,?,?,?,?,?,?)",
               (MANUAL, "(entered by hand)", "-", "", 0, time.time(), None))
    where = fields.get("location") or ""
    rel = "%s#%d" % (where or "manual", int(time.time() * 1000))
    f = {k: fields.get(k, "") for k in EDITABLE}
    f["rating"] = int(f["rating"] or 0)
    f.update(relpath=where, code="", resolution=fields.get("resolution", ""))
    text = search_text(f)
    cur = db.execute(
        "INSERT INTO files (disk_id, relpath, name, size, mtime, fingerprint, "
        "studio, site, title, performers, performers_raw, resolution, code, "
        "norm, added, tags, notes, rating, edited) VALUES "
        "(?,?,?,?,?,?,?,?,?,?,'',?,'',?,?,?,?,?,1)",
        (MANUAL, rel, where, int(fields.get("size") or 0), 0, "manual:" + rel,
         f["studio"], f["site"], f["title"], f["performers"],
         f["resolution"], text, time.time(), f["tags"], f["notes"],
         f["rating"]))
    fts_set(db, cur.lastrowid, None, text)
    db.commit()
    return cur.lastrowid


def delete_entry(db, fid):
    """Forget a catalog entry (never touches the file itself)."""
    r = db.execute("SELECT norm FROM files WHERE id=?", (fid,)).fetchone()
    if r:
        fts_set(db, fid, r["norm"], None)
        db.execute("DELETE FROM files WHERE id=?", (fid,))
        db.commit()


def copies_of(db, row):
    """Other entries with the same content, or the same scene code."""
    out = db.execute("SELECT * FROM files WHERE fingerprint=? AND id!=?",
                     (row["fingerprint"], row["id"])).fetchall()
    if row["code"]:
        ids = {r["id"] for r in out}
        out += [r for r in db.execute(
            "SELECT * FROM files WHERE code=? AND id!=?",
            (row["code"], row["id"])) if r["id"] not in ids]
    return out


# ----------------------------------------------------------------- query

def online_disks(db):
    """{disk_id: current mountpoint} for the cataloged disks mounted now."""
    mounts = read_mounts()
    out = {}
    media = [mp for _, mp, _ in mounts
             if mp.startswith(("/media/", "/mnt/", "/run/media/", "/Volumes/"))]
    for d in db.execute("SELECT id, mountpoint FROM disks WHERE id != ?",
                        (MANUAL,)):
        cands = [d["mountpoint"]] + media
        for mp in dict.fromkeys(cands):
            if os.path.isdir(mp) and volume_info(mp, mounts)["id"] == d["id"]:
                out[d["id"]] = mp
                break
    return out


def row_dict(r, online, labels):
    mp = online.get(r["disk_id"])
    return {
        "title": r["title"], "studio": r["studio"], "site": r["site"],
        "performers": r["performers"], "resolution": r["resolution"],
        "code": r["code"], "name": r["name"], "size": r["size"],
        "disk": labels.get(r["disk_id"], r["disk_id"]),
        "online": bool(mp), "relpath": r["relpath"],
        "path": (os.path.join(mp, r["relpath"]) if mp else
                 r["relpath"].split("#")[0] if r["disk_id"] == MANUAL
                 else r["relpath"]),
        "duration": r["duration"], "id": r["id"], "tags": r["tags"],
        "notes": r["notes"], "rating": r["rating"],
        "manual": r["disk_id"] == MANUAL,
    }


def find(db, query, limit=50, fuzzy=None):
    words = norm(query).split()
    if not words:
        return []
    mode = fts_mode(db)
    rows = []
    if mode == "trigram" and all(len(w) >= 3 for w in words):
        q = " AND ".join('"%s"' % w for w in words)
        rows = db.execute("SELECT f.* FROM fts JOIN files f ON f.id=fts.rowid "
                          "WHERE fts MATCH ? LIMIT ?", (q, limit * 4)).fetchall()
    else:
        sql = " AND ".join("norm LIKE ?" for _ in words)
        rows = db.execute("SELECT * FROM files WHERE " + sql + " LIMIT ?",
                          ["%" + w + "%" for w in words] + [limit * 4]
                          ).fetchall()
    scored = [(1.0, r) for r in rows]
    if fuzzy or (fuzzy is None and not rows):
        scored = fuzzy_find(db, words, limit)
    scored.sort(key=lambda sr: (-sr[0], sr[1]["studio"] or "~",
                                sr[1]["title"].lower()))
    return scored[:limit]


def fuzzy_find(db, words, limit):
    """Typo-tolerant: every query word must be close to a word in the
    entry (difflib ratio), candidates from shared trigrams when FTS5
    trigram is there, else from the whole table."""
    mode = fts_mode(db)
    if mode == "trigram":
        grams = set()
        for w in words:
            grams.update(w[i:i + 3] for i in range(max(1, len(w) - 2)))
        q = " OR ".join('"%s"' % g for g in grams if len(g) == 3)
        rows = db.execute("SELECT f.* FROM fts JOIN files f ON f.id=fts.rowid "
                          "WHERE fts MATCH ?", (q,)).fetchall() if q else []
        # swapped letters ("jnae") share no trigram: then look at all
        if not rows:
            rows = db.execute("SELECT * FROM files").fetchall()
    else:
        rows = db.execute("SELECT * FROM files").fetchall()
    out = []
    for r in rows:
        toks = set(r["norm"].replace("|", " ").split())
        total = 0.0
        ok = True
        for w in words:
            if any(w in t for t in toks):
                best = 1.0
            else:
                best = 0.0
                for t in toks:
                    if len(t) > len(w) + 2:
                        t = t[:len(w)]      # typo in a partial word
                    if abs(len(t) - len(w)) > max(2, len(w) // 3):
                        continue
                    sm = difflib.SequenceMatcher(None, w, t)
                    if sm.real_quick_ratio() > best and sm.quick_ratio() > best:
                        best = max(best, sm.ratio())
            if best < 0.75:
                ok = False
                break
            total += best
        if ok:
            out.append((total / len(words), r))
    return out


def print_rows(rows, online, labels, long=False):
    if not rows:
        print("nothing found")
        return
    for score, r in rows:
        d = row_dict(r, online, labels)
        mark = "on " if d["online"] else "off"
        bits = [d["studio"] + ("/" + d["site"] if d["site"] else "")]
        if d["performers"]:
            bits.append(d["performers"])
        if d["resolution"]:
            bits.append(d["resolution"])
        print("%s %-60s %s" % (mark, d["title"][:60],
                               human(d["size"]) if d["size"] else ""))
        print("     %s  [%s] %s" % (" | ".join(b for b in bits if b),
                                     d["disk"], d["path"] if long or
                                     d["manual"] else d["relpath"]))
        if score < 1.0:
            print("     (fuzzy %.0f%%)" % (score * 100))


def labels_of(db):
    return {d["id"]: d["label"] for d in db.execute("SELECT id, label "
                                                    "FROM disks")}


# ------------------------------------------------------------------- web

PAGE = """<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>moviecat</title>
<meta name="referrer" content="no-referrer">
<style>
body{font:14px sans-serif;margin:1.5em;background:#fafafa;color:#222}
input{font-size:18px;width:28em;padding:.3em}
label{margin-left:1em}
table{border-collapse:collapse;margin-top:1em;width:100%}
th,td{text-align:left;padding:.25em .5em;border-bottom:1px solid #ddd;
vertical-align:top}
th{background:#eee}
td.p{font-family:monospace;font-size:12px;color:#555;word-break:break-all}
.on{color:#080;font-weight:bold}.off{color:#a00}
#n{color:#666;margin-left:1em}
</style></head><body>
<h2>moviecat</h2>
<input id="q" autofocus placeholder="title, studio, performer, code ...">
<label><input type="checkbox" id="fz"> fuzzy</label><span id="n"></span>
<table><thead><tr><th>Title</th><th>Studio</th><th>Performers</th>
<th>Res</th><th>Size</th><th>Disk</th><th>Path</th></tr></thead>
<tbody id="r"></tbody></table>
<script>
var t=null,q=document.getElementById('q'),fz=document.getElementById('fz');
function esc(s){return String(s==null?'':s).replace(/[&<>"]/g,function(c){
return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c];});}
function go(){var v=q.value.trim();if(!v){document.getElementById('r')
.innerHTML='';document.getElementById('n').textContent='';return;}
fetch('/api/find?q='+encodeURIComponent(v)+(fz.checked?'&fuzzy=1':''))
.then(function(r){return r.json();}).then(function(j){var h='';
j.results.forEach(function(x){h+='<tr><td>'+esc(x.title)+'</td><td>'+
esc(x.studio)+(x.site?' / '+esc(x.site):'')+'</td><td>'+esc(x.performers)+
'</td><td>'+esc(x.resolution)+'</td><td>'+esc(x.hsize)+'</td><td class="'+
(x.online?'on':'off')+'">'+esc(x.disk)+(x.online?' (mounted)':' (offline)')+
'</td><td class="p">'+esc(x.path)+'</td></tr>';});
document.getElementById('r').innerHTML=h;
document.getElementById('n').textContent=j.results.length+' found'+
(j.fuzzy?' (fuzzy)':'');});}
q.addEventListener('input',function(){clearTimeout(t);t=setTimeout(go,200);});
fz.addEventListener('change',go);
</script></body></html>
"""


def serve(dbpath, port, open_browser):
    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def send(self, code, ctype, body):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Security-Policy",
                             "default-src 'self'; script-src 'unsafe-inline';"
                             " style-src 'unsafe-inline'")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            u = urllib.parse.urlparse(self.path)
            if u.path == "/":
                return self.send(200, "text/html; charset=utf-8",
                                 PAGE.encode())
            if u.path == "/api/find":
                qs = urllib.parse.parse_qs(u.query)
                q = (qs.get("q") or [""])[0]
                fz = (qs.get("fuzzy") or [""])[0] == "1"
                db = open_db(dbpath)
                try:
                    rows = find(db, q, 200, True if fz else None)
                    online = online_disks(db)
                    labels = labels_of(db)
                    res = []
                    fuzzy = False
                    for s, r in rows:
                        d = row_dict(r, online, labels)
                        d["hsize"] = human(d["size"])
                        fuzzy = fuzzy or s < 1.0
                        res.append(d)
                finally:
                    db.close()
                return self.send(200, "application/json",
                                 json.dumps({"results": res,
                                             "fuzzy": fuzzy}).encode())
            self.send(404, "text/plain", b"not found")

    srv = HTTPServer(("127.0.0.1", port), H)
    url = "http://127.0.0.1:%d/" % port
    print("moviecat: search page on %s (Ctrl-C to stop)" % url)
    if open_browser:
        try:
            subprocess.Popen(["xdg-open", url], stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL)
        except OSError:
            pass
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


# ------------------------------------------------------------------ main

def cmd_disks(db):
    online = online_disks(db)
    print("%-3s %-28s %-6s %7s %9s %s" % ("", "disk", "fs", "movies", "size",
                                         "mounted at / last scan"))
    for d in db.execute("SELECT d.*, (SELECT count(*) FROM files f WHERE "
                        "f.disk_id=d.id) n, (SELECT sum(size) FROM files f "
                        "WHERE f.disk_id=d.id) s FROM disks d ORDER BY label"):
        mp = online.get(d["id"])
        when = time.strftime("%Y-%m-%d %H:%M",
                             time.localtime(d["last_scan"] or 0))
        if d["id"] == MANUAL:
            print("%-3s %-28s %-6s %7d %9s %s" % ("-", d["label"], "-",
                                                 d["n"], "", "entered by hand"))
            continue
        print("%-3s %-28s %-6s %7d %9s %s" % (
            "on" if mp else "off", d["label"][:28], d["fstype"], d["n"],
            human(d["s"]), (mp + "  " if mp else "") + "scanned " + when))
    known = set(online.values())
    extra = [mp for sp, mp, fs in read_mounts()
             if (mp.startswith("/media/") or mp.startswith("/mnt/")
                 or mp.startswith("/run/media/")) and mp not in known]
    for mp in extra:
        print("new %-28s mounted at %s, not cataloged: moviecat scan %s"
              % (os.path.basename(mp), mp, mp))


def cmd_stats(db):
    n, s = db.execute("SELECT count(*), sum(size) FROM files").fetchone()
    nd = db.execute("SELECT count(*) FROM disks").fetchone()[0]
    nfp = db.execute("SELECT count(*) FROM (SELECT fingerprint FROM files "
                     "GROUP BY fingerprint HAVING count(*) > 1)").fetchone()[0]
    print("%d movies, %s, on %d disk(s); %d file(s) exist more than once"
          % (n, human(s), nd, nfp))
    print("search: %s" % fts_mode(db))
    print("top studios:")
    for r in db.execute("SELECT CASE studio WHEN '' THEN '(unknown)' ELSE "
                        "studio END st, count(*) n, sum(size) s FROM files "
                        "GROUP BY st ORDER BY n DESC LIMIT 15"):
        print("  %6d  %9s  %s" % (r["n"], human(r["s"]), r["st"]))
    print("by resolution:")
    for r in db.execute("SELECT resolution, count(*) n FROM files "
                        "GROUP BY resolution ORDER BY n DESC"):
        print("  %6d  %s" % (r["n"], r["resolution"] or "(unknown)"))


def cmd_dupes(db, similar):
    online = online_disks(db)
    labels = labels_of(db)
    if similar:
        key = "CASE code WHEN '' THEN title ELSE code END"
        q = ("SELECT %s k FROM files GROUP BY k HAVING count(DISTINCT "
             "fingerprint) > 1" % key)
        groups = [r[0] for r in db.execute(q)]
        sel = "SELECT * FROM files WHERE %s = ? ORDER BY size DESC" % key
    else:
        groups = [r[0] for r in db.execute(
            "SELECT fingerprint FROM files GROUP BY fingerprint "
            "HAVING count(*) > 1")]
        sel = "SELECT * FROM files WHERE fingerprint = ? ORDER BY disk_id"
    for g in groups:
        rows = db.execute(sel, (g,)).fetchall()
        print("== %s (%d)" % (rows[0]["title"][:70], len(rows)))
        for r in rows:
            d = row_dict(r, online, labels)
            print("   %-3s %9s  [%s] %s" % ("on" if d["online"] else "off",
                                          human(d["size"]), d["disk"],
                                          d["path"]))
    if not groups:
        print("no duplicates")


def main(argv=None):
    ap = argparse.ArgumentParser(prog="moviecat", description=__doc__.split(
        "\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__.split("\n\n", 2)[2])
    ap.add_argument("--db", default=os.environ.get("MOVIECAT_DB", DEFAULT_DB))
    ap.add_argument("--version", action="version", version=VERSION)
    sub = ap.add_subparsers(dest="cmd")
    p = sub.add_parser("scan")
    p.add_argument("roots", nargs="*")
    p.add_argument("-q", "--quiet", action="store_true")
    p = sub.add_parser("find")
    p.add_argument("words", nargs="+")
    p.add_argument("-f", "--fuzzy", action="store_true")
    p.add_argument("-n", "--limit", type=int, default=50)
    p.add_argument("-l", "--long", action="store_true", help="full paths")
    p = sub.add_parser("studio")
    p.add_argument("name", nargs="+")
    p.add_argument("-l", "--long", action="store_true")
    p = sub.add_parser("dupes")
    p.add_argument("--similar", action="store_true",
                   help="same scene code/title, different files")
    sub.add_parser("stats")
    sub.add_parser("disks")
    p = sub.add_parser("serve")
    p.add_argument("--port", type=int, default=8765)
    p.add_argument("--open", action="store_true", help="open the browser")
    a = ap.parse_args(argv)
    if not a.cmd:
        ap.print_help()
        return 2
    if a.cmd == "serve":
        open_db(a.db).close()
        serve(a.db, a.port, a.open)
        return 0
    db = open_db(a.db)
    if a.cmd == "scan":
        roots = a.roots
        if not roots:
            roots = [r["path"] for r in db.execute("SELECT path FROM roots")
                     if os.path.isdir(r["path"])]
            if not roots:
                print("moviecat: no known root is mounted; "
                      "moviecat scan /media/<DISK>", file=sys.stderr)
                return 1
        for r in roots:
            scan_root(db, r, a.quiet)
        learn_studios(db)
    elif a.cmd == "find":
        rows = find(db, " ".join(a.words), a.limit, True if a.fuzzy else None)
        print_rows(rows, online_disks(db), labels_of(db), a.long)
    elif a.cmd == "studio":
        w = "%" + norm(" ".join(a.name)) + "%"
        rows = [(1.0, r) for r in db.execute(
            "SELECT * FROM files ORDER BY site, title")
            if norm(r["studio"]).find(w.strip("%")) >= 0
            or norm(r["site"]).find(w.strip("%")) >= 0]
        print_rows(rows, online_disks(db), labels_of(db), a.long)
        print("%d movie(s)" % len(rows))
    elif a.cmd == "dupes":
        cmd_dupes(db, a.similar)
    elif a.cmd == "stats":
        cmd_stats(db)
    elif a.cmd == "disks":
        cmd_disks(db)
    db.close()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except BrokenPipeError:
        sys.exit(0)
