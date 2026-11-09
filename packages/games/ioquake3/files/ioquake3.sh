#!/bin/sh
#
# ioquake3 -- start Quake III Arena (or the dedicated server, when called
# as ioq3ded) with the engine in /usr/lib/ioquake3.
#
# The game data is the user's own: put pak0.pk3 (and the point release's
# pak1-8.pk3) in
#
#     ${XDG_DATA_HOME:-~/.local/share}/Quake3/baseq3
#
# and Team Arena's paks in .../Quake3/missionpack.  An older ~/.q3a, as other
# ports use it, is taken when that is where the data is; Q3_HOME names any
# other directory (the one that holds baseq3).
#
LIBDIR=/usr/lib/ioquake3

case ${0##*/} in
*ded)	engine=$LIBDIR/ioq3ded ;;
*)	engine=$LIBDIR/ioquake3 ;;
esac

xdg=${XDG_DATA_HOME:-$HOME/.local/share}/Quake3
if [ -n "$Q3_HOME" ]; then
	home=$Q3_HOME
elif [ ! -f "$xdg/baseq3/pak0.pk3" ] && [ -f "$HOME/.q3a/baseq3/pak0.pk3" ]; then
	home=$HOME/.q3a
else
	home=
fi

if [ -z "$home" ] && [ ! -f "$xdg/baseq3/pak0.pk3" ]; then
	msg="No Quake III Arena data found: put pak0.pk3 from your copy of the game into $xdg/baseq3 (or set Q3_HOME)."
	echo "ioquake3: $msg" >&2
	if [ ! -t 2 ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] && command -v zenity >/dev/null 2>&1; then
		zenity --error --title="Quake III Arena" --text="$msg" 2>/dev/null
	fi
	exit 1
fi

if [ -n "$home" ]; then
	exec "$engine" +set fs_basepath "$LIBDIR" +set fs_homepath "$home" "$@"
fi
# The data is in the XDG directory.  If a ~/.q3a exists as well, ioquake3
# would stop and ask (in a dialog) whether to migrate it, unless the XDG
# config directory exists: then it takes the XDG layout without asking.
mkdir -p "${XDG_CONFIG_HOME:-$HOME/.config}/Quake3"
exec "$engine" +set fs_basepath "$LIBDIR" "$@"
