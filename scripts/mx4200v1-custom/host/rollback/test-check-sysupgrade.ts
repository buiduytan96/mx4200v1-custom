#!/usr/bin/env bun
// Offline tests for check-sysupgrade.ts. Reads reference images only; all
// mutated fixtures are created in a temporary directory and removed.
import { createHash } from "node:crypto";
import { mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { crc32 } from "node:zlib";

const HERE = import.meta.dir;
const CHECKER = join(HERE, "check-sysupgrade.ts");
const USAGE = "Usage: bun test-check-sysupgrade.ts --candidate <sysupgrade.bin> --candidate-sha256 <64-hex> --official <sysupgrade.bin> --official-sha256 <64-hex>";

type TestArgs = { candidate: string; candidateSha: string; official: string; officialSha: string };

function parseArgs(argv: string[]): TestArgs | null {
  let candidate = "";
  let candidateSha = "";
  let official = "";
  let officialSha = "";
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg === "--candidate") candidate = argv[++i] ?? "";
    else if (arg === "--candidate-sha256") candidateSha = argv[++i] ?? "";
    else if (arg === "--official") official = argv[++i] ?? "";
    else if (arg === "--official-sha256") officialSha = argv[++i] ?? "";
    else return null;
  }
  if (!candidate || !official || !/^[0-9a-fA-F]{64}$/.test(candidateSha) || !/^[0-9a-fA-F]{64}$/.test(officialSha)) return null;
  return { candidate, candidateSha: candidateSha.toLowerCase(), official, officialSha: officialSha.toLowerCase() };
}

const ARGS = parseArgs(process.argv.slice(2));
if (!ARGS) {
  console.error(USAGE);
  process.exit(2);
}
const CANDIDATE = ARGS.candidate;
const CANDIDATE_SHA = ARGS.candidateSha;
const OFFICIAL = ARGS.official;
const OFFICIAL_SHA = ARGS.officialSha;
const KERNEL_LIMIT = 6 * 1024 * 1024;
const DEVICE_BOARD = "linksys_mx4200v1";
const TAR_PREFIX = "sysupgrade-" + DEVICE_BOARD;
const TAR_CONTROL = TAR_PREFIX + "/CONTROL";
const TAR_KERNEL = TAR_PREFIX + "/kernel";
const TAR_ROOT = TAR_PREFIX + "/root";

function sha256(data: Buffer): string {
  return createHash("sha256").update(data).digest("hex");
}
function jamcrc(data: Buffer): number {
  return ((crc32(data) ^ 0xffffffff) >>> 0);
}
function allZero(data: Buffer): boolean {
  for (const b of data) if (b !== 0) return false;
  return true;
}
function cstr(buf: Buffer, len: number): string {
  const sub = buf.subarray(0, len);
  const nul = sub.indexOf(0);
  return sub.subarray(0, nul === -1 ? len : nul).toString("latin1");
}
function parseTarLayout(image: Buffer) {
  const footerOffset = image.length - 16;
  const metaSize = image.readUInt32BE(footerOffset + 12);
  const metaStart = image.length - metaSize;
  const entries: Record<string, { headerOffset: number; dataStart: number; dataEnd: number; size: number; type: string }> = {};
  let off = 0;
  while (off + 512 <= image.length) {
    const header = image.subarray(off, off + 512);
    if (allZero(header)) break;
    const name = cstr(header, 100);
    const size = parseInt(cstr(header.subarray(124, 136), 12).trim() || "0", 8);
    const type = String.fromCharCode(header[156] || 0x30);
    entries[name] = { headerOffset: off, dataStart: off + 512, dataEnd: off + 512 + size, size, type };
    off = off + 512 + Math.ceil(size / 512) * 512;
  }
  return { footerOffset, metaStart, entries };
}
function refreshFooter(image: Buffer): void {
  const footerOffset = image.length - 16;
  image.writeUInt32BE(jamcrc(image.subarray(0, footerOffset)), footerOffset + 4);
}
function makeTarHeader(name: string, size: number, type: "0" | "5"): Buffer {
  const h = Buffer.alloc(512);
  h.write(name, 0, 100, "latin1");
  h.write(type === "5" ? "0000755" : "0000644", 100, 7, "latin1");
  h.write("0000000", 108, 7, "latin1");
  h.write("0000000", 116, 7, "latin1");
  h.write(size.toString(8).padStart(11, "0"), 124, 11, "latin1");
  h.write("00000000000", 136, 11, "latin1");
  h.fill(0x20, 148, 156);
  h.write(type, 156, 1, "latin1");
  h.write("ustar", 257, 5, "latin1");
  h.write("00", 263, 2, "latin1");
  let sum = 0;
  for (let i = 0; i < 512; i++) sum += h[i];
  h.write(sum.toString(8).padStart(6, "0"), 148, 6, "latin1");
  h[154] = 0;
  h[155] = 0x20;
  return h;
}
function buildTar(entries: { name: string; type: "0" | "5"; data: Buffer }[]): Buffer {
  const parts: Buffer[] = [];
  let total = 0;
  for (const entry of entries) {
    const header = makeTarHeader(entry.name, entry.data.length, entry.type);
    parts.push(header);
    total += 512;
    if (entry.data.length > 0) {
      parts.push(entry.data);
      total += entry.data.length;
      const pad = (512 - (entry.data.length % 512)) % 512;
      if (pad > 0) {
        parts.push(Buffer.alloc(pad));
        total += pad;
      }
    }
  }
  parts.push(Buffer.alloc(1024));
  total += 1024;
  const recordPad = (10240 - (total % 10240)) % 10240;
  if (recordPad > 0) parts.push(Buffer.alloc(recordPad));
  return Buffer.concat(parts);
}

