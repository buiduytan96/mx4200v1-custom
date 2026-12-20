#!/usr/bin/env python3
"""Extract real firmware-log shadow functions from nss_ring.c for offline tests."""
import re
import sys


def skip_c(s, i):
    n = len(s)
    if s.startswith("//", i):
        j = s.find("\n", i + 2)
        return n if j < 0 else j + 1
    if s.startswith("/*", i):
        j = s.find("*/", i + 2)
        return n if j < 0 else j + 2
    if s[i] in "\"'":
        q = s[i]
        i += 1
        while i < n:
            if s[i] == "\\":
                i += 2
                continue
            if s[i] == q:
                return i + 1
            i += 1
        return n
    return i


def function(s, needle):
    m = list(re.finditer(re.escape(needle), s))
    if len(m) != 1:
        raise SystemExit(f"expected one {needle!r}, got {len(m)}")
    start = m[0].start()
    brace = s.find("{", start)
    depth = 0
    i = brace
    while i < len(s):
        j = skip_c(s, i)
        if j != i:
            i = j
            continue
        if s[i] == "{":
            depth += 1
        elif s[i] == "}":
            depth -= 1
            if depth == 0:
                return s[start:i + 1]
        i += 1
    raise SystemExit(f"unbalanced {needle}")


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: nss_log_shadow_extract.py <nss_ring.c> <out.h>")
    src = open(sys.argv[1], encoding="utf-8").read()
    needles = [
        "static void nss_log_shadow_take(",
        "static bool nss_log_shadow_take(",
        "static enum hrtimer_restart nss_log_shadow_tick(",
        "static void nss_log_shadow_free(",
        "int nss_log_shadow_init(",
        "void nss_log_shadow_start(",
        "void nss_log_shadow_stop(",
        "static void nss_log_walk(",
        "int nss_log_show_ring(",
        "void nss_log_dump(",
    ]
    parts = [function(src, n) for n in needles if n in src]
    with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as fh:
        fh.write("/* generated from real nss_ring.c; do not edit */\n")
        fh.write("\n\n".join(parts) + "\n")


if __name__ == "__main__":
    main()
