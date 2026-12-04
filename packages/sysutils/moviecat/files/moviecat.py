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

  moviecat scan [ROOT...]      catalog ROOTs (no ROOT: the mounted known
                               roots); never deletes, see purge-missing
  moviecat scan-dlna [HOST]    catalog a DLNA/UPnP media server (-l: list)
  moviecat find WORDS...       fuzzy search (case/punctuation/typos)
  moviecat studio NAME         list a studio's / site's movies
  moviecat studio-move IDS S   put movies (ids or a search) under studio S
  moviecat studio-merge A B    studio A becomes B, now and in later scans
  moviecat studio-rename A B   the same; --rename-folders also renames
                               the folder on the disk (asks first)
  moviecat studio-suggest      studio names that look alike
  moviecat dupes [--similar]   same file on several disks (or same scene)
  moviecat similar ID|TEXT     movies like this one (re-releases etc.)
  moviecat reloads             groups of probable re-releases
  moviecat same ID ID...       mark as the same movie (--keep ID)
  moviecat different ID ID     never suggest this pair again
  moviecat purge-missing       delete entries a scan marked missing
  moviecat stats               counts, sizes, top studios
  moviecat disks               known disks, online or not, plus new mounts
  moviecat serve [--open]      search page on http://127.0.0.1:8765/

Scans write a log: scan.log next to the database.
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

VERSION = "1.3"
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


MEDIA_DIRS = ("/media/", "/mnt/", "/run/media/", "/Volumes/")


def _run(cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True,
                              timeout=10).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return ""


def _hal_uuid(mp):
    """volume.uuid that HAL read from the disk (NTFS serial, FAT/exFAT
    volume id), looked up by mount point; no root needed."""
    for d in ("/usr/sbin", "/usr/bin"):
        find = os.path.join(d, "hal-find-by-property")
        get = os.path.join(d, "hal-get-property")
        if os.access(find, os.X_OK) and os.access(get, os.X_OK):
            for udi in _run([find, "--key", "volume.mount_point",
                             "--string", mp]).split():
                u = _run([get, "--udi", udi, "--key", "volume.uuid"])
                if u:
                    return u
            return None
    return None


def volume_info(path, mounts=None):
    """Identity and label of the volume that holds PATH.

    uuid: ZFS dataset GUID, the filesystem UUID (Linux) or the volume
    serial HAL read (illumos removable media), None if nothing is known.
    The catalog id of a new disk is built from it; label plus size is the
    fallback only.  resolve_disk() maps this to the id the catalog already
    uses for the disk, so one disk never gets two ids.  Nothing is
    written to the disk.
    """
    special, mp, fstype = mount_of(path, mounts)
    try:
        st = os.statvfs(mp)
        total = st.f_blocks * st.f_frsize
    except OSError:
        total = 0
    uuid = None
    label = os.path.basename(mp.rstrip("/")) or mp
    if fstype == "zfs":
        label = special
        guid = _run(["zfs", "get", "-Hp", "-o", "value", "guid", special])
        if guid and guid != "-":
            uuid = "zfs:" + guid
    elif special.startswith("/dev/") and os.path.isdir("/dev/disk/by-uuid"):
        u = _linux_uuid(special)
        if u:
            uuid = "uuid:" + u
    elif mp.startswith(MEDIA_DIRS):
        u = _hal_uuid(mp)
        if u:
            uuid = "uuid:" + u
    vid = uuid or "vol:%s:%dG" % (label, round(total / 1e9))
    return {"id": vid, "uuid": uuid, "label": label, "mountpoint": mp,
            "fstype": fstype, "special": special, "total": total}


