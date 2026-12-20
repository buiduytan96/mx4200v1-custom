#!/usr/bin/env bun
// Offline guard tests. Read-only against references; negative fixtures are
// created only under the approved temp directory and removed afterward.
import { createHash } from "node:crypto";
import { copyFileSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const HERE = import.meta.dir;
const GUARD = join(HERE, "check-official-rollback.ts");
const OFFICIAL_NAME = "openwrt-25.12.6-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin";
const OFFICIAL_SHA = "75d82a48df6cb9472aab5597834dd6c3f87643fe1932ef0eaa6d88fc59115678";
const OFFICIAL_BYTES = 13517074;
const USAGE = "Usage: bun test-check-official-rollback.ts --official <official-sysupgrade.bin> --factory <official-factory.bin>";

function sha256Hex(data: Buffer): string {
  return createHash("sha256").update(data).digest("hex");
}

type TestArgs = { official: string; factory: string };

function parseArgs(argv: string[]): TestArgs | null {
  let official = "";
  let factory = "";
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg === "--official") official = argv[++i] ?? "";
    else if (arg === "--factory") factory = argv[++i] ?? "";
    else return null;
  }
  if (!official || !factory) return null;
  return { official, factory };
}

const ARGS = parseArgs(process.argv.slice(2));
if (!ARGS) {
  console.error(USAGE);
  process.exit(2);
}
const OFFICIAL = ARGS.official;
const FACTORY = ARGS.factory;

type GuardCheck = { id: string; ok: boolean; skipped?: boolean; detail: string; data?: Record<string, unknown> };
type GuardReport = {
  tool: string;
  version: string;
  mode: string;
  guard_result: "PASS" | "FAIL";
  flash_eligible: boolean;
  image_path: string;
  expected_file_name: string;
  expected_size_bytes: number;
  expected_sha256: string;
  actual_file_name: string;
  actual_size_bytes: number | null;
  actual_sha256: string | null;
  checks: GuardCheck[];
  [key: string]: unknown;
};

function runGuard(args: string[], cwd = HERE): { code: number; stdout: string; stderr: string; report: GuardReport | null } {
  const proc = Bun.spawnSync([process.execPath, GUARD, ...args], { cwd, stdout: "pipe", stderr: "pipe" });
  const stdout = new TextDecoder().decode(proc.stdout);
  const stderr = new TextDecoder().decode(proc.stderr);
  let report: GuardReport | null = null;
  try {
    report = JSON.parse(stdout) as GuardReport;
  } catch {
    report = null;
  }
  return { code: proc.exitCode ?? -1, stdout, stderr, report };
}
function checkOf(report: GuardReport | null, id: string): GuardCheck | undefined {
  return report?.checks.find((c) => c.id === id);
}

let passed = 0;
let failed = 0;
const lines: string[] = [];
function check(name: string, condition: boolean, detail = ""): void {
  if (condition) {
    passed++;
    lines.push(`PASS ${name}${detail ? ": " + detail : ""}`);
  } else {
    failed++;
    lines.push(`FAIL ${name}${detail ? ": " + detail : ""}`);
  }
}

let officialStatBefore: ReturnType<typeof statSync>;
let factoryStatBefore: ReturnType<typeof statSync>;
let officialBytes: Buffer;
let factoryBuf: Buffer;
try {
  officialStatBefore = statSync(OFFICIAL);
  factoryStatBefore = statSync(FACTORY);
  if (!officialStatBefore.isFile() || !factoryStatBefore.isFile()) throw new Error("image path is not a regular file");
  officialBytes = readFileSync(OFFICIAL);
  factoryBuf = readFileSync(FACTORY);
} catch (err) {
  console.error(`cannot read test images: ${(err as Error).message}`);
  process.exit(2);
}
const factorySha = sha256Hex(factoryBuf);
const factoryBytes = factoryBuf.length;
const tmp = mkdtempSync(join(tmpdir(), "mx4200v1-rollback-guard-test-"));

