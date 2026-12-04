#!/bin/sh
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
#
# Copyright 2026 isoriano1968
#
# Install moviecat for the current user only (no root, no IPS):
# ~/.local/lib/moviecat, ~/.local/bin/{moviecat,moviecat-gtk}, the
# desktop file and icon under ~/.local/share.  Run from files/.
set -e
here=$(cd "$(dirname "$0")" && pwd)
L=$HOME/.local
id=io.github.isoriano1968.MovieCat
mkdir -p "$L/lib/moviecat" "$L/bin" "$L/share/applications" \
    "$L/share/icons/hicolor/scalable/apps"
for f in moviecat.py moviecat_gtk.py; do
	cp "$here/$f" "$L/lib/moviecat/$f.new"
	chmod 755 "$L/lib/moviecat/$f.new"
	mv "$L/lib/moviecat/$f.new" "$L/lib/moviecat/$f"
done
ln -sf ../lib/moviecat/moviecat.py "$L/bin/moviecat"
ln -sf ../lib/moviecat/moviecat_gtk.py "$L/bin/moviecat-gtk"
sed "s|^Exec=moviecat-gtk|Exec=$L/bin/moviecat-gtk|" "$here/$id.desktop" \
    > "$L/share/applications/$id.desktop"
cp "$here/$id.svg" "$L/share/icons/hicolor/scalable/apps/$id.svg"
update-desktop-database -q "$L/share/applications" 2>/dev/null || :
gtk-update-icon-cache -q -t -f "$L/share/icons/hicolor" 2>/dev/null || :
case ":$PATH:" in *":$L/bin:"*) ;; *)
	echo "note: add $L/bin to PATH (e.g. in ~/.bashrc)";;
esac