def resolve_disk(db, vol):
    """The catalog id for VOL: the disk with the same uuid, else the same
    id, else (fallback for disks seen before their uuid was known) the
    same label and filesystem with a size within 1 %, unless that disk
    has a different uuid.  None if the disk is new."""
    rows = db.execute("SELECT id, label, fstype, total, uuid FROM disks "
                      "WHERE id != ?", (MANUAL,)).fetchall()
    if vol["uuid"]:
        for r in rows:
            if r["uuid"] == vol["uuid"]:
                return r["id"]
    for r in rows:
        if r["id"] == vol["id"]:
            return r["id"]
    for r in rows:
        if r["label"] == vol["label"] and r["fstype"] == vol["fstype"] and \
                r["id"].startswith("vol:") and \
                (not r["uuid"] or r["uuid"] == vol["uuid"]) and \
                abs((r["total"] or 0) - vol["total"]) <= 0.01 * max(
                    vol["total"], 1):
            return r["id"]
    return None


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
    folder_names = {_squash(studio), _squash(site)} - {""}
    if m and MARKER_RE.fullmatch(m.group(1).strip()):
        title = m.group(2)          # "[RELOAD] Title": no studio
    elif m:
        fn_studio, title = m.group(1).strip(), m.group(2)
    else:
        # "Studio - Title" or "Studio - Performer - Title"; below a studio
        # folder only when the first part is that studio
        segs = [s.strip() for s in re.split(r"\s+-\s+", stem) if s.strip()]
        if len(segs) >= 2 and (not folder_names or
                               _squash(segs[0]) in folder_names):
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

    # the folder the studio name came from (for renaming it on the disk)
    studio_dir = ""
    if dirs and studio == dirs[0]:
        studio_dir = "/".join(parts[:parts.index(dirs[0], root_depth) + 1])

    clean_title = RES_WORDS.sub(" ", title.replace("_", " ").replace(".", " "))
    clean_title = " ".join(clean_title.split()) or stem
    return {
        "studio": studio, "studio_dir": studio_dir, "site": site,
        "title": clean_title,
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
CREATE TABLE IF NOT EXISTS studio_alias (
  raw TEXT PRIMARY KEY, canonical TEXT NOT NULL, created REAL);
CREATE TABLE IF NOT EXISTS same_movie (
  fid INTEGER PRIMARY KEY, grp INTEGER NOT NULL, best INTEGER DEFAULT 0);
CREATE TABLE IF NOT EXISTS not_same (
  a INTEGER, b INTEGER, PRIMARY KEY (a, b));
"""
# columns added after 1.0: (table, column, declaration)
MIGRATIONS = [
    ("files", "tags", "TEXT DEFAULT ''"),
    ("files", "notes", "TEXT DEFAULT ''"),
    ("files", "rating", "INTEGER DEFAULT 0"),
    ("files", "edited", "INTEGER DEFAULT 0"),
    # 1.1: files that a safe re-scan did not find are kept, marked
    ("files", "missing_since", "REAL"),
    # 1.1: studio as parsed (folder/file name) and the folder it came from
    ("files", "studio_raw", "TEXT DEFAULT ''"),
    ("files", "studio_dir", "TEXT DEFAULT ''"),
    ("disks", "uuid", "TEXT"),
    # 1.2: DLNA entries: the stream URL (http-get res)
    ("files", "url", "TEXT"),
    # 1.3: the DLNA location of an entry whose file is on a disk too
    # (SMB share of the same storage): one entry, two locations
    ("files", "dlna_disk", "TEXT"),
    ("files", "dlna_rel", "TEXT"),
    ("disks", "host", "TEXT"),
    ("roots", "last_scan", "REAL"),
    ("roots", "last_found", "INTEGER"),
    ("roots", "last_errors", "INTEGER"),
]


def open_db(path):
    os.makedirs(os.path.dirname(os.path.abspath(path)), mode=0o700,
                exist_ok=True)
    db = sqlite3.connect(path, timeout=30)
    db.row_factory = sqlite3.Row
    db.execute("PRAGMA journal_mode=WAL")
    db.executescript(SCHEMA)
    for table, col, decl in MIGRATIONS:
        cols = {r[1] for r in db.execute("PRAGMA table_info(%s)" % table)}
        if col not in cols:
            db.execute("ALTER TABLE %s ADD COLUMN %s %s" % (table, col, decl))
            if (table, col) == ("files", "studio_raw"):
                # 1.0 catalogs: what is there now is what was parsed
                db.execute("UPDATE files SET studio_raw=studio "
                           "WHERE edited=0")
    db.commit()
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


PROBE = True       # scan --no-probe: no length/picture size this time


def can_probe():
    return PROBE and bool(which("ffprobe") or which("gst-discoverer-1.0"))


def probe(path):
    """(duration s, width, height) of a video, from ffprobe or, without
    it, GStreamer's gst-discoverer-1.0; (None, None, None) if neither."""
    if not PROBE:
        return None, None, None
    exe = which("ffprobe")
    if not exe:
        return _gst_probe(path)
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


def _gst_probe(path):
    exe = which("gst-discoverer-1.0")
    if not exe:
        return None, None, None
    try:
        out = subprocess.run([exe, "-v", "-t", "60", path],
                             capture_output=True, text=True,
                             timeout=90).stdout
    except (OSError, subprocess.SubprocessError):
        return None, None, None
    dur = w = h = None
    m = re.search(r"(?m)^\s*Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?)", out)
    if m:
        dur = int(m.group(1)) * 3600 + int(m.group(2)) * 60 + \
            float(m.group(3))
        dur = dur or None
    # the first video stream's Width/Height
    v = re.search(r"(?ms)video #\d+:.*?^\s*Width:\s*(\d+).*?^\s*Height:"
                  r"\s*(\d+)", out)
    if v:
        w, h = int(v.group(1)), int(v.group(2))
    return dur, w, h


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


class ScanError(Exception):
    pass


def log_path(db):
    """scan.log next to the database."""
    f = db.execute("PRAGMA database_list").fetchone()[2]
    return os.path.join(os.path.dirname(f) or ".", "scan.log")


def write_log(db, lines):
    try:
        with open(log_path(db), "a") as f:
            for line in lines:
                f.write(time.strftime("%Y-%m-%d %H:%M:%S ") + line + "\n")
        os.chmod(log_path(db), 0o600)
    except OSError:
        pass


class ScanLock:
    """One scan at a time per catalog (CLI, GUI, cron)."""

    def __init__(self, db):
        import fcntl
        self.fcntl = fcntl
        p = os.path.join(os.path.dirname(log_path(db)), "scan.lock")
        self.f = open(p, "a")
        try:
            fcntl.lockf(self.f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            self.f.close()
            raise ScanError("another scan of this catalog is running")

    def release(self):
        self.fcntl.lockf(self.f, self.fcntl.LOCK_UN)
        self.f.close()


def check_root(db, root, vol):
    """Refuse roots whose disk is not (really) mounted."""
    if root.startswith(MEDIA_DIRS) and not vol["mountpoint"].startswith(
            MEDIA_DIRS):
        raise ScanError("%s: the disk is not mounted (the folder belongs "
                        "to %s)" % (root, vol["mountpoint"]))
    old = db.execute("SELECT r.disk_id, d.label FROM roots r JOIN disks d "
                     "ON d.id=r.disk_id WHERE r.path=?", (root,)).fetchall()
    did = resolve_disk(db, vol)
    for r in old:
        if did != r["disk_id"] and r["label"] != vol["label"]:
            raise ScanError("%s was disk %s before, now %s is mounted "
                            "there; not scanned" % (root, r["label"],
                                                    vol["label"]))


def store_file(db, did, rel, root_rel, name, size, mtime, fp, dur, w, h,
               old, now, aliases, url=None):
    """Insert or update one catalog entry from what a scan found; the
    user's edits (studio, site, title, performers, tags, notes) stay.
    Returns True for an update, False for a new entry."""
    meta = parse_name(rel, root_rel)
    if h and not meta["resolution"]:
        meta["resolution"] = res_from_height(h)
    raw = meta["studio"]
    meta["studio"] = canonical_studio(aliases, raw)
    if old and old["edited"]:
        for k in ("studio", "site", "title"):
            meta[k] = old[k]
        meta["performers"] = [p.strip() for p in old["performers"].split(";")
                              if p.strip()]
    f = dict(meta, relpath=rel, performers="; ".join(meta["performers"]),
             tags=old["tags"] if old else "",
             notes=old["notes"] if old else "")
    text = search_text(f)
    vals = (name, size, mtime, fp, dur, w, h, meta["studio"], raw,
            meta["studio_dir"], meta["site"], meta["title"],
            "; ".join(meta["performers"]), "; ".join(meta["performers_raw"]),
            meta["resolution"], meta["code"], text, url)
    if old:
        db.execute("UPDATE files SET name=?, size=?, mtime=?, fingerprint=?, "
                   "duration=?, width=?, height=?, studio=?, studio_raw=?, "
                   "studio_dir=?, site=?, title=?, performers=?, "
                   "performers_raw=?, resolution=?, code=?, norm=?, "
                   "url=coalesce(?, url), missing_since=NULL WHERE id=?",
                   vals + (old["id"],))
        fts_set(db, old["id"], old["norm"], text)
        return True
    cur = db.execute(
        "INSERT INTO files (disk_id, relpath, name, size, mtime, fingerprint, "
        "duration, width, height, studio, studio_raw, studio_dir, site, "
        "title, performers, performers_raw, resolution, code, norm, url, "
        "added) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
        (did, rel) + vals + (now,))
    fts_set(db, cur.lastrowid, None, text)
    return False


def mark_missing(db, known, prefix, seen, errors, now):
    """Mark the known entries below PREFIX that this scan did not see as
    missing, but only after a walk without errors that found something.
    Returns (number marked, note)."""
    gone = [r for rel, r in known.items()
            if rel.startswith(prefix) and rel not in seen
            and not r["missing_since"]]
    note = ""
    if gone and errors:
        note = ("%d not found, NOT marked missing: %d read error(s)"
                % (len(gone), len(errors)))
        return 0, note
    if gone and not seen:
        note = ("%d not found, NOT marked missing: no video files at all "
                "below the root (not mounted or unreadable?)" % len(gone))
        return 0, note
    for r in gone:
        db.execute("UPDATE files SET missing_since=? WHERE id=?",
                   (now, r["id"]))
    if gone and len(gone) > 0.25 * max(len(seen), 1):
        note = "%d marked missing (many: check the disk)" % len(gone)
    return len(gone), note


def scan_root(db, root, quiet=False):
    """Catalog new and changed video files below ROOT.

    Files a scan does not find are never deleted: they are marked missing
    (missing_since), and only when the walk had no errors at all and found
    files, so an unreadable folder, a disk that went away during the scan
    or an empty mount point cannot wipe entries.  `moviecat purge-missing`
    removes missing entries when the user wants that.  Returns a summary.
    """
    root = os.path.realpath(root)
    if not os.path.isdir(root):
        raise ScanError("%s: not a directory (disk not mounted?)" % root)
    vol = volume_info(root)
    check_root(db, root, vol)
    mp = vol["mountpoint"]
    root_rel = os.path.relpath(root, mp) if root != mp else ""
    if root_rel == ".":
        root_rel = ""
    now = time.time()
    did = resolve_disk(db, vol)
    if did is None:
        did = vol["id"]
        db.execute("INSERT INTO disks (id, label, fstype, mountpoint, total, "
                   "first_seen, uuid) VALUES (?,?,?,?,?,?,?)",
                   (did, vol["label"], vol["fstype"], mp, vol["total"], now,
                    vol["uuid"]))
    else:
        db.execute("UPDATE disks SET label=?, fstype=?, mountpoint=?, "
                   "total=?, uuid=coalesce(?, uuid) WHERE id=?",
                   (vol["label"], vol["fstype"], mp, vol["total"],
                    vol["uuid"], did))
    db.execute("UPDATE disks SET host=? WHERE id=?",
               (host_of(vol["special"]) or None, did))
    db.execute("INSERT OR IGNORE INTO roots (disk_id, rel, path) "
               "VALUES (?,?,?)", (did, root_rel, root))
    db.execute("UPDATE roots SET path=? WHERE disk_id=? AND rel=?",
               (root, did, root_rel))
    db.commit()
    aliases = load_aliases(db)
    known = {r["relpath"]: r for r in db.execute(
        "SELECT * FROM files WHERE disk_id=?", (did,))}
    prefix = root_rel + "/" if root_rel else ""
    seen = set()
    errors = []
    new = changed = back = probed = 0

    def onerror(e):
        errors.append("%s: %s" % (e.filename, e.strerror or e))

    for dirpath, dirnames, filenames in os.walk(root, onerror=onerror):
        dirnames[:] = sorted(d for d in dirnames if not d.startswith("."))
        for fn in filenames:
            if fn.startswith("._") or \
                    os.path.splitext(fn)[1].lower() not in VIDEO_EXT:
                continue
            full = os.path.join(dirpath, fn)
            rel = os.path.relpath(full, mp)
            try:
                st = os.stat(full)
            except OSError as e:
                errors.append("%s: %s" % (full, e.strerror))
                continue
            seen.add(rel)
            old = known.get(rel)
            if old and old["missing_since"]:
                db.execute("UPDATE files SET missing_since=NULL WHERE id=?",
                           (old["id"],))
                back += 1
            if old and old["size"] == st.st_size and \
                    abs(old["mtime"] - st.st_mtime) < 1:
                if old["duration"] is None and can_probe():
                    # length/size of picture for entries from before
                    dur, w, h = probe(full)
                    db.execute("UPDATE files SET duration=?, width=?, "
                               "height=?, resolution=CASE resolution WHEN '' "
                               "THEN ? ELSE resolution END WHERE id=?",
                               (dur or 0, w, h, res_from_height(h),
                                old["id"]))
                    probed += 1
                    if probed % 50 == 0:
                        db.commit()
                        if not quiet:
                            print("  ... %d probed" % probed, file=sys.stderr)
                if not old["studio_dir"] and not old["edited"]:
                    # entries from 1.0: fill in the studio folder
                    meta = parse_name(rel, root_rel)
                    if meta["studio_dir"]:
                        db.execute("UPDATE files SET studio_raw=?, "
                                   "studio_dir=? WHERE id=?",
                                   (meta["studio"], meta["studio_dir"],
                                    old["id"]))
                continue
            try:
                fp = fingerprint(full, st.st_size)
                dur, w, h = probe(full)
                if dur is None and can_probe():
                    dur = 0             # tried: no length known
                if store_file(db, did, rel, root_rel, fn, st.st_size,
                              st.st_mtime, fp, dur, w, h, old, now, aliases):
                    changed += 1
                else:
                    new += 1
            except (OSError, ValueError, sqlite3.Error) as e:
                errors.append("%s: %s" % (full, getattr(e, "strerror", None)
                                          or e))
                continue
            if (new + changed) % 200 == 0:
                db.commit()
                if not quiet:
                    print("  ... %d files" % (new + changed), file=sys.stderr)
    db.commit()

    gone, note = mark_missing(db, known, prefix, seen, errors, now)
    db.execute("UPDATE disks SET last_scan=? WHERE id=?", (now, did))
    db.execute("UPDATE roots SET last_scan=?, last_found=?, last_errors=? "
               "WHERE disk_id=? AND rel=?",
               (now, len(seen), len(errors), did, root_rel))
    db.commit()
    res = {"root": root, "disk": did, "label": vol["label"],
           "found": len(seen), "new": new, "changed": changed, "back": back,
           "missing": gone, "errors": errors, "note": note}
    line = ("%s [%s]: %d found, %d new, %d changed, %d back, %d missing, "
            "%d errors" % (root, vol["label"], len(seen), new, changed, back,
                           gone, len(errors)))
    write_log(db, ["scan " + line + " disk=" + did]
              + (["  " + note] if note else [])
              + ["  error: " + e for e in errors[:200]]
              + (["  ... %d more errors" % (len(errors) - 200)]
                 if len(errors) > 200 else []))
    if not quiet:
        print(line + ("; " + note if note else ""))
        for e in errors[:10]:
            print("  error: " + e, file=sys.stderr)
    return res


def purge_missing(db, disk_id=None):
    """Delete the entries marked missing (the user's decision)."""
    q = "SELECT id, norm FROM files WHERE missing_since IS NOT NULL"
    args = ()
    if disk_id:
        q += " AND disk_id=?"
        args = (disk_id,)
    rows = db.execute(q, args).fetchall()
    for r in rows:
        fts_set(db, r["id"], r["norm"], None)
        db.execute("DELETE FROM files WHERE id=?", (r["id"],))
        db.execute("DELETE FROM same_movie WHERE fid=?", (r["id"],))
    db.commit()
    write_log(db, ["purge-missing: %d entries removed" % len(rows)])
    return len(rows)


def learn_studios(db):
    """Files without a studio get the one other files with the same scene
    code prefix are filed under (from folders or file names)."""
    votes = {}
    for r in db.execute("SELECT code, studio FROM files "
                        "WHERE code != '' AND studio != ''"):
        p = re.match(r"[A-Z]+", r["code"]).group(0)
        votes.setdefault(p, {}).setdefault(r["studio"], 0)
        votes[p][r["studio"]] += 1
    for r in db.execute("SELECT * FROM files WHERE code != '' AND studio = '' "
                        "AND edited = 0").fetchall():
        p = re.match(r"[A-Z]+", r["code"]).group(0)
        if p in votes:
            st = max(votes[p].items(), key=lambda kv: kv[1])[0]
            text = search_text(dict(dict(r), studio=st))
            db.execute("UPDATE files SET studio=?, norm=? WHERE id=?",
                       (st, text, r["id"]))
            fts_set(db, r["id"], r["norm"], text)
    db.commit()


# ------------------------------------------------------------------ DLNA

SSDP_ADDR = ("239.255.255.250", 1900)
DLNA_PORTS = (8200, 9000, 50001, 49152, 49153, 49154, 2869, 5001, 8895,
              7879, 9200)
DLNA_PATHS = ("/description.xml", "/rootDesc.xml", "/DeviceDescription.xml",
              "/dmr/description.xml", "/upnp/description.xml")
NS = {"d": "urn:schemas-upnp-org:device-1-0",
      "didl": "urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/",
      "dc": "http://purl.org/dc/elements/1.1/",
      "upnp": "urn:schemas-upnp-org:metadata-1-0/upnp/"}
CDS = "urn:schemas-upnp-org:service:ContentDirectory:1"


def is_dlna(disk_id):
    return bool(disk_id) and disk_id.startswith("dlna:")


def ssdp_discover(timeout=3.0, st="urn:schemas-upnp-org:device:MediaServer:1"):
    """Media servers on the local network: [{location, server, usn, host}].
    One M-SEARCH on the LAN; nothing leaves the local network."""
    import socket
    msg = ("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
           "MAN: \"ssdp:discover\"\r\nMX: 2\r\nST: %s\r\n\r\n" % st).encode()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 2)
    s.settimeout(timeout)
    out = {}
    try:
        s.sendto(msg, SSDP_ADDR)
        end = time.time() + timeout
        while time.time() < end:
            try:
                data, addr = s.recvfrom(8192)
            except OSError:
                break
            h = {}
            for line in data.decode("utf-8", "replace").split("\r\n")[1:]:
                k, _, v = line.partition(":")
                h[k.strip().lower()] = v.strip()
            if "location" in h:
                out[h["location"]] = {"location": h["location"],
                                      "server": h.get("server", ""),
                                      "usn": h.get("usn", ""),
                                      "host": addr[0]}
    finally:
        s.close()
    return list(out.values())


def _http(url, data=None, headers=None, timeout=10):
    import urllib.request
    req = urllib.request.Request(url, data=data, headers=headers or {})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def dlna_description(location, timeout=5):
    """Device description: {location, name, udn, model, cds} (cds = the
    ContentDirectory control URL), or None if it is not a media server."""
    import urllib.parse
    import xml.etree.ElementTree as ET
    root = ET.fromstring(_http(location, timeout=timeout))
    base = root.findtext("d:URLBase", default="", namespaces=NS) or location
    for dev in root.iter("{%s}device" % NS["d"]):
        for svc in dev.iter("{%s}service" % NS["d"]):
            if svc.findtext("d:serviceType", "", NS).startswith(
                    "urn:schemas-upnp-org:service:ContentDirectory:"):
                return {
                    "location": location,
                    "name": dev.findtext("d:friendlyName", "", NS).strip()
                    or urllib.parse.urlparse(location).hostname,
                    "udn": dev.findtext("d:UDN", "", NS).strip(),
                    "model": dev.findtext("d:modelName", "", NS).strip(),
                    "cds": urllib.parse.urljoin(
                        base, svc.findtext("d:controlURL", "", NS).strip()),
                    "cds_type": svc.findtext("d:serviceType", "", NS)}
    return None


def find_dlna_server(host=None, timeout=3.0):
    """The media server at HOST (or all found by SSDP when HOST is None):
    SSDP first, then the usual description URLs on HOST."""
    found = []
    for s in ssdp_discover(timeout):
        if host and s["host"] != host:
            continue
        try:
            d = dlna_description(s["location"])
        except Exception:       # noqa: BLE001 (any broken device)
            continue
        if d and d["udn"] not in [x["udn"] for x in found]:
            found.append(d)
    if found or not host:
        return found
    for port in DLNA_PORTS:
        for path in DLNA_PATHS:
            try:
                d = dlna_description("http://%s:%d%s" % (host, port, path),
                                     timeout=1.5)
            except Exception:   # noqa: BLE001
                continue
            if d:
                return [d]
    return []


def dlna_browse(desc, object_id, start=0, count=200):
    """One ContentDirectory Browse(BrowseDirectChildren) page:
    (DIDL root element, number returned, total matches)."""
    import xml.etree.ElementTree as ET
    from xml.sax.saxutils import escape
    body = ('<?xml version="1.0" encoding="utf-8"?>'
            '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
            's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/">'
            '<s:Body><u:Browse xmlns:u="%s"><ObjectID>%s</ObjectID>'
            '<BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>*</Filter>'
            '<StartingIndex>%d</StartingIndex>'
            '<RequestedCount>%d</RequestedCount><SortCriteria></SortCriteria>'
            '</u:Browse></s:Body></s:Envelope>'
            % (desc.get("cds_type", CDS), escape(object_id), start, count))
    raw = _http(desc["cds"], body.encode("utf-8"), {
        "Content-Type": 'text/xml; charset="utf-8"',
        "SOAPACTION": '"%s#Browse"' % desc.get("cds_type", CDS)},
        timeout=30)
    env = ET.fromstring(raw)
    res = next((e for e in env.iter() if e.tag.endswith("Result")), None)
    nret = next((e for e in env.iter() if e.tag.endswith("NumberReturned")),
                None)
    tot = next((e for e in env.iter() if e.tag.endswith("TotalMatches")),
               None)
    didl = ET.fromstring(res.text or "<DIDL-Lite/>")
    return (didl, int(nret.text or 0) if nret is not None else 0,
            int(tot.text or 0) if tot is not None else 0)


def _dur_secs(s):
    m = re.match(r"^(\d+):(\d+):(\d+(?:\.\d+)?)", s or "")
    if not m:
        return None
    return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + float(m.group(3))


def dlna_walk(desc, errors, root_id="0"):
    """Every video item below ROOT_ID: (folder path list, item dict).
    Containers that fail are recorded in ERRORS and skipped."""
    stack = [(root_id, [])]
    visited = set()
    while stack:
        oid, path = stack.pop()
        if oid in visited:
            continue
        visited.add(oid)
        start = 0
        while True:
            try:
                didl, n, total = dlna_browse(desc, oid, start)
            except Exception as e:  # noqa: BLE001 (network, XML)
                errors.append("%s: %s" % ("/".join(path) or "/", e))
                break
            kids = list(didl)
            for el in kids:
                title = (el.findtext("dc:title", "", NS) or "").strip()
                if el.tag.endswith("container"):
                    stack.append((el.get("id"), path + [
                        title.replace("/", "_") or el.get("id")]))
                    continue
                cls = el.findtext("upnp:class", "", NS)
                for r in el.findall("didl:res", NS):
                    pi = r.get("protocolInfo", "")
                    if cls.startswith("object.item.videoItem") or \
                            ":video/" in pi:
                        yield path, {
                            "id": el.get("id"), "title": title,
                            "url": (r.text or "").strip(),
                            "size": int(r.get("size") or 0),
                            "duration": _dur_secs(r.get("duration")),
                            "resolution": r.get("resolution", ""),
                            "protocol": pi}
                        break
            start += len(kids)
            if not kids or (total and start >= total) or n == 0:
                break


def _dlna_name(item):
    """A file name for an item: its title, with the extension of its URL
    when the title has none (uShare/MiniDLNA titles often lack it)."""
    import urllib.parse
    t = item["title"].replace("/", "_") or item["id"]
    if os.path.splitext(t)[1].lower() in VIDEO_EXT:
        return t
    ext = os.path.splitext(urllib.parse.urlparse(item["url"]).path)[1]
    return t + (ext if ext.lower() in VIDEO_EXT else "")


def dlna_fingerprint(size, dur, name):
    """No file bytes over DLNA: size + duration + name instead."""
    stem = norm(os.path.splitext(name)[0]).replace(" ", "")
    return "dlna:%d:%d:%s" % (size, round(dur or 0), stem[:60])


def scan_dlna(db, desc, quiet=False):
    """Catalog the video items of one media server, as a disk with the id
    dlna:<UDN>.  Same rules as a disk scan: incremental, edits kept,
    nothing deleted, not-found items marked missing only after a browse
    without errors."""
    now = time.time()
    did = "dlna:" + (desc["udn"] or desc["location"])
    if db.execute("SELECT 1 FROM disks WHERE id=?", (did,)).fetchone():
        db.execute("UPDATE disks SET label=?, mountpoint=?, fstype='dlna' "
                   "WHERE id=?", (desc["name"], desc["location"], did))
    else:
        db.execute("INSERT INTO disks (id, label, fstype, mountpoint, total, "
                   "first_seen, uuid) VALUES (?,?,?,?,?,?,?)",
                   (did, desc["name"], "dlna", desc["location"], 0, now, did))
    db.execute("INSERT OR IGNORE INTO roots (disk_id, rel, path) "
               "VALUES (?,?,?)", (did, "", desc["location"]))
    db.execute("UPDATE roots SET path=? WHERE disk_id=?",
               (desc["location"], did))
    db.commit()
    aliases = load_aliases(db)
    known = {r["relpath"]: r for r in db.execute(
        "SELECT * FROM files WHERE disk_id=?", (did,))}
    # entries whose file was found on a disk (SMB share of this storage)
    linked = {r["dlna_rel"]: r for r in db.execute(
        "SELECT * FROM files WHERE dlna_disk=?", (did,))}
    errors, seen = [], set()
    new = changed = back = 0
    # a server sharing one folder shows it as the only top container:
    # that is the share, not a studio
    root_id, root_rel = "0", ""
    try:
        top, _n, _t = dlna_browse(desc, "0", 0, 10)
        tops = list(top)
        if len(tops) == 1 and tops[0].tag.endswith("container"):
            root_id = tops[0].get("id")
            root_rel = (tops[0].findtext("dc:title", "", NS) or root_id
                        ).replace("/", "_")
    except Exception as e:  # noqa: BLE001
        raise ScanError("%s (%s): not reachable: %s" % (
            desc["name"], desc["location"], e))
    for path, it in dlna_walk(desc, errors, root_id):
        name = _dlna_name(it)
        rel = "/".join(([root_rel] if root_rel else []) + path + [name])
        if rel in seen:                       # same title twice in a folder
            rel = "%s#%s" % (rel, it["id"])
        seen.add(rel)
        if rel in linked:
            if linked[rel]["url"] != it["url"]:
                db.execute("UPDATE files SET url=? WHERE id=?",
                           (it["url"], linked[rel]["id"]))
            continue
        old = known.get(rel)
        if old and old["missing_since"]:
            db.execute("UPDATE files SET missing_since=NULL WHERE id=?",
                       (old["id"],))
            back += 1
        w = h = None
        m = re.match(r"^(\d+)x(\d+)$", it["resolution"] or "")
        if m:
            w, h = int(m.group(1)), int(m.group(2))
        if old and old["size"] == it["size"] and \
                (old["url"] or "") == it["url"] and \
                (old["duration"] or None) == it["duration"]:
            continue
        try:
            if store_file(db, did, rel, root_rel, name, it["size"], 0,
                          dlna_fingerprint(it["size"], it["duration"], name),
                          it["duration"], w, h, old, now, aliases,
                          url=it["url"]):
                changed += 1
            else:
                new += 1
        except (ValueError, sqlite3.Error) as e:
            errors.append("%s: %s" % (rel, e))
        if (new + changed) % 200 == 0:
            db.commit()
            if not quiet:
                print("  ... %d items" % (new + changed), file=sys.stderr)
    db.commit()
    gone, note = mark_missing(db, known, "", seen, errors, now)
    if not errors and seen:
        # the server no longer offers it: the entry keeps its file
        for rel, r in linked.items():
            if rel not in seen:
                db.execute("UPDATE files SET dlna_disk=NULL, dlna_rel=NULL, "
                           "url=NULL WHERE id=?", (r["id"],))
    db.execute("UPDATE disks SET last_scan=? WHERE id=?", (now, did))
    db.execute("UPDATE roots SET last_scan=?, last_found=?, last_errors=? "
               "WHERE disk_id=?", (now, len(seen), len(errors), did))
    db.commit()
    line = ("dlna %s [%s]: %d found, %d new, %d changed, %d back, %d missing, "
            "%d errors" % (desc["location"], desc["name"], len(seen), new,
                           changed, back, gone, len(errors)))
    write_log(db, ["scan " + line + " disk=" + did]
              + (["  " + note] if note else [])
              + ["  error: " + e for e in errors[:200]])
    if not quiet:
        print(line + ("; " + note if note else ""))
        for e in errors[:10]:
            print("  error: " + e, file=sys.stderr)
    return {"root": desc["location"], "disk": did, "label": desc["name"],
            "found": len(seen), "new": new, "changed": changed, "back": back,
            "missing": gone, "errors": errors, "note": note}


def dlna_online(db, row):
    """Current description URL of a known server, or None.  The stored
    one first (a quick HTTP GET); the port of small servers changes with
    every restart, so the caller may look again with SSDP."""
    try:
        d = dlna_description(row["mountpoint"], timeout=1.0)
        if d and "dlna:" + d["udn"] == row["id"]:
            return d
    except Exception:   # noqa: BLE001
        pass
    return None


def dlna_relocate(db, did, timeout=2.0):
    """Find a known server again by its UDN with SSDP; store the new
    description URL.  Returns the description or None."""
    for d in find_dlna_server(None, timeout):
        if "dlna:" + d["udn"] == did:
            db.execute("UPDATE disks SET mountpoint=? WHERE id=?",
                       (d["location"], did))
            db.execute("UPDATE roots SET path=? WHERE disk_id=?",
                       (d["location"], did))
            db.commit()
            return d
    return None


def dlna_play_url(url, location):
    """URL with host:port of the server's current description URL (the
    stream URLs carry the port the server had at scan time)."""
    import urllib.parse
    if not url or not location:
        return url
    u, l = urllib.parse.urlparse(url), urllib.parse.urlparse(location)
    if u.hostname == l.hostname and u.netloc != l.netloc:
        return u._replace(netloc=l.netloc).geturl()
    return url


def host_of(special_or_url):
    """Server address of an SMB/NFS mount source or of a URL."""
    import urllib.parse
    s = special_or_url or ""
    if "://" in s:
        return urllib.parse.urlparse(s).hostname or ""
    m = re.match(r"^//(?:[^@/]*@)?([^/]+)/", s)          # smbfs
    if m:
        return m.group(1).lower()
    m = re.match(r"^([^:/]+):/", s)                        # nfs
    return m.group(1).lower() if m else ""


def _link_key(rel, size):
    parts = rel.split("/")
    stem = os.path.splitext(parts[-1])[0]
    return (_squash(parts[-2]) if len(parts) > 1 else "", _squash(stem),
            size)


def link_same_storage(db):
    """A media server and a disk mounted from the same machine (the SMB
    share of the storage the server streams from) hold the same files:
    make one entry per video with both locations.  The disk entry has the
    details (size, fingerprint, length); the user's edits of either are
    kept.  Pairs are matched by folder, file name and size.  Returns the
    number of entries merged."""
    servers = db.execute("SELECT id, mountpoint FROM disks WHERE id LIKE "
                         "'dlna:%'").fetchall()
    merged = 0
    for srv in servers:
        host = host_of(srv["mountpoint"])
        disks = [d["id"] for d in db.execute(
            "SELECT id FROM disks WHERE host=?", (host,))] if host else []
        if not disks:
            continue
        byk = {}
        for r in db.execute("SELECT * FROM files WHERE disk_id=?",
                            (srv["id"],)):
            byk.setdefault(_link_key(r["relpath"].split("#")[0], r["size"]),
                           []).append(r)
        q = "SELECT * FROM files WHERE disk_id IN (%s) AND dlna_disk IS " \
            "NULL" % ",".join("?" * len(disks))
        for f in db.execute(q, disks).fetchall():
            cand = byk.get(_link_key(f["relpath"], f["size"]))
            if not cand:
                continue
            d = cand.pop(0)
            _merge_into(db, f, d)
            merged += 1
    db.commit()
    if merged:
        write_log(db, ["linked %d DLNA entries with their files" % merged])
    return merged


def _merge_into(db, f, d):
    """Entry D (DLNA) goes into F (file): F gets D's location and, where
    F has none, D's user data."""
    up = dict(f)
    if d["edited"] and not f["edited"]:
        for k in ("title", "studio", "site", "performers"):
            up[k] = d[k]
        up["edited"] = 1
    tags = [t.strip() for t in (f["tags"] or "").split(",") if t.strip()]
    tags += [t.strip() for t in (d["tags"] or "").split(",")
             if t.strip() and t.strip() not in tags]
    up["tags"] = ", ".join(tags)
    notes = [n for n in (f["notes"], d["notes"]) if n]
    up["notes"] = "\n".join(dict.fromkeys(notes))
    up["rating"] = max(f["rating"] or 0, d["rating"] or 0)
    text = search_text(up)
    db.execute("UPDATE files SET title=?, studio=?, site=?, performers=?, "
               "tags=?, notes=?, rating=?, edited=?, norm=?, dlna_disk=?, "
               "dlna_rel=?, url=?, added=min(added, ?) WHERE id=?",
               (up["title"], up["studio"], up["site"], up["performers"],
                up["tags"], up["notes"], up["rating"], up["edited"], text,
                d["disk_id"], d["relpath"], d["url"], d["added"], f["id"]))
    fts_set(db, f["id"], f["norm"], text)
    g = db.execute("SELECT grp, best FROM same_movie WHERE fid=?",
                   (d["id"],)).fetchone()
    if g and not db.execute("SELECT 1 FROM same_movie WHERE fid=?",
                            (f["id"],)).fetchone():
        db.execute("INSERT INTO same_movie VALUES (?,?,?)",
                   (f["id"], g["grp"], g["best"]))
    db.execute("DELETE FROM same_movie WHERE fid=?", (d["id"],))
    for a, b in db.execute("SELECT a, b FROM not_same WHERE a=? OR b=?",
                           (d["id"], d["id"])).fetchall():
        o = b if a == d["id"] else a
        if o != f["id"]:
            db.execute("INSERT OR IGNORE INTO not_same VALUES (?,?)",
                       tuple(sorted((o, f["id"]))))
    db.execute("DELETE FROM not_same WHERE a=? OR b=?", (d["id"], d["id"]))
    fts_set(db, d["id"], d["norm"], None)
    db.execute("DELETE FROM files WHERE id=?", (d["id"],))


# --------------------------------------------------------------- studios

def load_aliases(db):
    return {r["raw"]: r["canonical"] for r in
            db.execute("SELECT raw, canonical FROM studio_alias")}


def canonical_studio(aliases, raw):
    seen = set()
    s = raw
    while s in aliases and s not in seen:
        seen.add(s)
        s = aliases[s]
    return s


def _set_studio(db, r, studio, edited=None):
    text = search_text(dict(dict(r), studio=studio))
    db.execute("UPDATE files SET studio=?, norm=?, edited=coalesce(?, edited) "
               "WHERE id=?", (studio, text, edited, r["id"]))
    fts_set(db, r["id"], r["norm"], text)


def apply_aliases(db):
    """Re-derive the studio of every file the user did not edit from its
    parsed studio and the alias table."""
    aliases = load_aliases(db)
    n = 0
    for r in db.execute("SELECT * FROM files WHERE edited=0 "
                        "AND studio_raw != ''").fetchall():
        st = canonical_studio(aliases, r["studio_raw"])
        if st != r["studio"]:
            _set_studio(db, r, st)
            n += 1
    db.commit()
    return n


def studio_count(db, name):
    return db.execute("SELECT count(*) FROM files WHERE studio=?",
                      (name,)).fetchone()[0]


def studio_merge(db, src, dst):
    """All movies of studio SRC go to DST, now and in every later scan
    (also files in a folder named SRC on any disk).  Rename = merge into
    a new name.  Returns the number of movies moved."""
    src, dst = src.strip(), dst.strip()
    if not src or not dst or src == dst:
        return 0
    now = time.time()
    db.execute("DELETE FROM studio_alias WHERE raw=?", (dst,))
    db.execute("UPDATE studio_alias SET canonical=? WHERE canonical=?",
               (dst, src))
    db.execute("INSERT OR REPLACE INTO studio_alias VALUES (?,?,?)",
               (src, dst, now))
    n = 0
    for r in db.execute("SELECT * FROM files WHERE studio=?",
                        (src,)).fetchall():
        _set_studio(db, r, dst)
        n += 1
    db.commit()
    apply_aliases(db)
    write_log(db, ["studio-merge %r -> %r: %d movies" % (src, dst, n)])
    return n


def studio_move(db, ids, studio):
    """Per-file studio (kept by later scans: the entries become edited)."""
    n = 0
    for fid in ids:
        r = db.execute("SELECT * FROM files WHERE id=?", (fid,)).fetchone()
        if r is not None:
            _set_studio(db, r, studio.strip(), 1)
            n += 1
    db.commit()
    return n


def _squash(s):
    return norm(s).replace(" ", "")


def studio_suggestions(db, threshold=0.85):
    """Pairs of studio names that are probably the same studio:
    [(a, count_a, b, count_b, score)], the bigger one second."""
    studios = db.execute("SELECT studio, count(*) n FROM files WHERE "
                         "studio != '' GROUP BY studio").fetchall()
    out = []
    for i, a in enumerate(studios):
        sa = _squash(a["studio"])
        for b in studios[i + 1:]:
            sb = _squash(b["studio"])
            if not sa or not sb:
                continue
            if sa == sb:
                score = 1.0
            else:
                if min(len(sa), len(sb)) < 4:
                    continue
                # "StudioX"/"StudioY", "Site1"/"Site2": numbered series
                if sa[:-1] == sb[:-1]:
                    continue
                sm = difflib.SequenceMatcher(None, sa, sb)
                if sm.quick_ratio() < threshold:
                    continue
                score = sm.ratio()
                if score < threshold:
                    continue
            x, y = (a, b) if a["n"] <= b["n"] else (b, a)
            out.append((x["studio"], x["n"], y["studio"], y["n"], score))
    out.sort(key=lambda t: -t[4])
    return out


def plan_folder_renames(db, src, dst, online):
    """What renaming the studio folder SRC to DST on the mounted disks
    would do: [(disk_id, old_dir_rel, new_dir_rel, old_abs, new_abs,
    problem or '')].  Nothing is changed."""
    if "/" in dst or dst in (".", "..") or not dst.strip():
        return []
    plan = []
    for r in db.execute("SELECT DISTINCT disk_id, studio_dir FROM files "
                        "WHERE studio_dir != '' AND studio_raw=?", (src,)):
        if os.path.basename(r["studio_dir"]) != src:
            continue
        mp = online.get(r["disk_id"])
        new_rel = os.path.join(os.path.dirname(r["studio_dir"]), dst)
        if not mp:
            plan.append((r["disk_id"], r["studio_dir"], new_rel, None, None,
                         "disk not mounted"))
            continue
        a = os.path.join(mp, r["studio_dir"])
        b = os.path.join(mp, new_rel)
        prob = ""
        if not os.path.isdir(a):
            prob = "folder not found"
        elif os.path.exists(b):
            prob = "target exists (merge the folders by hand)"
        plan.append((r["disk_id"], r["studio_dir"], new_rel, a, b, prob))
    return plan


def rename_folders(db, plan, src, dst):
    """Carry out the renames of a plan (only rows without a problem) and
    move the catalog entries with them.  Returns the folders renamed."""
    done = 0
    for did, old_rel, new_rel, a, b, prob in plan:
        if prob or not a:
            continue
        os.rename(a, b)
        done += 1
        for r in db.execute("SELECT * FROM files WHERE disk_id=? AND "
                            "relpath LIKE ?", (did, old_rel + "/%")).fetchall():
            rel = new_rel + r["relpath"][len(old_rel):]
            f = dict(r)
            f["relpath"] = rel
            text = search_text(f)
            db.execute("UPDATE files SET relpath=?, studio_dir=?, "
                       "studio_raw=?, norm=? WHERE id=?",
                       (rel, new_rel, dst, text, r["id"]))
            fts_set(db, r["id"], r["norm"], text)
        write_log(db, ["renamed folder %s -> %s" % (a, b)])
    db.commit()
    return done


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
        db.execute("DELETE FROM same_movie WHERE fid=?", (fid,))
        db.commit()


def copies_of(db, row):
    """Other entries with the same content, or the same scene code."""
    out = db.execute("SELECT * FROM files WHERE fingerprint=? AND id!=?",
                     (row["fingerprint"], row["id"])).fetchall()
    ids = {r["id"] for r in out}
    if row["size"]:
        # a DLNA entry and a disk file: same size and name = same file
        stem = _squash(os.path.splitext(row["name"] or "")[0])
        out += [r for r in db.execute(
            "SELECT * FROM files WHERE size=? AND id!=?",
            (row["size"], row["id"]))
            if r["id"] not in ids and (is_dlna(r["disk_id"]) or
                                       is_dlna(row["disk_id"]))
            and _squash(os.path.splitext(r["name"] or "")[0]) == stem]
        ids = {r["id"] for r in out}
    if row["code"]:
        out += [r for r in db.execute(
            "SELECT * FROM files WHERE code=? AND id!=?",
            (row["code"], row["id"])) if r["id"] not in ids]
    return out


# ------------------------------------------------------------ similarity

# re-release markers: removed before comparing, remembered as a reason
MARKER_RE = re.compile(
    r"(?i)(?<![a-z0-9])(reload(?:ed)?|re-?upload(?:ed)?|remaster(?:ed)?|"
    r"re-?release[d]?|repost(?:ed)?|repack|proper|fixed|uncut|extended|"
    r"v\d{1,2}|version\s*\d{1,2})(?![a-z0-9])")
FILLER = {
    "the", "a", "an", "and", "with", "in", "on", "of", "to", "for", "at",
    "her", "his", "goes", "gets", "takes", "xxx", "scene", "full", "new",
    "video", "movie", "clip", "hd", "uhd", "fhd", "sd", "mp4", "by",
}
RES_RANK = {"4K": 5, "1440p": 4, "1080p": 3, "720p": 2, "SD": 1, "": 0}


def _trigrams(s):
    s = " %s " % s
    return {s[i:i + 3] for i in range(len(s) - 2)}


_FEAT_CACHE = {}


def sim_features_cached(r):
    key = (r["id"], r["norm"], r["studio"], r["performers"], r["code"])
    hit = _FEAT_CACHE.get(r["id"])
    if hit and hit[0] == key:
        return hit[1]
    f = sim_features(r)
    _FEAT_CACHE[r["id"]] = (key, f)
    return f


def sim_features(r):
    """What a movie is compared by: its title words without release
    markers, quality tags, scene code, studio/site words and fillers."""
    g = (lambda k: (r[k] if k in r.keys() and r[k] else ""))
    title = g("title") or os.path.splitext(g("name"))[0]
    marker = bool(MARKER_RE.search(title) or MARKER_RE.search(g("name")))
    t = MARKER_RE.sub(" ", title.replace("_", " ").replace(".", " "))
    t = RES_WORDS.sub(" ", t)
    t = CODE_RE.sub(" ", t)
    drop = set(norm(g("studio")).split()) | set(norm(g("site")).split()) | \
        set(norm(g("studio_raw")).split())
    drop |= {_squash(g("studio")), _squash(g("site"))}
    words = [w for w in norm(t).split()
             if w not in FILLER and w not in drop and not
             re.match(r"^\d{3,4}p$", w)]
    perf = {norm(p) for p in g("performers").split(";") if norm(p)}
    joined = " ".join(sorted(set(words)))
    return {"id": r["id"] if "id" in r.keys() else None, "words": set(words),
            "joined": joined, "tri": _trigrams(joined), "perf": perf,
            "code": g("code"), "marker": marker,
            "dur": r["duration"] if "duration" in r.keys() else None,
            "fp": g("fingerprint")}


def _word_match(a, b):
    if a == b:
        return True
    if min(len(a), len(b)) < 4 or abs(len(a) - len(b)) > 2:
        return False
    return difflib.SequenceMatcher(None, a, b).ratio() >= 0.85


def title_score(fa, fb):
    A, B = fa["words"], fb["words"]
    if not A or not B:
        return 0.0
    common = 0
    rest = set(B)
    for w in A:
        if w in rest:
            rest.discard(w)
            common += 1
        else:
            m = next((x for x in rest if _word_match(w, x)), None)
            if m:
                rest.discard(m)
                common += 1
    dice = 2.0 * common / (len(A) + len(B))
    tri = len(fa["tri"] & fb["tri"]) / float(len(fa["tri"] | fb["tri"]) or 1)
    return max(dice, tri)


def sim_score(fa, fb):
    """(score 0..1, reasons) for two movies."""
    ts = title_score(fa, fb)
    why = ["title %d%%" % round(ts * 100)]
    if fa["perf"] and fb["perf"]:
        ps = len(fa["perf"] & fb["perf"]) / float(len(fa["perf"] | fb["perf"]))
        s = 0.7 * ts + 0.3 * ps
        if ps == 1.0:
            why.append("same performers")
        elif ps > 0:
            why.append("performers in common")
        else:
            s *= 0.8
            why.append("other performers")
    else:
        s = ts
    if fa["code"] and fb["code"]:
        if fa["code"] == fb["code"]:
            s = min(1.0, s + 0.25)
            why.append("same scene code %s" % fa["code"])
        else:
            s *= 0.7
            why.append("other scene code")
    if fa["dur"] and fb["dur"]:
        d = abs(fa["dur"] - fb["dur"]) / max(fa["dur"], fb["dur"])
        if d < 0.03:
            s = min(1.0, s + 0.05)
            why.append("same length")
        elif d > 0.2:
            s *= 0.8
            why.append("other length")
    if fa["marker"] != fb["marker"]:
        why.append("RELOAD/re-release marker")
    return s, why


def _not_same(db):
    return {(r[0], r[1]) for r in db.execute("SELECT a, b FROM not_same")}


def _groups(db):
    return {r["fid"]: r["grp"] for r in db.execute("SELECT * FROM same_movie")}


def similar(db, target, limit=10, threshold=0.6):
    """Movies like TARGET (a files row, or a query text).
    [(score, reasons, row)], best first; identical files excluded."""
    if isinstance(target, str):
        fake = {"id": None, "title": target, "name": target, "studio": "",
                "site": "", "studio_raw": "", "performers": "", "code": "",
                "duration": None, "fingerprint": ""}
        m = CODE_RE.search(target)
        if m:
            fake["code"] = (m.group(1) + m.group(2)).upper()
        ft = sim_features(fake)
        # names typed in the query count as performers
        ft["perf"] = set()
    else:
        ft = sim_features(target)
    ns = _not_same(db)
    out = []
    for r in db.execute("SELECT * FROM files"):
        if ft["id"] is not None and r["id"] == ft["id"]:
            continue
        if ft["fp"] and r["fingerprint"] == ft["fp"]:
            continue
        if ft["id"] is not None and \
                (min(ft["id"], r["id"]), max(ft["id"], r["id"])) in ns:
            continue
        fr = sim_features_cached(r)
        if not (ft["words"] & fr["words"] or ft["perf"] & fr["perf"]
                or (ft["code"] and ft["code"] == fr["code"])
                or (ft["id"] is None and len(ft["tri"] & fr["tri"]) > 4)):
            continue
        s, why = sim_score(ft, fr)
        if s >= threshold:
            out.append((s, why, r))
    out.sort(key=lambda t: -t[0])
    return out[:limit]


def rereleases(db, threshold=0.75):
    """Groups of entries that look like the same movie released more than
    once (RELOAD, other resolution, re-upload ...).  Identical files are
    `dupes`, not listed here; pairs marked different are skipped.
    [{"rows": [...], "score": best pair score, "why": [...],
      "confirmed": bool}]"""
    rows = db.execute("SELECT * FROM files").fetchall()
    feats = {r["id"]: sim_features_cached(r) for r in rows}
    byid = {r["id"]: r for r in rows}
    index = {}
    for fid, f in feats.items():
        keys = set(f["perf"]) | ({"#" + f["code"]} if f["code"] else set())
        # rare-ish title words make candidates too
        keys |= {"w:" + w for w in f["words"] if len(w) >= 4}
        for k in keys:
            index.setdefault(k, []).append(fid)
    ns = _not_same(db)
    parent = {}

    def find_root(x):
        while parent.get(x, x) != x:
            x = parent[x]
        return x

    best = {}
    checked = set()
    for k, ids in index.items():
        if len(ids) < 2 or len(ids) > 200:
            continue
        for i, a in enumerate(ids):
            for b in ids[i + 1:]:
                p = (min(a, b), max(a, b))
                if p in checked or p in ns:
                    continue
                checked.add(p)
                fa, fb = feats[a], feats[b]
                if fa["fp"] and fa["fp"] == fb["fp"]:
                    continue
                s, why = sim_score(fa, fb)
                if s >= threshold:
                    ra, rb = find_root(a), find_root(b)
                    if ra != rb:
                        parent[ra] = rb
                    best[p] = (s, why)
    groups = {}
    for (a, b), sw in best.items():
        groups.setdefault(find_root(a), set()).update((a, b))
    marked = _groups(db)
    out = []
    for root, ids in groups.items():
        pairs = [best[p] for p in best if p[0] in ids]
        s, why = max(pairs, key=lambda t: t[0])
        grps = {marked.get(i) for i in ids}
        out.append({"rows": sorted((byid[i] for i in ids),
                                   key=lambda r: (-RES_RANK.get(
                                       r["resolution"] or "", 0),
                                       -(r["size"] or 0))),
                    "score": s, "why": why,
                    "confirmed": None not in grps and len(grps) == 1})
    out.sort(key=lambda g: (g["confirmed"], -g["score"]))
    return out


def best_copy(rows):
    return max(rows, key=lambda r: (RES_RANK.get(r["resolution"] or "", 0),
                                    r["size"] or 0))


def mark_same(db, ids, best=None):
    """Mark entries as the same movie (one group); BEST (default: highest
    resolution, then biggest) is flagged as the copy to keep."""
    ids = sorted(set(int(i) for i in ids))
    if len(ids) < 2:
        return None
    old = {r["grp"] for r in db.execute(
        "SELECT grp FROM same_movie WHERE fid IN (%s)" %
        ",".join("?" * len(ids)), ids)}
    for g in old:
        ids = sorted(set(ids) | {r["fid"] for r in db.execute(
            "SELECT fid FROM same_movie WHERE grp=?", (g,))})
    grp = ids[0]
    rows = db.execute("SELECT * FROM files WHERE id IN (%s)" %
                      ",".join("?" * len(ids)), ids).fetchall()
    keep = int(best) if best else best_copy(rows)["id"]
    for i in ids:
        db.execute("DELETE FROM not_same WHERE a=? OR b=?", (i, i))
        db.execute("INSERT OR REPLACE INTO same_movie VALUES (?,?,?)",
                   (i, grp, 1 if i == keep else 0))
    db.commit()
    return grp


def mark_different(db, a, b):
    a, b = sorted((int(a), int(b)))
    db.execute("INSERT OR IGNORE INTO not_same VALUES (?,?)", (a, b))
    db.commit()


def same_group(db, fid):
    """[(row, is_best)] of the group FID was marked into, or []."""
    g = db.execute("SELECT grp FROM same_movie WHERE fid=?",
                   (fid,)).fetchone()
    if not g:
        return []
    return [(r, bool(r["best"])) for r in db.execute(
        "SELECT f.*, s.best FROM same_movie s JOIN files f ON f.id=s.fid "
        "WHERE s.grp=?", (g[0],))]


# ----------------------------------------------------------------- query

_DLNA_SEEN = {}     # disk id -> (time checked, location or None)


def online_disks(db):
    """{disk_id: current mountpoint} for the cataloged disks mounted now."""
    mounts = read_mounts()
    out = {}
    media = [mp for _, mp, _ in mounts if mp.startswith(MEDIA_DIRS)]
    for mp in media:
        did = resolve_disk(db, volume_info(mp, mounts))
        if did:
            out[did] = mp
    for d in db.execute("SELECT id, mountpoint FROM disks WHERE id != ?",
                        (MANUAL,)):
        mp = d["mountpoint"]
        if is_dlna(d["id"]):
            hit = _DLNA_SEEN.get(d["id"])
            if hit and time.time() - hit[0] < 20:
                if hit[1]:
                    out[d["id"]] = hit[1]
                continue
            desc = dlna_online(db, d)
            _DLNA_SEEN[d["id"]] = (time.time(),
                                   desc["location"] if desc else None)
            if desc:
                out[d["id"]] = desc["location"]
            continue
        if d["id"] in out or not mp or mp.startswith(MEDIA_DIRS):
            continue
        if os.path.isdir(mp) and \
                resolve_disk(db, volume_info(mp, mounts)) == d["id"]:
            out[d["id"]] = mp
    return out


def row_dict(r, online, labels):
    """An entry for display.  An entry can have two locations: its file
    (on a disk or share) and a DLNA stream of the same file; Play uses
    the file when its disk is mounted, else the stream."""
    mp = online.get(r["disk_id"])
    keys = r.keys()
    ddisk = r["dlna_disk"] if "dlna_disk" in keys else None
    smp = online.get(ddisk) if ddisk else None
    disk = labels.get(r["disk_id"], r["disk_id"])
    if ddisk:
        disk += " + " + labels.get(ddisk, ddisk)
    if is_dlna(r["disk_id"]):
        path, network, on = dlna_play_url(r["url"], mp), True, bool(mp)
    elif mp:
        path, network, on = os.path.join(mp, r["relpath"]), False, True
    elif smp:
        path, network, on = dlna_play_url(r["url"], smp), True, True
    else:
        path = r["relpath"].split("#")[0] if r["disk_id"] == MANUAL \
            else r["relpath"]
        network, on = False, False
    return {
        "title": r["title"], "studio": r["studio"], "site": r["site"],
        "performers": r["performers"], "resolution": r["resolution"],
        "code": r["code"], "name": r["name"], "size": r["size"],
        "disk": disk, "online": on, "relpath": r["relpath"], "path": path,
        "duration": r["duration"], "id": r["id"], "tags": r["tags"],
        "notes": r["notes"], "rating": r["rating"],
        "manual": r["disk_id"] == MANUAL,
        "missing": bool(r["missing_since"]),
        "network": network,
        "stream": dlna_play_url(r["url"], smp or mp) if r["url"] else "",
        "missing_since": r["missing_since"],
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
        mark = "mis" if d["missing"] else "on " if d["online"] else "off"
        bits = ["#%d" % d["id"], d["studio"] + ("/" + d["site"] if d["site"] else "")]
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
        for r in db.execute("SELECT * FROM roots WHERE disk_id=?",
                            (d["id"],)):
            print("      root %-30s %s found, %s errors" % (
                r["rel"] or "/", "?" if r["last_found"] is None
                else r["last_found"], "?" if r["last_errors"] is None
                else r["last_errors"]))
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
    nm = db.execute("SELECT count(*) FROM files WHERE missing_since IS NOT "
                    "NULL").fetchone()[0]
    print("%d movies, %s, on %d disk(s); %d file(s) exist more than once"
          % (n, human(s), nd, nfp))
    nl = db.execute("SELECT count(*) FROM files WHERE dlna_disk IS NOT "
                    "NULL").fetchone()[0]
    if nl:
        print("%d entries are both a file and a DLNA stream" % nl)
    nd = db.execute("SELECT count(*) FROM files WHERE duration > 0"
                    ).fetchone()[0]
    print("%d entries with a known length" % nd)
    if nm:
        print("%d entries marked missing (not found by the last scan of "
              "their disk; moviecat purge-missing)" % nm)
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


def dupe_groups(db):
    """Groups of entries that are the same file: same fingerprint (disk
    files: size + first/last MB), or, with a DLNA entry involved (no file
    bytes), the same size and file name."""
    groups = [db.execute("SELECT * FROM files WHERE fingerprint=? "
                         "ORDER BY disk_id", (g[0],)).fetchall()
              for g in db.execute("SELECT fingerprint FROM files GROUP BY "
                                  "fingerprint HAVING count(*) > 1")]
    have = {r["id"] for g in groups for r in g}
    bykey = {}
    for r in db.execute("SELECT * FROM files WHERE size > 0"):
        k = (r["size"], _squash(os.path.splitext(r["name"] or "")[0]))
        bykey.setdefault(k, []).append(r)
    for rows in bykey.values():
        if len(rows) > 1 and any(is_dlna(r["disk_id"]) for r in rows) and \
                not all(r["id"] in have for r in rows):
            groups.append(rows)
    return groups


def cmd_dupes(db, similar):
    online = online_disks(db)
    labels = labels_of(db)
    if similar:
        key = "CASE code WHEN '' THEN title ELSE code END"
        groups = [db.execute("SELECT * FROM files WHERE %s = ? ORDER BY "
                             "size DESC" % key, (g[0],)).fetchall()
                  for g in db.execute(
                      "SELECT %s k FROM files GROUP BY k HAVING "
                      "count(DISTINCT fingerprint) > 1" % key)]
    else:
        groups = dupe_groups(db)
    for rows in groups:
        print("== %s (%d)" % (rows[0]["title"][:70], len(rows)))
        for r in rows:
            d = row_dict(r, online, labels)
            print("   %-3s %9s  [%s] %s" % ("on" if d["online"] else "off",
                                          human(d["size"]), d["disk"],
                                          d["path"]))
    if not groups:
        print("no duplicates")


def online_roots(db, online=None):
    """Paths of the known scan roots whose disk is mounted now."""
    online = online_disks(db) if online is None else online
    out = []
    for r in db.execute("SELECT disk_id, rel FROM roots ORDER BY disk_id, rel"):
        mp = online.get(r["disk_id"])
        if mp:
            p = os.path.join(mp, r["rel"]) if r["rel"] else mp
            if os.path.isdir(p):
                out.append(p)
    return out


def known_dlna(db, quiet=True):
    """Descriptions of the known media servers that answer now (found
    again by SSDP when their port changed); unreachable ones are left
    alone."""
    out = []
    for d in db.execute("SELECT * FROM disks WHERE id LIKE 'dlna:%'"
                        ).fetchall():
        desc = dlna_online(db, d) or dlna_relocate(db, d["id"])
        if desc:
            out.append(desc)
        elif not quiet:
            print("moviecat: %s is not reachable, not scanned" % d["label"],
                  file=sys.stderr)
    return out


def scan_many(db, roots, quiet=False):
    """Scan ROOTs under the scan lock.  Returns (results, failures)."""
    lock = ScanLock(db)
    results, failed = [], []
    try:
        for r in roots:
            try:
                if isinstance(r, dict):
                    results.append(scan_dlna(db, r, quiet))
                else:
                    results.append(scan_root(db, r, quiet))
            except ScanError as e:
                failed.append(str(e))
                write_log(db, ["scan refused: %s" % e])
                print("moviecat: %s" % e, file=sys.stderr)
        link_same_storage(db)
        learn_studios(db)
        apply_aliases(db)
    finally:
        lock.release()
    return results, failed


def resolve_ids(db, spec):
    """'12,15' or '12 15' -> ids; anything else is a search."""
    if re.match(r"^[\d,\s]+$", spec):
        return [int(x) for x in re.split(r"[,\s]+", spec) if x]
    return [r["id"] for _s, r in find(db, spec, 100000)]


def print_similar(res, online, labels):
    if not res:
        print("nothing similar")
    for s, why, r in res:
        d = row_dict(r, online, labels)
        print("%3d%%  #%-6d %-50s [%s] %s" % (round(s * 100), d["id"],
                                             d["title"][:50], d["disk"],
                                             d["resolution"]))
        print("       " + ", ".join(why))


def confirm(question):
    try:
        return input(question + " [y/N] ").strip().lower() in ("y", "yes")
    except EOFError:
        return False


def main(argv=None):
    ap = argparse.ArgumentParser(prog="moviecat", description=__doc__.split(
        "\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__.split("\n\n", 2)[2])
    ap.add_argument("--db", default=os.environ.get("MOVIECAT_DB", DEFAULT_DB))
    ap.add_argument("--version", action="version", version=VERSION)
    sub = ap.add_subparsers(dest="cmd")
    p = sub.add_parser("scan", help="catalog folders/disks")
    p.add_argument("roots", nargs="*")
    p.add_argument("-q", "--quiet", action="store_true")
    p.add_argument("--no-probe", action="store_true",
                   help="skip length/picture size (ffprobe or "
                   "gst-discoverer); a later scan fills them in")
    p = sub.add_parser("scan-dlna", help="catalog the videos of a DLNA/UPnP "
                       "media server")
    p.add_argument("host", nargs="?", help="address (default: the known "
                   "servers, else all found on the network)")
    p.add_argument("-l", "--list", action="store_true",
                   help="only list the media servers found")
    p.add_argument("-q", "--quiet", action="store_true")
    p = sub.add_parser("find", help="fuzzy search")
    p.add_argument("words", nargs="+")
    p.add_argument("-f", "--fuzzy", action="store_true")
    p.add_argument("-n", "--limit", type=int, default=50)
    p.add_argument("-l", "--long", action="store_true", help="full paths")
    p = sub.add_parser("studio", help="movies of a studio")
    p.add_argument("name", nargs="+")
    p.add_argument("-l", "--long", action="store_true")
    p = sub.add_parser("studio-move", help="set the studio of movies")
    p.add_argument("ids", help="ids (12,15) or a search")
    p.add_argument("studio")
    for name in ("studio-merge", "studio-rename"):
        p = sub.add_parser(name, help="all movies of OLD go to NEW, also "
                           "in later scans")
        p.add_argument("old")
        p.add_argument("new")
        p.add_argument("--rename-folders", action="store_true",
                       help="also rename the folder OLD on the mounted "
                       "disks (shows the plan, asks first)")
    sub.add_parser("studio-suggest", help="studio names that look alike")
    p = sub.add_parser("dupes", help="the same file more than once")
    p.add_argument("--similar", action="store_true",
                   help="same scene code/title, different files")
    p = sub.add_parser("similar", help="movies like one entry or a text")
    p.add_argument("what", nargs="+", help="an id or a search text")
    p.add_argument("-n", "--limit", type=int, default=10)
    p = sub.add_parser("reloads", help="probable re-releases (RELOAD, "
                       "other resolution ...)")
    p.add_argument("--min", type=float, default=0.75)
    p = sub.add_parser("same", help="mark entries as the same movie")
    p.add_argument("ids", nargs="+", type=int)
    p.add_argument("--keep", type=int, help="the copy to keep")
    p = sub.add_parser("different", help="never suggest A and B again")
    p.add_argument("a", type=int)
    p.add_argument("b", type=int)
    p = sub.add_parser("purge-missing", help="delete entries marked missing")
    p.add_argument("--disk")
    p.add_argument("-y", "--yes", action="store_true")
    sub.add_parser("stats")
    sub.add_parser("disks")
    p = sub.add_parser("serve", help="search page on 127.0.0.1")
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
    rc = 0
    online = lambda: online_disks(db)  # noqa: E731
    global PROBE
    if getattr(a, "no_probe", False):
        PROBE = False
    if a.cmd in ("scan", "scan-dlna"):
        if a.cmd == "scan-dlna":
            if a.list:
                for d in find_dlna_server(a.host):
                    print("%-30s %-40s %s" % (d["name"], d["model"],
                                              d["location"]))
                return 0
            roots = find_dlna_server(a.host) if a.host else \
                known_dlna(db, False) or find_dlna_server(None)
            if not roots:
                print("moviecat: no media server found%s" % (
                    " at " + a.host if a.host else ""), file=sys.stderr)
                return 1
        else:
            roots = a.roots or (online_roots(db) + known_dlna(db, False))
        if not roots:
            print("moviecat: no known disk is mounted; "
                  "moviecat scan /media/<DISK>", file=sys.stderr)
            return 1
        try:
            results, failed = scan_many(db, roots, a.quiet)
        except ScanError as e:
            print("moviecat: %s" % e, file=sys.stderr)
            return 75
        if failed or any(r["errors"] for r in results):
            print("moviecat: there were errors, see %s" % log_path(db),
                  file=sys.stderr)
            rc = 3
    elif a.cmd == "find":
        rows = find(db, " ".join(a.words), a.limit, True if a.fuzzy else None)
        print_rows(rows, online(), labels_of(db), a.long)
        if not rows:
            sim = similar(db, " ".join(a.words), 3, 0.5)
            if sim:
                print("similar:")
                print_similar(sim, online(), labels_of(db))
    elif a.cmd == "studio":
        w = norm(" ".join(a.name))
        rows = [(1.0, r) for r in db.execute(
            "SELECT * FROM files ORDER BY site, title")
            if w in norm(r["studio"]) or w in norm(r["site"])]
        print_rows(rows, online(), labels_of(db), a.long)
        print("%d movie(s)" % len(rows))
    elif a.cmd == "studio-move":
        ids = resolve_ids(db, a.ids)
        print("%d movie(s) moved to %s" % (studio_move(db, ids, a.studio),
                                           a.studio))
    elif a.cmd in ("studio-merge", "studio-rename"):
        plan = plan_folder_renames(db, a.old, a.new, online()) \
            if a.rename_folders else []
        n = studio_merge(db, a.old, a.new)
        print("%d movie(s): %s -> %s (kept for later scans)"
              % (n, a.old, a.new))
        if a.rename_folders:
            if not plan:
                print("no folder named %r on the mounted disks" % a.old)
            for did, o, nw, src, dst, prob in plan:
                print("  %s  %s -> %s%s" % (did, src or o, dst or nw,
                                            "  [skip: %s]" % prob if prob
                                            else ""))
            if any(not t[5] for t in plan) and \
                    confirm("Rename these folders on the disk(s)?"):
                print("%d folder(s) renamed" %
                      rename_folders(db, plan, a.old, a.new))
    elif a.cmd == "studio-suggest":
        sug = studio_suggestions(db)
        for x, nx, y, ny, s in sug:
            print("%3d%%  %s (%d)  ->  %s (%d)    moviecat studio-merge "
                  "%s %s" % (round(s * 100), x, nx, y, ny,
                             _shq(x), _shq(y)))
        if not sug:
            print("no studio names look alike")
    elif a.cmd == "dupes":
        cmd_dupes(db, a.similar)
    elif a.cmd == "similar":
        what = " ".join(a.what)
        if what.isdigit():
            r = db.execute("SELECT * FROM files WHERE id=?",
                           (int(what),)).fetchone()
            if r is None:
                print("no entry #%s" % what)
                return 1
            print("like #%d %s:" % (r["id"], r["title"]))
            res = similar(db, r, a.limit)
        else:
            res = similar(db, what, a.limit, 0.5)
        print_similar(res, online(), labels_of(db))
    elif a.cmd == "reloads":
        on, labels = online(), labels_of(db)
        groups = rereleases(db, a.min)
        for g in groups:
            print("== %d%% %s%s" % (round(g["score"] * 100),
                                    ", ".join(g["why"]),
                                    "  [marked same]" if g["confirmed"]
                                    else ""))
            for r in g["rows"]:
                d = row_dict(r, on, labels)
                print("   #%-6d %-55s %-5s %9s [%s]" % (
                    d["id"], d["title"][:55], d["resolution"],
                    human(d["size"]), d["disk"]))
        print("%d group(s); mark with: moviecat same ID ID [--keep ID] | "
              "moviecat different ID ID" % len(groups))
    elif a.cmd == "same":
        g = mark_same(db, a.ids, a.keep)
        for r, b in same_group(db, g) if g else []:
            print("  #%d %s%s" % (r["id"], r["title"], "  (keep)" if b
                                  else ""))
    elif a.cmd == "different":
        mark_different(db, a.a, a.b)
        print("#%d and #%d will not be suggested again" % (a.a, a.b))
    elif a.cmd == "purge-missing":
        n = db.execute("SELECT count(*) FROM files WHERE missing_since IS "
                       "NOT NULL" + (" AND disk_id=?" if a.disk else ""),
                       (a.disk,) if a.disk else ()).fetchone()[0]
        if not n:
            print("no missing entries")
        elif a.yes or confirm("Delete %d missing entr%s from the catalog?"
                              % (n, "y" if n == 1 else "ies")):
            print("%d removed" % purge_missing(db, a.disk))
    elif a.cmd == "stats":
        cmd_stats(db)
    elif a.cmd == "disks":
        cmd_disks(db)
    db.close()
    return rc


def _shq(s):
    return s if re.match(r"^[\w.-]+$", s) else "'%s'" % s.replace("'", "'\\''")


if __name__ == "__main__":
    try:
        sys.exit(main())
    except BrokenPipeError:
        sys.exit(0)
