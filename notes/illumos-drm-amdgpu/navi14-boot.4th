\ Navi 14 stage 2 (navi14-stage-plan.md) on the OI-Mac live stick: the same
\ live system with a second boot archive in which amdgpu binds to the
\ Radeon Pro 5500M at boot (alias pciex1002,7340.106b.20f, Display Core
\ masked off, runtime PM/ASPM/audio off, halt on panic) and
\ site/navi14-bootlog logs the kernel messages to the stick's OIDATA.
\ The EFI framebuffer mode stays as the firmware set it (headless attach).
\
\ Copyright 2026 isoriano1968. CDDL-1.0.
: boot_amdgpu ( N -- NOTREACHED )
	drop
	\ The loader loaded unix and the default archive before the menu:
	\ load them again with the test archive.
	s" unload" evaluate
	s" load /platform/i86pc/kernel/amd64/unix" evaluate
	s" load -t rootfs /platform/i86pc/amd64/boot_archive-amdgpu" evaluate
	\ No language/keyboard questions (media-fs-root: US English, sshd on),
	\ so the boot logger starts without anyone at the keyboard.
	s" set livessh=enable" evaluate
	0 boot
;
