#!/usr/bin/env bun
// Read-only guard for the official OpenWrt 25.12.6 MX4200v1 sysupgrade rollback image.
// Accepts only the exact official filename, byte size and SHA-256, then reuses
// check-sysupgrade.ts for the full offline image-structure precheck.
import { createHash } from "node:crypto";
import { readFileSync, statSync } from "node:fs";
import { basename, resolve } from "node:path";

const TOOL = "mx4200v1-official-rollback-guard";
const TOOL_VERSION = "1.0.0";
const EXPECTED_FILE_NAME = "openwrt-25.12.6-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin";
const EXPECTED_SIZE_BYTES = 13517074;
const EXPECTED_SHA256 = "75d82a48df6cb9472aab5597834dd6c3f87643fe1932ef0eaa6d88fc59115678";
const CHECKER_PATH = resolve(import.meta.dir, "check-sysupgrade.ts");
const USAGE = "Usage: bun check-official-rollback.ts <image.bin> [--json]";

type Check = {
  id: string;
  ok: boolean;
  skipped?: boolean;
  detail: string;
  data?: Record<string, unknown>;
};

type Report = {
  tool: string;
  version: string;
  mode: "offline-read-only";
  guard_result: "PASS" | "FAIL";
  flash_eligible: false;
  flash_note: string;
  image_path: string;
  expected_file_name: string;
  expected_size_bytes: number;
  expected_sha256: string;
  actual_file_name: string;
  actual_size_bytes: number | null;
  actual_sha256: string | null;
  checks: Check[];
};

function parseArgs(argv: string[]): { imagePath: string; json: boolean } | null {
  let imagePath = "";
  let json = false;
  for (const arg of argv) {
    if (arg === "--json") {
      json = true;
    } else if (arg === "-h" || arg === "--help" || arg.startsWith("-")) {
      return null;
    } else if (!imagePath) {
      imagePath = arg;
    } else {
      return null;
    }
  }
  if (!imagePath) return null;
  return { imagePath, json };
}

function formatHuman(report: Report): string {
  const lines: string[] = [];
  lines.push(`MX4200v1 official rollback image guard (read-only): ${report.guard_result}`);
  lines.push(`image: ${report.image_path}`);
  lines.push(`expected_file_name: ${report.expected_file_name}`);
  lines.push(`actual_file_name: ${report.actual_file_name}`);
  lines.push(`expected_size_bytes: ${report.expected_size_bytes}`);
  lines.push(`actual_size_bytes: ${report.actual_size_bytes ?? "unavailable"}`);
  lines.push(`expected_sha256: ${report.expected_sha256}`);
  lines.push(`actual_sha256: ${report.actual_sha256 ?? "unavailable"}`);
  for (const check of report.checks) {
    lines.push(`${check.ok && !check.skipped ? "OK" : "FAIL"} [${check.id}] ${check.detail}`);
  }
  lines.push(`OFFICIAL_ROLLBACK_GUARD: ${report.guard_result}`);
  lines.push(`FLASH_ELIGIBLE: NO - ${report.flash_note}`);
  return lines.join("\n");
}