type CheckResult = { id: string; ok: boolean; detail: string; data?: Record<string, any> };
type Report = {
  offline_precheck: string;
  flash_eligible: boolean;
  checks: CheckResult[];
  [key: string]: any;
};

function runChecker(imagePath: string, expectedSha: string): { code: number; stdout: string; stderr: string; report: Report | null } {
  const proc = Bun.spawnSync([process.execPath, CHECKER, imagePath, "--sha256", expectedSha, "--json"], {
    stdout: "pipe",
    stderr: "pipe",
  });
  const stdout = new TextDecoder().decode(proc.stdout);
  const stderr = new TextDecoder().decode(proc.stderr);
  let report: Report | null = null;
  try {
    report = JSON.parse(stdout) as Report;
  } catch {
    report = null;
  }
  return { code: proc.exitCode ?? -1, stdout, stderr, report };
}
function getCheck(report: Report | null, id: string): CheckResult | undefined {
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

let originalCandidate: Buffer;
let originalOfficial: Buffer;
let candidateStatBefore: ReturnType<typeof statSync>;
let officialStatBefore: ReturnType<typeof statSync>;
try {
  candidateStatBefore = statSync(CANDIDATE);
  officialStatBefore = statSync(OFFICIAL);
  if (!candidateStatBefore.isFile() || !officialStatBefore.isFile()) throw new Error("image path is not a regular file");
  originalCandidate = readFileSync(CANDIDATE);
  originalOfficial = readFileSync(OFFICIAL);
} catch (err) {
  console.error(`cannot read test images: ${(err as Error).message}`);
  process.exit(2);
}

const tmp = mkdtempSync(join(tmpdir(), "mx4200v1-check-test-"));
let fixtureId = 0;
function writeFixture(name: string, data: Buffer): string {
  fixtureId++;
  const file = join(tmp, `${String(fixtureId).padStart(2, "0")}-${name}`);
  writeFileSync(file, data);
  return file;
}

let candidateReport: Report | null = null;

try {
  // 1. Positive reference images.
  const candRes = runChecker(CANDIDATE, CANDIDATE_SHA);
  candidateReport = candRes.report;
  check(
    "reference candidate PASS",
    candRes.code === 0 && candRes.report?.offline_precheck === "PASS" && candRes.report?.checks.every((c) => c.ok) && candRes.report?.flash_eligible === false,
    `exit=${candRes.code}, checks=${candRes.report?.checks.length}, kernel=${getCheck(candRes.report, "fit_limit")?.detail}`,
  );
  const offRes = runChecker(OFFICIAL, OFFICIAL_SHA);
  check(
    "reference official PASS",
    offRes.code === 0 && offRes.report?.offline_precheck === "PASS" && offRes.report?.checks.every((c) => c.ok) && offRes.report?.flash_eligible === false,
    `exit=${offRes.code}, checks=${offRes.report?.checks.length}, kernel=${getCheck(offRes.report, "fit_limit")?.detail}`,
  );
  const expectedIds = ["sha256", "fwtool", "metadata", "tar_layout", "tar_control", "fit_limit", "fit_structure", "fit_hash", "squashfs_root"];
  check(
    "all required check ids present on both references",
    [candRes.report, offRes.report].every((r) => expectedIds.every((id) => Boolean(getCheck(r, id)))),
    expectedIds.join(","),
  );
  check(
    "positive output marks FLASH_ELIGIBLE false",
    candRes.report?.flash_eligible === false && /FLASH_ELIGIBLE: NO/.test(
      new TextDecoder().decode(Bun.spawnSync([process.execPath, CHECKER, CANDIDATE, "--sha256", CANDIDATE_SHA], { stdout: "pipe", stderr: "pipe" }).stdout),
    ),
  );

  // 2. Wrong SHA-256.
  const wrongHash = runChecker(CANDIDATE, "0".repeat(64));
  check(
    "negative wrong SHA-256 rejected",
    wrongHash.code === 1 && wrongHash.report?.offline_precheck === "FAIL" && getCheck(wrongHash.report, "sha256")?.ok === false &&
      getCheck(wrongHash.report, "fwtool")?.ok === true && wrongHash.report?.flash_eligible === false,
    getCheck(wrongHash.report, "sha256")?.detail ?? "no report",
  );

  // 3. Missing SHA-256 argument must fail usage (mandatory expected value).
  const noHash = Bun.spawnSync([process.execPath, CHECKER, CANDIDATE], { stdout: "pipe", stderr: "pipe" });
  check(
    "negative missing --sha256 rejected with exit 2",
    noHash.exitCode === 2 && new TextDecoder().decode(noHash.stderr).includes("Usage:"),
    `exit=${noHash.exitCode}`,
  );

  // 4. v2 metadata fixture (board + supported_devices changed to mx4200v2;
  //    footer CRC and fixture SHA-256 recomputed so only metadata fails).
  const v2 = Buffer.from(originalCandidate);
  const v2Layout = parseTarLayout(v2);
  let v2Replacements = 0;
  for (let i = v2Layout.metaStart; i + 8 <= v2Layout.footerOffset; i++) {
    if (v2.subarray(i, i + 8).toString("latin1") === "mx4200v1") {
      v2.write("mx4200v2", i, "latin1");
      v2Replacements++;
      i += 7;
    }
  }
  refreshFooter(v2);
  const v2Sha = sha256(v2);
  const v2Path = writeFixture("v2-metadata.bin", v2);
  const v2Res = runChecker(v2Path, v2Sha);
  check(
    "negative v2 metadata rejected (valid CRC/SHA still fails v1-only)",
    v2Replacements === 2 && v2Res.code === 1 && getCheck(v2Res.report, "sha256")?.ok === true &&
      getCheck(v2Res.report, "fwtool")?.ok === true && getCheck(v2Res.report, "metadata")?.ok === false &&
      /supported_devices/.test(getCheck(v2Res.report, "metadata")?.detail ?? "") &&
      /version\.board/.test(getCheck(v2Res.report, "metadata")?.detail ?? ""),
    `replacements=${v2Replacements}, detail=${getCheck(v2Res.report, "metadata")?.detail}`,
  );

  // 5. compat_version mismatch fixture.
  const compat = Buffer.from(originalCandidate);
  const compatLayout = parseTarLayout(compat);
  const compatNeedle = Buffer.from('"compat_version": "1.0"', "latin1");
  const compatRel = compat.subarray(compatLayout.metaStart, compatLayout.footerOffset).indexOf(compatNeedle);
  if (compatRel >= 0) {
    const valueOff = compatLayout.metaStart + compatRel + compatNeedle.length - 4;
    compat.write("2.0", valueOff, "latin1");
  }
  refreshFooter(compat);
  const compatRes = runChecker(writeFixture("compat-2.0.bin", compat), sha256(compat));
  check(
    "negative compat_version 2.0 rejected",
    compatRel >= 0 && compatRes.code === 1 && getCheck(compatRes.report, "sha256")?.ok === true &&
      getCheck(compatRes.report, "fwtool")?.ok === true && getCheck(compatRes.report, "metadata")?.ok === false &&
      /compat_version/.test(getCheck(compatRes.report, "metadata")?.detail ?? ""),
    getCheck(compatRes.report, "metadata")?.detail ?? "pattern not found",
  );

  // 6. CONTROL mismatch fixture (v2 BOARD in tar CONTROL, metadata unchanged).
  const ctrl = Buffer.from(originalCandidate);
  const ctrlLayout = parseTarLayout(ctrl);
  const ctrlEntry = ctrlLayout.entries[TAR_CONTROL];
  const ctrlBytes = Buffer.from("BOARD=linksys_mx4200v2\n", "latin1");
  ctrlBytes.copy(ctrl, ctrlEntry.dataStart);
  refreshFooter(ctrl);
  const ctrlRes = runChecker(writeFixture("v2-control.bin", ctrl), sha256(ctrl));
  check(
    "negative CONTROL BOARD=v2 rejected",
    ctrlBytes.length === ctrlEntry.size && ctrlRes.code === 1 && getCheck(ctrlRes.report, "sha256")?.ok === true &&
      getCheck(ctrlRes.report, "fwtool")?.ok === true && getCheck(ctrlRes.report, "metadata")?.ok === true &&
      getCheck(ctrlRes.report, "tar_control")?.ok === false &&
      /BOARD=linksys_mx4200v2/.test(getCheck(ctrlRes.report, "tar_control")?.detail ?? ""),
    getCheck(ctrlRes.report, "tar_control")?.detail,
  );

  // 7. Truncated image, with SHA-256 of the truncated fixture supplied so
  //    structural checks (not only SHA) must reject it.
  const truncated = Buffer.from(originalCandidate.subarray(0, Math.floor(originalCandidate.length / 2)));
  const truncRes = runChecker(writeFixture("truncated-half.bin", truncated), sha256(truncated));
  check(
    "negative truncated image rejected beyond SHA-256",
    truncRes.code === 1 && getCheck(truncRes.report, "sha256")?.ok === true &&
      getCheck(truncRes.report, "fwtool")?.ok === false && getCheck(truncRes.report, "tar_layout")?.ok === false &&
      truncRes.report?.offline_precheck === "FAIL",
    `trimmed ${originalCandidate.length}->${truncated.length} bytes; fwtool=${getCheck(truncRes.report, "fwtool")?.detail}`,
  );

  // 8. Oversized FIT kernel fixture built in temp: valid tar/fwtool/hash,
  //    kernel = 6 MiB + 1 byte with FDT totalsize updated accordingly.
  const candLayout = parseTarLayout(originalCandidate);
  const origKernel = originalCandidate.subarray(candLayout.entries[TAR_KERNEL].dataStart, candLayout.entries[TAR_KERNEL].dataEnd);
  const origRoot = originalCandidate.subarray(candLayout.entries[TAR_ROOT].dataStart, candLayout.entries[TAR_ROOT].dataEnd);
  const origControl = originalCandidate.subarray(candLayout.entries[TAR_CONTROL].dataStart, candLayout.entries[TAR_CONTROL].dataEnd);
  const bigKernel = Buffer.alloc(KERNEL_LIMIT + 1);
  origKernel.copy(bigKernel, 0);
  bigKernel.writeUInt32BE(bigKernel.length, 4); // make FDT totalsize match padded kernel
  const bigTar = buildTar([
    { name: TAR_PREFIX + "/", type: "5", data: Buffer.alloc(0) },
    { name: TAR_CONTROL, type: "0", data: origControl },
    { name: TAR_KERNEL, type: "0", data: bigKernel },
    { name: TAR_ROOT, type: "0", data: origRoot },
  ]);
  const origMetaBlock = originalCandidate.subarray(candLayout.metaStart, originalCandidate.length);
  const bigImage = Buffer.concat([bigTar, Buffer.from(origMetaBlock)]);
  refreshFooter(bigImage);
  const bigRes = runChecker(writeFixture("oversized-kernel.bin", bigImage), sha256(bigImage));
  check(
    "negative FIT kernel > 6 MiB rejected",
    bigRes.code === 1 && getCheck(bigRes.report, "sha256")?.ok === true && getCheck(bigRes.report, "fwtool")?.ok === true &&
      getCheck(bigRes.report, "metadata")?.ok === true && getCheck(bigRes.report, "tar_layout")?.ok === true &&
      getCheck(bigRes.report, "tar_control")?.ok === true && getCheck(bigRes.report, "fit_limit")?.ok === false &&
      /exceeds limit 6291456/.test(getCheck(bigRes.report, "fit_limit")?.detail ?? "") &&
      getCheck(bigRes.report, "fit_structure")?.ok === true && getCheck(bigRes.report, "fit_hash")?.ok === true &&
      getCheck(bigRes.report, "squashfs_root")?.ok === true,
    getCheck(bigRes.report, "fit_limit")?.detail,
  );

  // 9. Corrupted squashfs magic with CRC/SHA recomputed -> structural reject.
  const badRoot = Buffer.from(originalCandidate);
  const badRootLayout = parseTarLayout(badRoot);
  badRoot[badRootLayout.entries[TAR_ROOT].dataStart] ^= 0xff;
  refreshFooter(badRoot);
  const badRootRes = runChecker(writeFixture("corrupt-squashfs-magic.bin", badRoot), sha256(badRoot));
  check(
    "negative corrupted squashfs root rejected beyond SHA-256",
    badRootRes.code === 1 && getCheck(badRootRes.report, "sha256")?.ok === true && getCheck(badRootRes.report, "fwtool")?.ok === true &&
      getCheck(badRootRes.report, "tar_layout")?.ok === true && getCheck(badRootRes.report, "fit_hash")?.ok === true &&
      getCheck(badRootRes.report, "squashfs_root")?.ok === false &&
      /magic/.test(getCheck(badRootRes.report, "squashfs_root")?.detail ?? ""),
    getCheck(badRootRes.report, "squashfs_root")?.detail,
  );

  // 10. Corrupted FIT payload byte, CRC/SHA recomputed -> FIT hash rejects.
  const fitImages = getCheck(candidateReport, "fit_structure")?.data?.images as { name: string; type: string; dataOffset: number | null; dataLength: number | null }[] | undefined;
  const kernelImage = fitImages?.find((i) => i.type === "kernel" && i.dataOffset !== null && (i.dataLength ?? 0) > 0);
  const badFit = Buffer.from(originalCandidate);
  const badFitLayout = parseTarLayout(badFit);
  if (kernelImage && kernelImage.dataOffset !== null && kernelImage.dataLength) {
    const flipAt = badFitLayout.entries[TAR_KERNEL].dataStart + kernelImage.dataOffset + Math.floor(kernelImage.dataLength / 2);
    badFit[flipAt] ^= 0x01;
  }
  refreshFooter(badFit);
  const badFitRes = runChecker(writeFixture("corrupt-fit-payload.bin", badFit), sha256(badFit));
  check(
    "negative corrupted FIT payload rejected beyond SHA-256",
    Boolean(kernelImage) && badFitRes.code === 1 && getCheck(badFitRes.report, "sha256")?.ok === true &&
      getCheck(badFitRes.report, "fwtool")?.ok === true && getCheck(badFitRes.report, "tar_layout")?.ok === true &&
      getCheck(badFitRes.report, "fit_structure")?.ok === true && getCheck(badFitRes.report, "fit_hash")?.ok === false &&
      getCheck(badFitRes.report, "squashfs_root")?.ok === true,
    getCheck(badFitRes.report, "fit_hash")?.detail ?? "kernel image data offset unavailable",
  );

  // 11. Original files must be untouched (size, mtime, SHA-256).
  const candStatAfter = statSync(CANDIDATE);
  const offStatAfter = statSync(OFFICIAL);
  check(
    "original reference images unchanged",
    sha256(readFileSync(CANDIDATE)) === CANDIDATE_SHA && sha256(readFileSync(OFFICIAL)) === OFFICIAL_SHA &&
      candStatAfter.size === candidateStatBefore.size && offStatAfter.size === officialStatBefore.size &&
      candStatAfter.mtimeMs === candidateStatBefore.mtimeMs && offStatAfter.mtimeMs === officialStatBefore.mtimeMs,
    `candidate mtimeMs=${candStatAfter.mtimeMs}; official mtimeMs=${offStatAfter.mtimeMs}`,
  );
} finally {
  rmSync(tmp, { recursive: true, force: true });
}

lines.push(`SUMMARY: ${passed} passed, ${failed} failed`);
console.log(lines.join("\n"));
process.exit(failed === 0 ? 0 : 1);
