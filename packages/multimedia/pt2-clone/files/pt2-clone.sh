#!/bin/sh
#
# pt2-clone -- start the ProTracker 2 clone (/usr/lib/pt2-clone/pt2-clone).
#
# pt2-clone reads protracker.ini from the current directory, then
# ~/.config/protracker, then ~/.protracker, and says "CONFIG NOT FOUND!"
# without one.  On the first start this wrapper copies the default
# (/usr/share/pt2-clone/protracker.ini) to ~/.config/protracker, where the
# user can change it.  Arguments go to pt2-clone (a module to load and play).
#
CONF=$HOME/.config/protracker

if [ ! -f protracker.ini ] && [ ! -f "$CONF/protracker.ini" ] &&
   [ ! -f "$HOME/.protracker/protracker.ini" ]; then
	mkdir -p "$CONF" && cp /usr/share/pt2-clone/protracker.ini "$CONF/"
fi

exec /usr/lib/pt2-clone/pt2-clone "$@"
