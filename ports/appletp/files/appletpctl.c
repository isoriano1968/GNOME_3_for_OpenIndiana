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
 * appletpctl: the T2 Mac trackpad's settings (appletp(4D),
 * /dev/appletp/ctl), with atopcasectl(8)'s keys so that the Mac Input
 * settings app serves both MacBook trackpads alike.
 *
 *   appletpctl                    show them, key=value per line
 *   appletpctl set key=value...   change them (saved when run as root)
 *   appletpctl apply              /etc/appletp/settings to the driver
 *
 * Keys: multitouch tap twofinger natural horizontal (0/1), speed and
 * scroll-speed (1-10), palm (0 = off), dwt (disable while typing: 0 off,
 * 1 on = 500 ms, or the milliseconds).
 */

#include <sys/types.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <stropts.h>
#include "appletp_io.h"

#define	CTL		"/dev/appletp/ctl"
#define	SETTINGS_DIR	"/etc/appletp"
#define	SETTINGS	SETTINGS_DIR "/settings"
#define	DWT_DEFAULT	500

typedef struct key {
	const char	*k_name;
	size_t		k_off;
	int		k_min, k_max;
} key_t_;

#define	OFF(f)	offsetof(appletp_settings_t, f)
static const key_t_ keys[] = {
	{ "multitouch",		OFF(aps_multitouch),	0, 1 },
	{ "tap",		OFF(aps_tap),		0, 1 },
	{ "twofinger",		OFF(aps_twofinger),	0, 1 },
	{ "natural",		OFF(aps_natural),	0, 1 },
	{ "horizontal",		OFF(aps_horiz),		0, 1 },
	{ "speed",		OFF(aps_speed),		1, 10 },
	{ "scroll-speed",	OFF(aps_scroll_speed),	1, 10 },
	{ "palm",		OFF(aps_palm),		0, 30000 },
	{ "dwt",		OFF(aps_dwt_ms),	0, 5000 },
};
#define	NKEYS	(sizeof (keys) / sizeof (keys[0]))

static int32_t *
field(appletp_settings_t *st, const key_t_ *k)
{
	return ((int32_t *)((char *)st + k->k_off));
}

static void
blank(appletp_settings_t *st)
{
	uint_t i;

	bzero(st, sizeof (*st));
	st->aps_vers = APPLETP_SETTINGS_VERS;
	for (i = 0; i < NKEYS; i++)
		*field(st, &keys[i]) = -1;
}

/* key=value into st; -1 when bad */
static int
parse(appletp_settings_t *st, char *kv)
{
	char *v = strchr(kv, '='), *end;
	long l;
	uint_t i;

	if (v == NULL)
		return (-1);
	*v++ = '\0';
	for (i = 0; i < NKEYS; i++) {
		if (strcmp(kv, keys[i].k_name) != 0)
			continue;
		l = strtol(v, &end, 10);
		if (*v == '\0' || *end != '\0')
			return (-1);
		if (strcmp(kv, "dwt") == 0 && l == 1)
			l = DWT_DEFAULT;
		if (l < keys[i].k_min || l > keys[i].k_max)
			return (-1);
		*field(st, &keys[i]) = (int32_t)l;
		return (0);
	}
	return (-1);
}

static int
ctl(int cmd, appletp_settings_t *st, int quiet)
{
	struct strioctl si;
	int fd, ret;

	/* reading needs no write permission; only SET does */
	fd = open(CTL, cmd == APPLETP_IOC_GET ? O_RDONLY : O_RDWR);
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

static void
load(appletp_settings_t *st)
{
	FILE *f;
	char line[128];

	blank(st);
	if ((f = fopen(SETTINGS, "r")) == NULL)
		return;
	while (fgets(line, sizeof (line), f) != NULL) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] != '#' && line[0] != '\0')
			(void) parse(st, line);
	}
	(void) fclose(f);
}

static int
save(appletp_settings_t *st)
{
	char tmp[] = SETTINGS ".XXXXXX";
	FILE *f;
	uint_t i;
	int fd;

	(void) mkdir(SETTINGS_DIR, 0755);
	if ((fd = mkstemp(tmp)) < 0 || (f = fdopen(fd, "w")) == NULL) {
		perror(SETTINGS);
		return (-1);
	}
	(void) fprintf(f, "# trackpad settings (appletpctl(8))\n");
	for (i = 0; i < NKEYS; i++) {
		if (*field(st, &keys[i]) != -1)
			(void) fprintf(f, "%s=%d\n", keys[i].k_name,
			    *field(st, &keys[i]));
	}
	(void) fchmod(fd, 0644);
	if (fclose(f) != 0 || rename(tmp, SETTINGS) != 0) {
		perror(SETTINGS);
		(void) unlink(tmp);
		return (-1);
	}
	return (0);
}

int
main(int argc, char **argv)
{
	appletp_settings_t st, saved;
	uint_t i;
	int a, err = 0;

	if (argc == 1) {
		blank(&st);
		if (ctl(APPLETP_IOC_GET, &st, 0) != 0)
			return (1);
		for (i = 0; i < NKEYS; i++) {
			int32_t v = *field(&st, &keys[i]);

			(void) printf("%s=%d\n", keys[i].k_name,
			    strcmp(keys[i].k_name, "dwt") == 0 ? v > 0 : v);
		}
		(void) printf("dwt-ms=%d\n", st.aps_dwt_ms);
		return (0);
	}
	if (strcmp(argv[1], "apply") == 0 && argc == 2) {
		load(&st);
		return (ctl(APPLETP_IOC_SET, &st, 0) == 0 ? 0 : 1);
	}
	if (strcmp(argv[1], "set") != 0 || argc < 3) {
		(void) fprintf(stderr, "usage: appletpctl [set key=value ... | "
		    "apply]\n");
		return (2);
	}
	blank(&st);
	load(&saved);
	for (a = 2; a < argc; a++) {
		char *kv = strdup(argv[a]);

		if (kv == NULL || parse(&st, argv[a]) != 0 ||
		    parse(&saved, kv) != 0) {
			(void) fprintf(stderr, "appletpctl: bad setting %s\n",
			    kv != NULL ? kv : argv[a]);
			err = 2;
		}
		free(kv);
	}
	if (err != 0)
		return (err);
	if (ctl(APPLETP_IOC_SET, &st, 0) != 0)
		err = 1;
	if (geteuid() == 0) {
		if (save(&saved) != 0)
			err = 1;
	} else {
		(void) fprintf(stderr, "appletpctl: not saved (needs the "
		    "\"Mac Input Settings\" profile: pfexec appletpctl ...)\n");
	}
	return (err);
}
