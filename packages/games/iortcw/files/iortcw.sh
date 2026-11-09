#!/bin/sh
#
# iortcw -- start Return to Castle Wolfenstein with the engines in
# /usr/lib/iortcw: single player when called as iortcw-sp (or iortcw),
# multiplayer as iortcw-mp, the MP dedicated server as iortcw-ded.
#
# The game data is the user's own: put the pak files of your copy of the
# game (pak0.pk3, sp_pak1-4.pk3, mp_pak0-5.pk3, ...; GOG's "Main" folder)
# in
#
#     ${XDG_DATA_HOME:-~/.local/share}/iortcw/main
#
# An older ~/.wolf is taken when that is where the data is; RTCW_HOME names
# any other directory (the one that holds main).
#
LIBDIR=/usr/lib/iortcw
ARCH=x86_64

case ${0##*/} in
*-mp)	engine=$LIBDIR/iowolfmp.$ARCH ;;
*-ded)	engine=$LIBDIR/iowolfded.$ARCH ;;
*)	engine=$LIBDIR/iowolfsp.$ARCH ;;
esac

xdg=${XDG_DATA_HOME:-$HOME/.local/share}/iortcw
if [ -n "$RTCW_HOME" ]; then
	home=$RTCW_HOME
elif [ ! -f "$xdg/main/pak0.pk3" ] && [ -f "$HOME/.wolf/main/pak0.pk3" ]; then
	home=$HOME/.wolf
else
	home=
fi

if [ -z "$home" ] && [ ! -f "$xdg/main/pak0.pk3" ]; then
	msg="No Return to Castle Wolfenstein data found: put the pak files from your copy of the game (its Main folder) into $xdg/main (or set RTCW_HOME)."
	echo "iortcw: $msg" >&2
	if [ ! -t 2 ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] && command -v zenity >/dev/null 2>&1; then
		zenity --error --title="Return to Castle Wolfenstein" --text="$msg" 2>/dev/null
	fi
	exit 1
fi

if [ -n "$home" ]; then
	exec "$engine" +set fs_basepath "$LIBDIR" +set fs_homepath "$home" "$@"
fi
exec "$engine" +set fs_basepath "$LIBDIR" "$@"
