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
 * atopcasectl: settings of atopcase(4D), the MacBook SPI keyboard and
 * trackpad, through /dev/atopcase/ctl.
 *
 *   atopcasectl                    show the settings (key=value)
 *   atopcasectl set key=value ...  change them and save them
 *   atopcasectl apply              load the saved ones (boot service)
 *
 * Saved in /etc/atopcase/settings (key=value lines); the boot service
 * svc:/system/input/atopcase-settings runs "atopcasectl apply".
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stropts.h>
#include <stddef.h>
#include <sys/stat.h>
#include "atopcase_io.h"

#define	CTL_DEV		"/dev/atopcase/ctl"
#define	SETTINGS_DIR	"/etc/atopcase"
#define	SETTINGS	SETTINGS_DIR "/settings"

typedef struct key {
	const char	*k_name;
	size_t		k_off;
	int		k_lo, k_hi;
	int		k_ro;
} key_t_;

#define	OFF(f)	offsetof(atopcase_settings_t, f)
static const key_t_ keys[] = {
	{ "multitouch",		OFF(ast_multitouch),	0, 1, 0 },
	{ "tap",		OFF(ast_tap),		0, 1, 0 },
	{ "natural",		OFF(ast_natural),	0, 1, 0 },
	{ "twofinger",		OFF(ast_twofinger),	0, 1, 0 },
	{ "horizontal",		OFF(ast_horiz),		0, 1, 0 },
	{ "ctrl-click",		OFF(ast_ctrl_click),	0, 1, 0 },
	{ "speed",		OFF(ast_speed),		1, 10, 0 },
	{ "scroll-speed",	OFF(ast_scroll_speed),	1, 10, 0 },
	{ "palm",		OFF(ast_palm),		0, 30000, 0 },
	{ "iso-swap",		OFF(ast_iso_swap),	0, 1, 0 },
	{ "backlight",		OFF(ast_backlight),	0, 100, 0 },
};
#define	NKEYS	(sizeof (keys) / sizeof (keys[0]))

#define	FIELD(as, k)	((int32_t *)((char *)(as) + (k)->k_off))

static const char *progname = "atopcasectl";

static int
ctl_ioctl(int cmd, atopcase_settings_t *as)
{
	struct strioctl si;
	int fd, err;

	if ((fd = open(CTL_DEV, cmd == ATOPCASE_IOC_GET ? O_RDONLY : O_RDWR)) <
	    0) {
		(void) fprintf(stderr, "%s: %s: %s\n", progname, CTL_DEV,
		    strerror(errno));
		return (-1);
	}
	si.ic_cmd = cmd;
	si.ic_timout = 0;
	si.ic_len = sizeof (*as);
	si.ic_dp = (char *)as;
	err = ioctl(fd, I_STR, &si);
	if (err < 0)
		(void) fprintf(stderr, "%s: %s: %s\n", progname,
		    cmd == ATOPCASE_IOC_GET ? "get" : "set", strerror(errno));
	(void) close(fd);
	return (err < 0 ? -1 : 0);
}

static const key_t_ *
find_key(const char *name, size_t len)
{
	size_t i;

	for (i = 0; i < NKEYS; i++)
		if (strlen(keys[i].k_name) == len &&
		    strncmp(keys[i].k_name, name, len) == 0)
			return (&keys[i]);
	return (NULL);
}

/* "key=value" into `as'; 0 or -1 (with a message) */
static int
parse_pair(const char *s, atopcase_settings_t *as, const char *where)
{
	const char *eq = strchr(s, '=');
	const key_t_ *k;
	char *end;
	long v;

	if (eq == NULL || (k = find_key(s, eq - s)) == NULL) {
		(void) fprintf(stderr, "%s: %s: unknown setting \"%s\"\n",
		    progname, where, s);
		return (-1);
	}
	if (k->k_ro)
		return (0);
	errno = 0;
	v = strtol(eq + 1, &end, 10);
	if (errno != 0 || end == eq + 1 || (*end != '\0' && *end != '\n') ||
	    v < k->k_lo || v > k->k_hi) {
		(void) fprintf(stderr, "%s: %s: %s must be %d-%d\n", progname,
		    where, k->k_name, k->k_lo, k->k_hi);
		return (-1);
	}
	*FIELD(as, k) = (int32_t)v;
	return (0);
}