function runGuard(imageArg: string): Report {
  const imagePath = resolve(process.cwd(), imageArg);
  const actualFileName = basename(imagePath);
  const checks: Check[] = [];
  let image: Buffer | null = null;
  let readError = "";
  try {
    const st = statSync(imagePath);
    if (!st.isFile()) throw new Error("path is not a regular file");
    image = readFileSync(imagePath);
  } catch (err) {
    readError = (err as Error).message;
  }

  const actualSize = image ? image.length : null;
  const actualSha = image ? createHash("sha256").update(image).digest("hex") : null;

  checks.push({
    id: "file_readable",
    ok: image !== null,
    detail: image !== null ? `readable regular file (${image.length} bytes)` : `cannot read image: ${readError}`,
  });
  checks.push({
    id: "file_name",
    ok: actualFileName === EXPECTED_FILE_NAME,
    detail: actualFileName === EXPECTED_FILE_NAME
      ? `exact official filename ${EXPECTED_FILE_NAME}`
      : `filename ${actualFileName} != ${EXPECTED_FILE_NAME}`,
    data: { expected: EXPECTED_FILE_NAME, actual: actualFileName },
  });

  if (!image || actualSha === null) {
    checks.push({ id: "file_size", ok: false, skipped: true, detail: "not run: image unreadable" });
    checks.push({ id: "sha256", ok: false, skipped: true, detail: "not run: image unreadable" });
    checks.push({ id: "sysupgrade_checker", ok: false, skipped: true, detail: "not run: image unreadable" });
  } else {
    const sizeOk = image.length === EXPECTED_SIZE_BYTES;
    checks.push({
      id: "file_size",
      ok: sizeOk,
      detail: sizeOk
        ? `${image.length} bytes == ${EXPECTED_SIZE_BYTES}`
        : `${image.length} bytes != ${EXPECTED_SIZE_BYTES}`,
      data: { expected: EXPECTED_SIZE_BYTES, actual: image.length },
    });

    const shaOk = actualSha === EXPECTED_SHA256;
    checks.push({
      id: "sha256",
      ok: shaOk,
      detail: shaOk
        ? `SHA-256 ${actualSha} matches official`
        : `SHA-256 ${actualSha} != ${EXPECTED_SHA256}`,
      data: { expected: EXPECTED_SHA256, actual: actualSha },
    });

    const preconditionsOk = actualFileName === EXPECTED_FILE_NAME && sizeOk && shaOk;
    if (!preconditionsOk) {
      checks.push({
        id: "sysupgrade_checker",
        ok: false,
        skipped: true,
        detail: "not run: filename/size/SHA-256 precondition failed",
      });
    } else {
      const proc = Bun.spawnSync(
        [process.execPath, CHECKER_PATH, imagePath, "--sha256", EXPECTED_SHA256, "--json"],
        { stdout: "pipe", stderr: "pipe" },
      );
      const stdout = new TextDecoder().decode(proc.stdout);
      const stderr = new TextDecoder().decode(proc.stderr).trim();
      const exitCode = proc.exitCode ?? -1;
      let parsed: Record<string, any> | null = null;
      try {
        parsed = JSON.parse(stdout) as Record<string, any>;
      } catch {
        parsed = null;
      }
      const checkerChecks = Array.isArray(parsed?.checks) ? parsed.checks : [];
      const failedIds = checkerChecks.filter((c: any) => !c?.ok).map((c: any) => String(c?.id));
      const checkerOk =
        exitCode === 0 &&
        parsed?.tool === "mx4200v1-offline-sysupgrade-check" &&
        parsed?.offline_precheck === "PASS" &&
        parsed?.flash_eligible === false &&
        parsed?.expected_sha256 === EXPECTED_SHA256 &&
        parsed?.actual_sha256 === EXPECTED_SHA256 &&
        parsed?.image_bytes === EXPECTED_SIZE_BYTES &&
        checkerChecks.length > 0 &&
        checkerChecks.every((c: any) => c?.ok === true);
      const detail = checkerOk
        ? `check-sysupgrade.ts exit=0, offline_precheck=PASS, ${checkerChecks.length} checks ok, flash_eligible=false`
        : `check-sysupgrade.ts failed: exit=${exitCode}, offline_precheck=${String(parsed?.offline_precheck ?? "invalid-json")}, failed_checks=[${failedIds.join(",")}]${stderr ? `, stderr=${stderr}` : ""}`;
      checks.push({
        id: "sysupgrade_checker",
        ok: checkerOk,
        detail,
        data: {
          exit_code: exitCode,
          offline_precheck: parsed?.offline_precheck ?? null,
          checker_checks: checkerChecks.length,
          failed_check_ids: failedIds,
          flash_eligible: parsed?.flash_eligible ?? null,
        },
      });
    }
  }

  const ok = checks.length === 5 && checks.every((c) => c.ok && !c.skipped);
  return {
    tool: TOOL,
    version: TOOL_VERSION,
    mode: "offline-read-only",
    guard_result: ok ? "PASS" : "FAIL",
    flash_eligible: false,
    flash_note: "Offline rollback-image guard only; this is NOT flash authorization or proof of router readiness. Device state, backup, recovery path and explicit approval are still required.",
    image_path: imagePath,
    expected_file_name: EXPECTED_FILE_NAME,
    expected_size_bytes: EXPECTED_SIZE_BYTES,
    expected_sha256: EXPECTED_SHA256,
    actual_file_name: actualFileName,
    actual_size_bytes: actualSize,
    actual_sha256: actualSha,
    checks,
  };
}

function main(): void {
  const parsed = parseArgs(process.argv.slice(2));
  if (!parsed) {
    console.error(USAGE);
    process.exit(2);
  }
  const report = runGuard(parsed.imagePath);
  console.log(parsed.json ? JSON.stringify(report, null, 2) : formatHuman(report));
  process.exit(report.guard_result === "PASS" ? 0 : 1);
}

main();
