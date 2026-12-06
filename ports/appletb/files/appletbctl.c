/*
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source.  A copy of the CDDL is also available via the Internet at
 * http://www.illumos.org/license/CDDL.
 */

/*
 * Copyright 2026 isoriano1968
 */

/*
 * appletbctl: the Touch Bar's settings (appletb(4D), /dev/appletb/ctl).
 *
 *   appletbctl                    show them, key=value per line
 *   appletbctl set key=value...   change them
 *   appletbctl apply              /etc/appletb/settings to the driver (boot)
 *
 * Keys:
 *   mode         fn (Esc, F1-F12), media (brightness, media, volume),
 *                esc (Esc only), off
 *   bright       on, dim, off (the backlight now; not saved)
 *   kbd-backlight  0 (off) to kbd-backlight-max: the T2 Macs' keyboard
 *                backlight now (not saved; GNOME/UPower keep it)
 *   dim-timeout  seconds without input before the bar dims, 0 never
 *   off-timeout  seconds after dimming before it goes off, 0 never
 *
 * mode, dim-timeout and off-timeout are saved in /etc/appletb/settings
 * when run as root (the Mac Input Settings profile); the timeouts are
 * used by the session's idle agent (appletb-idle).
 */

#include <sys/types.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stropts.h>
#include "appletb_io.h"

#define	CTL		"/dev/appletb/ctl"
#define	SETTINGS_DIR	"/etc/appletb"
#define	SETTINGS	SETTINGS_DIR "/settings"

static const char *modes[] = { "esc", "fn", "media", "off" };
static const char *brights[] = { "off", "dim", "on" };

typedef struct saved {
	int	mode;		/* -1: not set */
	int	dim;
	int	off;
} saved_t;

static int
lookup(const char *v, const char **names, int n)
{
	int i;
	char *end;
	long l;

	for (i = 0; i < n; i++) {
		if (strcmp(v, names[i]) == 0)
			return (i);
	}
	l = strtol(v, &end, 10);
	if (*v != '\0' && *end == '\0' && l >= 0 && l < n)
		return ((int)l);
	return (-1);
}

static int
seconds(const char *v)
{
	char *end;
	long l = strtol(v, &end, 10);

	return (*v != '\0' && *end == '\0' && l >= 0 && l <= 86400 ?
	    (int)l : -1);
}

static void
load(saved_t *s)
{
	FILE *f;
	char line[128], *eq;

	s->mode = -1;
	s->dim = 60;
	s->off = 15;
	if ((f = fopen(SETTINGS, "r")) == NULL)
		return;
	while (fgets(line, sizeof (line), f) != NULL) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '#' || (eq = strchr(line, '=')) == NULL)
			continue;
		*eq++ = '\0';
		if (strcmp(line, "mode") == 0)
			s->mode = lookup(eq, modes, 4);
		else if (strcmp(line, "dim-timeout") == 0 && seconds(eq) >= 0)
			s->dim = seconds(eq);
		else if (strcmp(line, "off-timeout") == 0 && seconds(eq) >= 0)
			s->off = seconds(eq);
	}
	(void) fclose(f);
}

static int
save(const saved_t *s)
{
	FILE *f;
	char tmp[] = SETTINGS ".XXXXXX";
	int fd;

	(void) mkdir(SETTINGS_DIR, 0755);
	if ((fd = mkstemp(tmp)) < 0 || (f = fdopen(fd, "w")) == NULL) {
		perror(SETTINGS);
		return (-1);
	}
	(void) fprintf(f, "# Touch Bar settings (appletbctl(8))\n");
	if (s->mode >= 0)
		(void) fprintf(f, "mode=%s\n", modes[s->mode]);
	(void) fprintf(f, "dim-timeout=%d\noff-timeout=%d\n", s->dim, s->off);
	(void) fchmod(fd, 0644);
	if (fclose(f) != 0 || rename(tmp, SETTINGS) != 0) {
		perror(SETTINGS);
		(void) unlink(tmp);
		return (-1);
	}
	return (0);
}