static void
unset_all(atopcase_settings_t *as)
{
	size_t i;

	(void) memset(as, 0, sizeof (*as));
	as->ast_vers = ATOPCASE_SETTINGS_VERS;
	for (i = 0; i < NKEYS; i++)
		*FIELD(as, &keys[i]) = -1;
}

static void
print(FILE *f, const atopcase_settings_t *as, int with_ro)
{
	size_t i;

	for (i = 0; i < NKEYS; i++)
		if (with_ro || !keys[i].k_ro)
			(void) fprintf(f, "%s=%d\n", keys[i].k_name,
			    *FIELD(as, &keys[i]));
}

static int
save(void)
{
	atopcase_settings_t as;
	FILE *f;

	if (ctl_ioctl(ATOPCASE_IOC_GET, &as) != 0)
		return (-1);
	(void) mkdir(SETTINGS_DIR, 0755);
	if ((f = fopen(SETTINGS ".new", "w")) == NULL) {
		(void) fprintf(stderr, "%s: %s: %s\n", progname,
		    SETTINGS ".new", strerror(errno));
		return (-1);
	}
	(void) fprintf(f, "# atopcase(4D) settings, written by atopcasectl "
	    "set; applied at boot\n");
	print(f, &as, 0);
	if (fclose(f) != 0 || rename(SETTINGS ".new", SETTINGS) != 0) {
		(void) fprintf(stderr, "%s: %s: %s\n", progname, SETTINGS,
		    strerror(errno));
		return (-1);
	}
	return (0);
}

static int
apply(void)
{
	atopcase_settings_t as;
	char line[256], where[64];
	FILE *f;
	int n = 0, bad = 0;

	if ((f = fopen(SETTINGS, "r")) == NULL)
		return (errno == ENOENT ? 0 : -1);
	unset_all(&as);
	while (fgets(line, sizeof (line), f) != NULL) {
		n++;
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '#' || line[0] == '\0')
			continue;
		(void) snprintf(where, sizeof (where), "%s:%d", SETTINGS, n);
		if (parse_pair(line, &as, where) != 0)
			bad++;
	}
	(void) fclose(f);
	if (ctl_ioctl(ATOPCASE_IOC_SET, &as) != 0)
		return (-1);
	return (bad ? -1 : 0);
}

static void
usage(void)
{
	size_t i;

	(void) fprintf(stderr, "usage: %s [set key=value ... | apply]\n"
	    "settings:", progname);
	for (i = 0; i < NKEYS; i++)
		if (!keys[i].k_ro)
			(void) fprintf(stderr, " %s (%d-%d)", keys[i].k_name,
			    keys[i].k_lo, keys[i].k_hi);
	(void) fprintf(stderr, "\n");
	exit(2);
}

int
main(int argc, char **argv)
{
	atopcase_settings_t as;
	int i;

	if (argc == 1) {
		if (ctl_ioctl(ATOPCASE_IOC_GET, &as) != 0)
			return (1);
		print(stdout, &as, 1);
		return (0);
	}
	if (strcmp(argv[1], "apply") == 0 && argc == 2)
		return (apply() == 0 ? 0 : 1);
	if (strcmp(argv[1], "set") != 0 || argc < 3)
		usage();

	unset_all(&as);
	for (i = 2; i < argc; i++)
		if (parse_pair(argv[i], &as, "set") != 0)
			return (2);
	if (ctl_ioctl(ATOPCASE_IOC_SET, &as) != 0)
		return (1);
	return (save() == 0 ? 0 : 1);
}
