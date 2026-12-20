# Experimental optional NSS 2 KiB skb-head cache

**EXPERIMENTAL, OPT-IN, MANUAL ONLY. No hardware evidence.**

This package is **not part of firmware build
`3bcc0b99ee886357a2113b84087252fe78285b1c`** and is not applied by its build
or included in its rootfs. It has not been verified on any device or router.
The files here are inert text artifacts only.

This directory is an optional patchset staged outside the firmware tree.
Do not add the patches under `target/linux/*/patches`, do not enable them in
an image, and do not run an automatic apply/build/deploy script. Apply only by
hand to scratch copies when deliberately experimenting.

## Baseline and files

- OpenWrt repository at commit `86b460f2c88e06baafbe06625559328d02885035`.
- Linux 7.3.9 kernel source after the OpenWrt patches for this target
  (arm64, 4 KiB pages, `ARCH_DMA_MINALIGN=128`, `MAX_SKB_FRAGS=17`,
  `HARDENED_USERCOPY_DEFAULT_ON=y`, SLUB with KASAN/KFENCE/SLUB_DEBUG off).
- `0001-linux-7.3.9-skbuff-dma-2k-head-cache.patch`
  - `include/linux/skbuff.h`
  - `net/core/skbuff.c`
- `0002-nss-wifi-86b460-empty-skb-head-cache.patch`
  - `package/kernel/nss-wifi-drv/src/nss_ring.c`
  - `scripts/mx4200v1-custom/tests/nss_refill_extract.py`
  - `scripts/mx4200v1-custom/tests/nss_refill_harness.c`

Apply both patches together, in order, from the two different roots. Neither
patch belongs under `target/linux/*/patches`.

```sh
# 1) Kernel source root: Linux 7.3.9 with the OpenWrt kernel patches applied.
cd <kernel-source-root>
patch -p1 --dry-run < "<pkg>/0001-linux-7.3.9-skbuff-dma-2k-head-cache.patch"
patch -p1 <         "<pkg>/0001-linux-7.3.9-skbuff-dma-2k-head-cache.patch"

# 2) OpenWrt repository root, clean at 86b460f2c88e06baafbe06625559328d02885035.
cd <openwrt-root>
git apply --check "<pkg>/0002-nss-wifi-86b460-empty-skb-head-cache.patch"
git apply         "<pkg>/0002-nss-wifi-86b460-empty-skb-head-cache.patch"
```

(`<pkg>` is this directory; the paths above are relative to each root.)

## What changed

- NSS empty buffers keep the exact 2048-byte contract
  (`NSS_EMPTY_BUFFER_SIZE 1984 + NET_SKB_PAD 64`), pool size, ring layout,
  MTU and DMA map/unmap lengths.
- The kernel adds a kernel-owned SLUB cache `skbuff_dma_2k`:
  - object/stride 2432 bytes, `ARCH_DMA_MINALIGN` (128) alignment,
    `SLAB_NO_MERGE`, usercopy window `[0, 2112)`; `skb_shared_info`
    starts at offset 2112 and is not copied to/from userspace;
  - geometry is compile-time checked (`SKB_DMA_2K_HEAD_SIZE == 2432`,
    `SKB_DMA_2K_HEADROOM == 2112`, `SKB_DMA_2K_HEADROOM >= 2048`);
  - exported `alloc_skb_dma_2k(void)` allocates with `GFP_ATOMIC |
    __GFP_NOMEMALLOC | __GFP_NOWARN`, verifies `ksize(data) == 2432`,
    allocates the skb shell with the existing NAPI cache/GFP_ATOMIC path and
    finalizes directly with `__finalize_skb_around()`. It does **not** call
    `slab_build_skb()` or `krealloc()`;
  - any failure (cache absent, allocation failure, size mismatch) returns
    `NULL`; the cache is created once in `skb_init()` and never destroyed,
    so skbs queued in the stack may outlive module unload.
- NSS uses `alloc_skb_dma_2k()` and, on any failure, falls back to the old
  `alloc_skb(NSS_EMPTY_BUFFER_ALLOC, GFP_ATOMIC)` (kmalloc-4k).
  `#if NSS_EMPTY_BUFFER_SIZE != 1984 || L1_CACHE_BYTES != 64` stops the
  build on a changed geometry; `if (NSS_EMPTY_BUFFER_ALLOC != 2048)` in the
  helper falls back safely if the allocation expression changes.
- NSS test extraction includes the real `nss_alloc_empty_skb()`; the
  harness mock models dedicated-cache failure and verifies both fallback
  success and total-failure stop.
- No global kmalloc change, page_frag, MTU change or ordinary skb hot-path
  branch is added.

## Offline checks (no router, no image)

Run these on scratch copies only; none deploys anything.

```sh
# From the patched OpenWrt repository root:
bash scripts/mx4200v1-custom/tests/nss-diag-mock.sh
bash scripts/mx4200v1-custom/verify-mocks.sh

# Optional scratch kernel object compile (kernel source root, patched):
# use the OpenWrt cross compiler prefix or a matching aarch64 compiler
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- net/core/skbuff.o
```

Expected: `NSS-DIAG MOCK OK` and `verify-mocks.sh` exit 0; kernel object
compile exit 0. Keep the patched tree outside the firmware repository.

## Limits / required before any real use

- **No hardware/runtime evidence.** No router boot, load, GRO/TCP forwarding,
  usercopy, clone, pressure or unload test has been run with these patches.
  Treat them as experimental and do not put them in an image.
- Both patches are coupled: kernel must be rebuilt with patch 0001 and the NSS
  module with patch 0002 from the same source tree. Applying only one side
  gives an unresolved symbol at load/build time.
- Compile-time geometry is deliberately fixed to the checked arm64 7.3.9
  layout (2432/2112 bytes). Other architectures, `MAX_SKB_FRAGS`, cache-line
  or page configurations fail the static checks rather than silently
  changing the cache.
- The theoretical pool saving is about 24.6 MiB only when the full 16384
  pool is populated (order-3/13-object slabs); cache/sheaf metadata and
  per-CPU slack are not measured. If the cache is absent or exhausted the
  old kmalloc-4k path runs, losing the saving.
- NSS refill still pays `ksize()` and direct finalize overhead; ordinary skb
  allocation/free code is untouched, but runtime CPU/latency/memory effects
  have not been benchmarked.
- Cache lifetime is kernel-owned; there is no unload teardown of the cache.
  Runtime verification must include queued skbs after module unload/reload,
  plus the free paths (clone, GRO, `pskb_expand_head`, realloc, reserve,
  NAPI/deferred free, allocation-pressure fallback) and `readelf/nm`/sysfs
  checking for `skbuff_dma_2k` (if exposed).
- `HARDENED_USERCOPY` must remain enabled: the cache's usersize is 2112 and
  shinfo is outside the usercopy window. Do not change cache flags, cache
  size, usercopy window or `__finalize_skb_around()` calling size without
  repeating all source and runtime checks.
- If any check cannot be reproduced or fails, do not apply the patches; keep
  the existing kmalloc-4k allocation path.
