# oi-userland PR: desktop/mac-sensors 1.2

Published 2026-11-13 on the user's yes: branch isoriano1968/oi-userland
`mac-sensors` (ed7c6b8a), PR https://github.com/OpenIndiana/oi-userland/pull/28357
(base oi/hipster). Pushed from a depth-1 scratch clone of bf309cf2 plus a
VM bundle.

Before that: local branch `mac-sensors` in the OI VM's worktree
~/src/oi-userland-macsensors (from origin/oi/hipster bf309cf2), one commit
ed7c6b8a by isoriano1968, no trailers. Built, linted and published to the
worktree's own repo (pkg://userland/desktop/system-monitor/mac-sensors@1.2).
Not pushed, no PR: pushing to isoriano1968/oi-userland and opening the PR
only on the user's yes.

Upstream: https://github.com/isoriano1968/mac-sensors (public since
2026-11-13), tag v1.2 = ef26d2a, tarball sha256 ce66a375...1c12.

## What would be published

Commit `ed7c6b8a desktop/mac-sensors: add 1.2` on bf309cf2:

| lines | file |
|------:|------|
| 47 | components/desktop/mac-sensors/Makefile |
| 33 | components/desktop/mac-sensors/mac-sensors.p5m |
| 29 | components/desktop/mac-sensors/manifests/sample-manifest.p5m |
| 11 | components/desktop/mac-sensors/pkg5 |

All new, text. Privacy grep (addresses, /home, /export, e-mail, host
names) found nothing.

## How each file was made

- Makefile: `templates/justmake.mk`, fields filled in, BUILD_BITS=NO_ARCH,
  install arguments PREFIX and PYTHON; the REQUIRED_PACKAGES block from
  `env - gmake RESOLVE_DEPS= REQUIRED_PACKAGES` (the plain target cannot
  resolve before the list exists).
- manifests/sample-manifest.p5m: `env - gmake sample-manifest`.
- mac-sensors.p5m: the sample manifest, copyright line, plus
  `depend library/desktop/gtk4` (loaded through gi, invisible to pkgdepend).
- pkg5: `env - gmake update-metadata`. No patches.

## PR text (draft)

Title: desktop/mac-sensors: add 1.2

Mac Sensors is a small GTK 4 app (Python, PyGObject, pycairo) that shows
the temperatures and fans of a machine on a drawing of it. On any machine
it reads the kernel sensor framework (/dev/sensors: coretemp, pchtemp,
amdnbtemp, ...). On Intel Macs it also reads the Apple SMC through
smcstat(8) of the applesmc driver, which I will propose to illumos-gate
separately; without it the app shows the CPU and chipset cards only.

Upstream: https://github.com/isoriano1968/mac-sensors (CDDL-1.0), release
v1.2. Built with justmake from the pristine tag tarball, no patches.

Tested on OpenIndiana 2026.10 (hipster) on a Mac Pro (Late 2013) and an
iMac (21.5-inch, Late 2013):

