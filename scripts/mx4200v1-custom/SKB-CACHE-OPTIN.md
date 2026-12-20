# Optional NSS 2 KiB skb-head cache (experimental)

The kernel helper is compiled only in an explicit opt-in build:

    MX4200V1_SKB_CACHE=1 bash scripts/mx4200v1-custom/build.sh

The default build does not define `NSS_SKB_CACHE_2K`; the kernel
helper/cache and the NSS cache path compile out. The opt-in build adds
`-DNSS_SKB_CACHE_2K=1` through `CONFIG_KERNEL_CFLAGS`, enabled only
for the single mx4200v1 profile. The kernel patch under
`target/linux/qualcommax/patches-7.3/` is guarded by that macro; other
builds compile it out. The module param `skb_cache_2k` defaults to 0.

To test the cache on that opt-in image without reflashing, set the existing
NSS UCI parameter list before the NSS core starts (it is written to
`/sys/module/nss_wifi_drv/parameters/skb_cache_2k` before `boot`):

    uci add_list nss-wifi.general.param='skb_cache_2k=1'
    uci commit nss-wifi
    reboot

`skb_cache_2k` is latched at `nss_rings_start()`; default is off. No router,
flash, or hardware test is performed by these offline checks.