static int
ctl_ioctl(int cmd, appletb_settings_t *st, int quiet)
{
	struct strioctl si;
	int fd, ret;

	/* reading needs no write permission; only SET does */
	fd = open(CTL, cmd == APPLETB_IOC_GET ? O_RDONLY : O_RDWR);
	if (fd < 0) {
		if (!quiet)
			perror(CTL);
		return (-1);
	}
	si.ic_cmd = cmd;
	si.ic_timout = 0;
	si.ic_len = sizeof (*st);
	si.ic_dp = (char *)st;
	ret = ioctl(fd, I_STR, &si);
	if (ret < 0 && !quiet)
		perror(CTL);
	(void) close(fd);
	return (ret < 0 ? -1 : 0);
}

static int
set_driver(int mode, int bright, int kbl)
{
	appletb_settings_t st;

	bzero(&st, sizeof (st));
	st.ats_vers = APPLETB_SETTINGS_VERS;
	st.ats_mode = mode;
	st.ats_bright = bright;
	st.ats_kbd_bl = kbl;
	return (ctl_ioctl(APPLETB_IOC_SET, &st, 0));
}

static int
show(void)
{
	appletb_settings_t st;
	saved_t s;

	load(&s);
	bzero(&st, sizeof (st));
	st.ats_vers = APPLETB_SETTINGS_VERS;
	if (ctl_ioctl(APPLETB_IOC_GET, &st, 1) == 0) {
		(void) printf("mode=%s\n", st.ats_mode >= 0 && st.ats_mode < 4 ?
		    modes[st.ats_mode] : "?");
		(void) printf("bright=%s\n", st.ats_bright >= 0 &&
		    st.ats_bright < 3 ? brights[st.ats_bright] : "?");
		(void) printf("keys=%d\nbacklight=%d\n",
		    (st.ats_present & 1) != 0, (st.ats_present & 2) != 0);
		if ((st.ats_present & 4) != 0)
			(void) printf("kbd-backlight=%d\nkbd-backlight-max=%d\n",
			    st.ats_kbd_bl, st.ats_kbd_bl_max);
	} else {
		(void) printf("mode=%s\n", s.mode >= 0 ? modes[s.mode] : "?");
		(void) printf("keys=0\nbacklight=0\n");
	}
	(void) printf("dim-timeout=%d\noff-timeout=%d\n", s.dim, s.off);
	return (0);
}

int
main(int argc, char **argv)
{
	saved_t s;
	int i, mode = -1, bright = -1, kbl = -1, persist = 0, err = 0;

	if (argc == 1)
		return (show());
	load(&s);
	if (strcmp(argv[1], "apply") == 0 && argc == 2) {
		if (s.mode < 0)
			return (0);
		return (set_driver(s.mode, -1, -1) == 0 ? 0 : 1);
	}
	if (strcmp(argv[1], "set") != 0 || argc < 3) {
		(void) fprintf(stderr, "usage: appletbctl [set key=value ... | "
		    "apply]\n  mode=fn|media|esc|off bright=on|dim|off "
		    "dim-timeout=S off-timeout=S kbd-backlight=N\n");
		return (2);
	}
	for (i = 2; i < argc; i++) {
		char *k = argv[i], *v = strchr(k, '=');

		if (v == NULL) {
			err = 1;
			break;
		}
		*v++ = '\0';
		if (strcmp(k, "mode") == 0 &&
		    (mode = lookup(v, modes, 4)) >= 0) {
			s.mode = mode;
			persist = 1;
		} else if (strcmp(k, "bright") == 0 &&
		    (bright = lookup(v, brights, 3)) >= 0) {
			/* runtime only */
		} else if (strcmp(k, "kbd-backlight") == 0 &&
		    (kbl = seconds(v)) >= 0) {
			/* runtime only */
		} else if (strcmp(k, "dim-timeout") == 0 && seconds(v) >= 0) {
			s.dim = seconds(v);
			persist = 1;
		} else if (strcmp(k, "off-timeout") == 0 && seconds(v) >= 0) {
			s.off = seconds(v);
			persist = 1;
		} else {
			(void) fprintf(stderr, "appletbctl: bad setting %s=%s\n",
			    k, v);
			err = 1;
		}
	}
	if (err)
		return (2);
	if ((mode >= 0 || bright >= 0 || kbl >= 0) &&
	    set_driver(mode, bright, kbl) != 0)
		err = 1;
	if (persist && geteuid() == 0 && save(&s) != 0)
		err = 1;
	else if (persist && geteuid() != 0)
		(void) fprintf(stderr, "appletbctl: not saved (needs the "
		    "\"Mac Input Settings\" profile: pfexec appletbctl ...)\n");
	return (err);
}