![Mac Pro](https://raw.githubusercontent.com/isoriano1968/mac-sensors/v1.2/screenshots/macpro6-1.png)
![iMac](https://raw.githubusercontent.com/isoriano1968/mac-sensors/v1.2/screenshots/imac14-1.png)

Note: the /dev/sensors nodes are root 0600 by default, so as a normal user
the app shows only the SMC values; that is a separate question for
illumos (minor_perm of ksensor).

## Follow-ups

- Upstream Makefile: `make install` twice into the same DESTDIR fails
  (writes over its own mode 0555 file); fix in 1.2.1 (rm -f / install(1)).
- ports/mac-sensors in this repo: build from the v1.2 tarball instead of
  the local copy (or retire it once the oi-userland package exists).

## Review comment 2026-11-14 (AndWac), not answered yet

AndWac points to the RBAC fragments other components ship (user_attr,
exec_attr, prof_attr under /etc/security/*.d), and suggests `ppriv -eD` to
find the missing privilege (likely file_dac_read). CI passes.

What the app does today: it opens /dev/sensors/temperature/<class>/<name>
itself (Python, SENSOR_IOCTL_SCALAR). The nodes are root 0600, so a normal
user gets EACCES; the SMC values come through smcstat(8) and work. The fan
presets already go through pfexec + smcfan(8) + the "Apple SMC Fan Control"
profile in driver/sensor/applesmc, so the RBAC route fits the package.

Done 2026-11-14 (user: "Yes, both"):
- Privileges, from the illumos source (uts/common/io/ksensor/ksensor_drv.c):
  `ksensor_open()` refuses callers that fail `drv_priv()` (sys_devices), and
  the nodes are root 0600 (file_dac_read). Both are needed.
- Upstream tree ~/Sources/mac-sensors (local, not committed or pushed):
  version 1.3 = the fan presets from ports/mac-sensors + `ksensor-read.c`
  (C, no arguments; keeps only file_read + the two privileges and only if
  held; empties its inheritable/limit sets; drops the two after reading) +
  data/mac-sensors.exec_attr
  (`Mac Sensors:solaris:cmd:::/usr/lib/mac-sensors/ksensor-read:privs=file_dac_read,sys_devices`)
  + data/mac-sensors.prof_attr ("Mac Sensors" and
  `Console User::::profiles=Mac Sensors`; fragments merge, as
  library-audio-gstreamer's line shows on the VM). Makefile: builds the
  helper, rm -f before install (the install-twice follow-up). App: reads
  directly, on PermissionError switches to `pfexec ksensor-read`.
- Tested on the VM (no ksensor nodes there): -Werror build, install twice,
  helper runs as user/root/with the two privileges, exit 0. **Not yet
  tested on a Mac with /dev/sensors.**
- ports/mac-sensors synced: mac-sensors@1.3-2026.0.0.1, VM
  ~/src/ports/mac-sensors-rbac-1.p5p sha256
  f553516c163ebec54bcefd965c7d987413f9ca06a57e45eee7ee7bd516c42fdc
  (fragments with restart_fmri svc:/system/rbac:default).
- Reply posted on the user's yes:
  https://github.com/OpenIndiana/oi-userland/pull/28357#issuecomment-6883117261
- Next: Mac test (install the p5p, CPU card as the normal user, `profiles`
  shows "Mac Sensors"), then commit + push upstream 1.3 + tag v1.3, then
  update the PR's component to 1.3 (BUILD_BITS=64 for the helper,
  sample-manifest, REQUIRED_PACKAGES): each push on the user's yes.

Earlier plan, for reference:
Plan (to confirm with `ppriv -eD` on a Mac before building):
- not file_dac_read on the whole Python/GTK process (that would let it read
  any file); instead a small read-only helper,
  /usr/lib/mac-sensors/ksensor-read, that only opens nodes under
  /dev/sensors and prints the scalar values;
- exec_attr.d/mac-sensors: `Mac Sensors:solaris:cmd:::/usr/lib/mac-sensors/ksensor-read:privs=file_dac_read`;
  prof_attr.d/mac-sensors: the "Mac Sensors" profile;
- who gets it: the console user (policy.conf CONSOLE_USER, "Console User"
  profile) if a prof_attr.d fragment may add to that profile (check how
  fragments with the same name merge), otherwise documented `usermod -P`;
- the app runs the helper with pfexec and falls back to the SMC values as
  today when the profile is missing.
Alternative upstream: ksensor nodes readable by everyone (temperatures are
not secret; Linux hwmon is world-readable) in illumos. That is a separate
illumos change; U decides (open-topics 4.3).

Draft reply (user's name, only on the user's yes):

    Thanks, that is the right direction. ppriv -eD confirms <privilege>
    for opening /dev/sensors/*. Rather than giving the whole GTK app
    file_dac_read, I will add a small read-only helper that only reads the
    /dev/sensors nodes, give it the privilege through an exec_attr.d /
    prof_attr.d "Mac Sensors" profile (the same way smcfan gets its
    "Apple SMC Fan Control" profile), and let the app run it with pfexec.
    I'll update the PR with 1.3 once that is tested.
