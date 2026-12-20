#!/usr/bin/env python3
"""Extract real nss_refill/nss_poll_sos source for the offline harness; optionally mutate caller sources."""
import re
import sys


def skip_c(src, i):
    n = len(src)
    if src.startswith("//", i):
        j = src.find("\n", i + 2)
        return n if j < 0 else j + 1
    if src.startswith("/*", i):
        j = src.find("*/", i + 2)
        return n if j < 0 else j + 2
    if src[i] in "\"'":
        q = src[i]
        i += 1
        while i < n:
            if src[i] == "\\":
                i += 2
                continue
            if src[i] == q:
                return i + 1
            i += 1
        return n
    return i


def find_function(src, needle):
    starts = [m.start() for m in re.finditer(re.escape(needle), src)]
    starts = [i for i in starts if src[max(0, i - 7):i] == "static " or True]
    if len(starts) != 1:
        raise SystemExit(f"expected one function {needle!r}, got {len(starts)}")
    start = starts[0]
    brace = src.find("{", start)
    if brace < 0:
        raise SystemExit(f"no brace for {needle}")
    depth = 0
    i = brace
    while i < len(src):
        j = skip_c(src, i)
        if j != i:
            i = j
            continue
        c = src[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return start, i + 1
        i += 1
    raise SystemExit(f"unbalanced function {needle}")


def function_text(src, needle):
    a, b = find_function(src, needle)
    return src[a:b]


def call_text(src, func_needle):
    body = function_text(src, func_needle)
    calls = re.findall(r"(?:filled\s*=\s*)?nss_refill\s*\([^;]*?\)\s*;", body, re.S)
    if len(calls) != 1:
        raise SystemExit(f"expected one nss_refill call in {func_needle}, got {len(calls)}")
    return calls[0]


def extract(src, out):
    empty = function_text(src, "static struct sk_buff *nss_alloc_empty_skb(")
    refill = function_text(src, "static int nss_refill(")
    poll_sos = function_text(src, "static int nss_poll_sos(")
    isr = function_text(src, "static irqreturn_t nss_isr(")
    rings_start = function_text(src, "int nss_rings_start(")
    call_n2h = call_text(src, "static int nss_poll_n2h(")
    text = "/* generated from actual nss_ring.c; do not edit */\n"
    text += "#ifdef NSS_SKB_CACHE_2K\n" + empty + "\n#endif\n\n"
    text += refill + "\n\n" + poll_sos + "\n\n"
    text += isr + "\n\n" + rings_start + "\n\n"
    text += "static void harness_call_n2h(struct nss_core *core)\n{\n\t" + call_n2h + "\n}\n"
    with open(out, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(text)


def extract_csum(src, out):
    data_recv = function_text(src, "static bool nss_data_recv(")
    poll_n2h = function_text(src, "static int nss_poll_n2h(")
    text = "/* generated from actual nss_ring.c; do not edit */\n"
    text += data_recv + "\n\n" + poll_n2h + "\n"
    with open(out, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(text)


def mutate_move_guard_after_diag(src, out):
    a, b = find_function(src, "static int nss_refill(")
    body = src[a:b]
    guard = "\tguard(spinlock_bh)(&ring->lock);\n"
    if body.count(guard) != 1:
        raise SystemExit("expected one ring guard in nss_refill")
    body = body.replace(guard, "", 1)
    ret = "\treturn filled;\n"
    if body.count(ret) != 1:
        raise SystemExit("expected one return filled in nss_refill")
    body = body.replace(ret, guard + ret, 1)
    src = src[:a] + body + src[b:]
    with open(out, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(src)


def mutate_swap(src, out):
    spans = []
    for needle in ("static int nss_poll_sos(", "static int nss_poll_n2h("):
        a, b = find_function(src, needle)
        call = call_text(src, needle)
        ca = src.find(call, a, b)
        spans.append((ca, ca + len(call), call))
    repl = []
    for a, b, call in spans:
        if "NSS_REFILL_SRC_SOS" in call:
            new = call.replace("NSS_REFILL_SRC_SOS", "NSS_REFILL_SRC_N2H")
        elif "NSS_REFILL_SRC_N2H" in call:
            new = call.replace("NSS_REFILL_SRC_N2H", "NSS_REFILL_SRC_SOS")
        else:
            raise SystemExit("caller source token missing")
        repl.append((a, b, new))
    for a, b, new in sorted(repl, reverse=True):
        src = src[:a] + new + src[b:]
    with open(out, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(src)


def main():
    if len(sys.argv) != 4 or sys.argv[1] not in ("extract", "mutate-swap",
                                          "mutate-unlock", "extract-csum"):
        raise SystemExit("usage: nss_refill_extract.py extract|mutate-swap|mutate-unlock|extract-csum <in.c> <out>")
    mode, src_path, out_path = sys.argv[1:]
    src = open(src_path, encoding="utf-8").read()
    if mode == "extract":
        extract(src, out_path)
    elif mode == "extract-csum":
        extract_csum(src, out_path)
    elif mode == "mutate-unlock":
        mutate_move_guard_after_diag(src, out_path)
    else:
        mutate_swap(src, out_path)


if __name__ == "__main__":
    main()
