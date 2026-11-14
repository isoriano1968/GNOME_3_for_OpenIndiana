# OpenIndiana project (OpenIndiana on the Sun X7-2)

Rules and facts for every session in this folder. The global rules in
~/.claude/CLAUDE.md apply as well (the AMIX box rules only when the A3000 is
touched). The sister project for Solaris 11 is ~/Sources/Solaris; keep the
two in step where they share work (toolchains, AMIX ports).

## Systems

- **Sun X7-2** (the host): Debian 13 (Linux) at 192.168.0.150, login
  `isoriano`, key access works. Runs
  VirtualBox with two VMs. Its ILOM address is a separate topic.
- **OpenIndiana** (VirtualBox VM "OpenIndiana"): this project's system.
  Address: **192.168.0.236** via DHCP (2026-11-09; .153 once: it can
  change on a restart; find it with a ping round + `ip neigh` on the host),
  MAC 08:00:27:22:4b:14; 32 GB RAM, **14 vCPUs** (since 2026-11-09, was 24,
  which spanned both NUMA nodes), large pages on, graphics **VBoxSVGA with
  128 MB** (Xorg uses vboxvideo); no Guest Additions. Builds at -j14 or less.
- **Solaris 11 CBE** (VirtualBox VM "Solaris 11 CBE"): the sister project's,
  at 192.168.0.235 (DHCP); same settings (14 vCPUs, VBoxSVGA 128 MB).
- VirtualBox host key is Compose (the Sun keyboard has no Right Ctrl).

## Access

- ssh with the dedicated key only:
  `ssh -i ~/.ssh/id_ed25519_x72 -o IdentitiesOnly=yes -o BatchMode=yes isoriano@HOST`
  The user installs the public key (~/.ssh/id_ed25519_x72.pub) on the host
  and in each VM. Until a system has it, the user runs the commands there.
- **Never enter or ask for passwords**, not for ssh, sudo, pfexec or su.
  Root work: `sudo -n` (passwordless for isoriano in both VMs since
  2026-11-08: a NOPASSWD line at the end of /etc/sudoers, because the
  installer's own password rule comes later than /etc/sudoers.d). Say
  before each root step what it does.
- Key access works on the host and in both VMs (2026-11-08).
- Ask before: restarting or powering off a VM or the X7-2, changing the
  host's or a VM's network, ZFS pools, boot environments, users or SMF
  services, and before installing system packages. Package installs from a
  repository change the system: say what and from where first.
- The two VMs share the X7-2's CPUs and memory. Since 2026-11-14 (user:
  waiting was too long) normal builds may run in parallel, at most two at
  a time on the OI VM (36 vCPUs, 80 GB), e.g. VS Code next to amdgpu,
  while VM disk stays above 20 GB free (`zfs list rpool`). Still alone:
  Chromium/Electron/LLVM-size builds, and any build whose time is being
  measured. Check what the other VM is doing before a long build.
- Clean up your own temporary files at once (/tmp, /var/tmp, build dirs).

## Goals

1. **Our gcc toolchains hosted on OpenIndiana**: the AMIX cross compilers
   (gcc 14 for 68060 AMIX userland, gcc 2.7 for AMIX itself) built to run on
   OpenIndiana, so AMIX can be cross-built from here. Sources and build
   scripts: ~/Sources/usr-amix/amix-userland components/developer/gcc-14 and
   gcc-27 (toolchain/build-cross.sh, patch-gcc-*.py, install-specs.sh); the
   AMIX sysroot comes from the P52 (~/opt/m68k-amix-sysroot).
2. **Packages** the OpenIndiana way: oi-userland components
   (components/<category>/<name> with Makefile, pristine download, patches/,
   .p5m manifest, license), published to a local IPS repository. amix-userland
   follows the same style, so its components are the closest model. Nothing
   copied in by hand.
3. **Ports of our AMIX work** where they make sense on OpenIndiana (CDE
   apps, tools); and illumos as a reference to compare AMIX's SVR4 behaviour
   with.

## Layout

- `toolchains/` cross toolchains hosted on OpenIndiana (build scripts, patches)
- `packages/` oi-userland-style components (one directory per component)
- `ports/` AMIX work ported to OpenIndiana
- `tools/` helper scripts for this project
- `notes/` findings about the systems (versions, settings, traps)

## Git

- Commit as isoriano1968 <81116077+isoriano1968@users.noreply.github.com>
  (set in this repo), never a Co-Authored-By or other attribution trailer.
- Commit and push only when the user asks. No binaries, no downloaded
  archives in git (see .gitignore).
- GitHub: origin is github.com/isoriano1968/GNOME_3_for_OpenIndiana, the
  user's PUBLIC 2024 GNOME 3 dependency survey. It is for GNOME only: never
  push this repo's main there; it holds the AMIX toolchains, games, ports
  and notes too (pushed by mistake on 2026-11-09 and reverted to c921177).
  What goes to GitHub, and where, is the user's decision each time; say
  exactly which files a push would publish before asking. main does not
  track origin. Several sessions commit here: stage only your own files.
- gh on the P52: ~/.local/bin/gh (no root; the P52's sudo needs a password).
  The user signs it in; never enter a token. Forking, pushing to or opening
  PRs on other repositories (e.g. OpenIndiana/oi-userland) only on the
  user's yes at that moment.
