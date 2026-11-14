# illumos-drm: question to Toasterson about an amdgpu port (Mac Pro 2013)

DRAFT, not sent. In the user's name, first person. Goes to Toasterson
(code.aopc.cloud/illumos/illumos-drm) only when the user says so, by the way
the user picks (an issue there, one mail, or together with the Haswell
report in `notes/illumos-drm-haswell/toasterson-report.md`).
Open before sending: the user's OK on the text, and
whether to boot OpenIndiana on the Mac Pro first (live USB) so the hardware section
can say what works.

---

**Subject: amdgpu on illumos-drm: would you want it, and how should TTM look?**

Hi Till,

After the Haswell work on my iMac (report and patch sent separately), I
would like to help bring AMD GPUs to illumos-drm, and I have a machine for
it: a Mac Pro 2013 (MacPro6,1) with two AMD FirePro D500
(PCI 1002:679e, Tahiti LE, 3 GB each; GCN 1.0, Southern Islands). Since Linux 6.19 amdgpu is
the default driver for GCN 1.0/1.1, so with your Linux 7.2 base that would
be amdgpu, not radeon.

The machine has two GPUs; the firmware lights only one. My idea was to bring
up the second one headless first, the way i915n started: attach, ATOM VBIOS,
firmware, ring and IB tests, then buffer objects and Mesa radeonsi through
GBM, and display on the first GPU last.

Before I start anything, I would rather fit into your plans than write
something next to them:

1. **Do you want amdgpu in illumos-drm**, built the way i915n is (Linux
   source fetched and patched, on linuxkpi and the C facade)? Or would you
   rather keep it out of tree for now?
2. **TTM.** Your README defers TTM (R5d) to amdgpu. Do you have a design in
   mind: Linux's TTM carried as C on linuxkpi like the other helpers, or a
   Rust implementation in drm-core behind the facade? How should it meet
   the illumos VM: segment driver / devmap for VRAM mappings, page
   attributes for write-combined and uncached pages, and the page pool?
   If you have notes or a branch, I would build on them.
3. **linuxkpi gaps.** Beyond TTM, amdgpu needs things i915 does not: drm_sched,
   more of dma_fence and dma-buf, mmu_notifier, ACPI ATIF/ATCS, PCIe
   resizable BAR, `kernel_fpu_begin()` for the DC display code. Is there a
   list of what linuxkpi already has, or a part you would want me to take?
4. **Firmware.** Your README says firmware goes over `firmload(9F)`. Would the
   `amdgpu/` blobs from linux-firmware be a separate package (like FreeBSD's
   gpu-firmware-kmod), and where should they live?
5. **Console.** On Apple EFI the firmware framebuffer comes from the GOP; is
   there anything planned for handing it over from a non-Intel driver?

What I can do: test on the Mac Pro (crash dumps, DTrace, mdb), port pieces
you point me at, and send patches the way you prefer. I do not have other
AMD hardware yet.

Thanks for illumos-drm; the Haswell desktop on i915n is in daily use here.

Ignacio