try {
  // Positive: real official sysupgrade passed explicitly.
  const real = runGuard([OFFICIAL, "--json"]);
  check(
    "real official sysupgrade PASS",
    real.code === 0 &&
      real.report?.tool === "mx4200v1-official-rollback-guard" &&
      real.report?.guard_result === "PASS" &&
      real.report?.flash_eligible === false &&
      real.report?.actual_file_name === OFFICIAL_NAME &&
      real.report?.actual_size_bytes === OFFICIAL_BYTES &&
      real.report?.actual_sha256 === OFFICIAL_SHA &&
      real.report?.checks.every((c) => c.ok && !c.skipped) &&
      checkOf(real.report, "sysupgrade_checker")?.ok === true,
    `exit=${real.code}, result=${real.report?.guard_result}, checker=${checkOf(real.report, "sysupgrade_checker")?.detail ?? "missing"}`,
  );

  const noArg = runGuard(["--json"], tmp);
  check(
    "missing image argument rejected with exit 2",
    noArg.code === 2 && noArg.report === null && /Usage:/.test(noArg.stderr),
    `exit=${noArg.code}, stderr=${noArg.stderr.trim()}`,
  );

  // Missing file must fail closed, not throw or pass.
  const missing = join(tmp, OFFICIAL_NAME);
  const missingRes = runGuard([missing, "--json"]);
  check(
    "missing file rejected",
    missingRes.code === 1 &&
      missingRes.report?.guard_result === "FAIL" &&
      missingRes.report?.flash_eligible === false &&
      checkOf(missingRes.report, "file_readable")?.ok === false &&
      checkOf(missingRes.report, "sysupgrade_checker")?.ok === false &&
      checkOf(missingRes.report, "sysupgrade_checker")?.skipped === true,
    `exit=${missingRes.code}, readable=${checkOf(missingRes.report, "file_readable")?.detail ?? "missing"}`,
  );

  // Factory named factory.bin must be rejected by exact file name.
  const factory = runGuard([FACTORY, "--json"]);
  check(
    "factory file rejected by name",
    factory.code === 1 &&
      factory.report?.guard_result === "FAIL" &&
      checkOf(factory.report, "file_name")?.ok === false &&
      factory.report?.actual_sha256 === factorySha &&
      factory.report?.actual_size_bytes === factoryBytes &&
      checkOf(factory.report, "sysupgrade_checker")?.skipped === true,
    `exit=${factory.code}, name=${checkOf(factory.report, "file_name")?.detail ?? "missing"}`,
  );

  // Factory bytes renamed to the exact sysupgrade filename must still fail by hash/size.
  const renamedFactory = join(tmp, OFFICIAL_NAME);
  copyFileSync(FACTORY, renamedFactory);
  const renamedRes = runGuard([renamedFactory, "--json"]);
  check(
    "renamed factory rejected by size/hash",
    renamedRes.code === 1 &&
      renamedRes.report?.guard_result === "FAIL" &&
      checkOf(renamedRes.report, "file_name")?.ok === true &&
      checkOf(renamedRes.report, "file_size")?.ok === false &&
      checkOf(renamedRes.report, "sha256")?.ok === false &&
      renamedRes.report?.actual_sha256 === factorySha &&
      renamedRes.report?.actual_size_bytes === factoryBytes &&
      checkOf(renamedRes.report, "sysupgrade_checker")?.skipped === true,
    `exit=${renamedRes.code}, sha=${renamedRes.report?.actual_sha256}`,
  );

  // Same official filename and size, one byte changed: reject solely on SHA-256.
  const wrongNamed = join(tmp, OFFICIAL_NAME);
  rmSync(wrongNamed, { force: true });
  const seed = Buffer.from(officialBytes);
  seed[seed.length - 1] = (seed[seed.length - 1] ^ 0xff) & 0xff;
  writeFileSync(wrongNamed, seed);
  const wrongRes = runGuard([wrongNamed, "--json"]);
  check(
    "mutated same-size file rejected by SHA-256",
    wrongRes.code === 1 &&
      wrongRes.report?.guard_result === "FAIL" &&
      checkOf(wrongRes.report, "file_name")?.ok === true &&
      checkOf(wrongRes.report, "file_size")?.ok === true &&
      checkOf(wrongRes.report, "sha256")?.ok === false &&
      wrongRes.report?.actual_sha256 !== OFFICIAL_SHA &&
      wrongRes.report?.actual_sha256 !== factorySha &&
      checkOf(wrongRes.report, "sysupgrade_checker")?.skipped === true,
    `exit=${wrongRes.code}, size=${wrongRes.report?.actual_size_bytes}, sha=${wrongRes.report?.actual_sha256}`,
  );

  // Human output must clearly fail closed and not authorize flashing.
  const human = runGuard([FACTORY]);
  check(
    "human failure output marks FAIL and FLASH_ELIGIBLE NO",
    human.code === 1 && /OFFICIAL_ROLLBACK_GUARD: FAIL/.test(human.stdout) && /FLASH_ELIGIBLE: NO/.test(human.stdout),
    `exit=${human.code}`,
  );

  const officialStatAfter = statSync(OFFICIAL);
  const factoryStatAfter = statSync(FACTORY);
  check(
    "reference images unchanged",
    officialStatAfter.size === officialStatBefore.size &&
      officialStatAfter.mtimeMs === officialStatBefore.mtimeMs &&
      factoryStatAfter.size === factoryStatBefore.size &&
      factoryStatAfter.mtimeMs === factoryStatBefore.mtimeMs,
    "size and mtime unchanged",
  );
} finally {
  rmSync(tmp, { recursive: true, force: true });
}

lines.push(`SUMMARY: ${passed} passed, ${failed} failed`);
console.log(lines.join("\n"));
process.exit(failed === 0 ? 0 : 1);
