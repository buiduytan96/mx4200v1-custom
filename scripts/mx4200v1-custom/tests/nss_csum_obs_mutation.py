#!/usr/bin/env python3
"""Move the observer batch flush after napi_complete()/enable_irq() to prove the harness catches it."""
import sys


FLUSH = "\tif (csum_qid >= 0 && done) {\n\t\tnss_csum_obs_flush(&core->csum_obs, csum_qid, &csum_obs);\n\t\tnss_csum_diag_flush(&core->csum_diag, csum_qid, &csum_diag);\n\t}\n\n"

REARM = "\tif (done < budget) {\n\t\tnapi_complete(napi);\n\t\tenable_irq(ctx->irq);\n\t}\n"


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: nss_csum_obs_mutation.py <in.c> <out.c>")
    src = open(sys.argv[1], encoding="utf-8").read()
    if src.count(FLUSH) != 1:
        raise SystemExit(f"expected one flush block, got {src.count(FLUSH)}")
    if src.count(REARM) != 1:
        raise SystemExit(f"expected one rearm block, got {src.count(REARM)}")
    out = src.replace(FLUSH, "", 1)
    out = out.replace(REARM, REARM + "\n" + FLUSH.rstrip("\n") + "\n", 1)
    with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as fh:
        fh.write(out)


if __name__ == "__main__":
    main()
