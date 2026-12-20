#!/usr/bin/env bun
// Offline, read-only precheck for Linksys MX4200v1 (ipq807x) OpenWrt sysupgrade images.
// Reads image bytes only. Never extracts, executes, flashes, or contacts a router.
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { crc32 } from "node:zlib";

const TOOL_VERSION = "1.0.0";
const KERNEL_LIMIT = 6 * 1024 * 1024;
const DEVICE = {
  board: "linksys_mx4200v1",
  target: "qualcommax/ipq807x",
  supportedDevice: "linksys,mx4200v1",
  compatVersion: "1.0",
  metadataVersion: "1.1",
};
const TAR_PREFIX = "sysupgrade-linksys_mx4200v1";
const TAR_DIR = TAR_PREFIX + "/";
const TAR_CONTROL = TAR_PREFIX + "/CONTROL";
const TAR_KERNEL = TAR_PREFIX + "/kernel";
const TAR_ROOT = TAR_PREFIX + "/root";
const EXPECTED_TAR_ENTRIES = new Map<string, "5" | "0">([
  [TAR_DIR, "5"],
  [TAR_CONTROL, "0"],
  [TAR_KERNEL, "0"],
  [TAR_ROOT, "0"],
]);
const EXPECTED_CONTROL = "BOARD=linksys_mx4200v1\n";
const FWTOOL_MAGIC = "FWx0";
const U64_NONE = 0xffffffffffffffffn;

type Check = {
  id: string;
  ok: boolean;
  detail: string;
  data?: Record<string, unknown>;
};

function sha256Hex(data: Buffer): string {
  return createHash("sha256").update(data).digest("hex");
}

function isPlainObject(value: unknown): value is Record<string, unknown> {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}

function allZero(data: Buffer, start = 0, end = data.length): boolean {
  for (let i = start; i < end; i++) if (data[i] !== 0) return false;
  return true;
}

function isWhitespaceByte(b: number): boolean {
  return b === 0x20 || b === 0x09 || b === 0x0a || b === 0x0d;
}

// ---------------------------------------------------------------------------
// fwtool trailer (FWx0)
// Observed OpenWrt fwtool 2025-10-03 layout:
//   [metadata block: zero prefix + JSON + newline][16-byte footer]
//   footer = "FWx0" | JAMCRC32(image before footer, big-endian) |
//            u32 little-endian version (1) | u32 big-endian metadata size
// The CRC covers every byte before the footer, so payload corruption is
// detected even without the external SHA-256.
// ---------------------------------------------------------------------------
type FwtoolInfo = {
  errors: string[];
  ok: boolean;
  metaStart: number | null;
  footerOffset: number;
  size: number | null;
  crcStored: number | null;
  crcComputed: number | null;
  version: number | null;
  metadata: Record<string, unknown> | null;
  jsonText: string | null;
};

function inspectFwtool(image: Buffer): FwtoolInfo {
  const errors: string[] = [];
  const info: FwtoolInfo = {
    errors,
    ok: false,
    metaStart: null,
    footerOffset: image.length,
    size: null,
    crcStored: null,
    crcComputed: null,
    version: null,
    metadata: null,
    jsonText: null,
  };
  if (image.length < 16) {
    errors.push(`image too small for fwtool footer (${image.length} bytes)`);
    return info;
  }
  const footerOffset = image.length - 16;
  info.footerOffset = footerOffset;
  const magic = image.subarray(footerOffset, footerOffset + 4).toString("latin1");
  if (magic !== FWTOOL_MAGIC) errors.push(`fwtool magic "${magic}" != "${FWTOOL_MAGIC}"`);
  info.crcStored = image.readUInt32BE(footerOffset + 4);
  info.version = image.readUInt32LE(footerOffset + 8);
  info.size = image.readUInt32BE(footerOffset + 12);
  // JAMCRC = reflected CRC-32 (poly 0xEDB88320), init 0xFFFFFFFF, no final xor.
  info.crcComputed = ((crc32(image.subarray(0, footerOffset)) ^ 0xffffffff) >>> 0);
  if (info.crcStored !== info.crcComputed) {
    errors.push(`fwtool CRC mismatch: stored 0x${info.crcStored.toString(16).padStart(8, "0")} computed 0x${info.crcComputed.toString(16).padStart(8, "0")}`);
  }
  if (info.version !== 1) errors.push(`fwtool version ${info.version} != 1`);
  if (info.size < 16 + 2 || info.size > image.length) {
    errors.push(`fwtool metadata size ${info.size} out of range for image ${image.length}`);
    info.ok = errors.length === 0;
    return info;
  }
  const metaStart = image.length - info.size;
  info.metaStart = metaStart;
  const body = image.subarray(metaStart, footerOffset);
  let p = 0;
  while (p < body.length && (body[p] === 0 || isWhitespaceByte(body[p]))) p++;
  let q = body.length;
  while (q > p && isWhitespaceByte(body[q - 1])) q--;
  if (p >= q || body[p] !== 0x7b) {
    errors.push("fwtool metadata block has no JSON object");
    info.ok = errors.length === 0;
    return info;
  }
  const jsonText = body.subarray(p, q).toString("utf8");
  info.jsonText = jsonText;
  try {
    const parsed: unknown = JSON.parse(jsonText);
    if (!isPlainObject(parsed)) throw new Error("JSON root is not an object");
    info.metadata = parsed;
  } catch (err) {
    errors.push(`invalid fwtool metadata JSON: ${(err as Error).message}`);
  }
  info.ok = errors.length === 0;
  return info;
}

// ---------------------------------------------------------------------------
// Metadata and fwtool compatibility rules
// ---------------------------------------------------------------------------
function validateMetadata(metadata: Record<string, unknown> | null): string[] {
  const errors: string[] = [];
  if (!metadata) return ["metadata JSON unavailable"];
  if (metadata.metadata_version !== DEVICE.metadataVersion) {
    errors.push(`metadata_version ${JSON.stringify(metadata.metadata_version)} != "${DEVICE.metadataVersion}"`);
  }
  if (metadata.compat_version !== DEVICE.compatVersion) {
    errors.push(`compat_version ${JSON.stringify(metadata.compat_version)} != "${DEVICE.compatVersion}"`);
  }
  const supported = metadata.supported_devices;
  if (!Array.isArray(supported) || supported.length !== 1 || supported[0] !== DEVICE.supportedDevice) {
    errors.push(`supported_devices ${JSON.stringify(supported)} != ["${DEVICE.supportedDevice}"] (v1 only)`);
  }
  const version = metadata.version;
  if (!isPlainObject(version)) {
    errors.push("metadata version object missing");
  } else {
    if (version.target !== DEVICE.target) {
      errors.push(`version.target ${JSON.stringify(version.target)} != "${DEVICE.target}"`);
    }
    if (version.board !== DEVICE.board) {
      errors.push(`version.board ${JSON.stringify(version.board)} != "${DEVICE.board}"`);
    }
    for (const key of ["dist", "version", "revision"] as const) {
      if (typeof version[key] !== "string" || version[key].length === 0) {
        errors.push(`version.${key} must be a non-empty string`);
      }
    }
  }
  return errors;
}

// ---------------------------------------------------------------------------
// Sysupgrade tar parser (ustar, strict layout, header checksums, zero padding)
// ---------------------------------------------------------------------------
type TarEntry = {
  name: string;
  type: "0" | "5";
  size: number;
  dataStart: number;
  dataEnd: number;
};

type TarInfo = {
  errors: string[];
  entries: Map<string, TarEntry>;
  controlText: string | null;
  kernel: TarEntry | null;
  root: TarEntry | null;
  zeroStart: number | null;
};

function tarString(field: Buffer): string {
  const nul = field.indexOf(0);
  return field.subarray(0, nul === -1 ? field.length : nul).toString("latin1");
}

function parseTarOctal(field: Buffer): number | null {
  if (field.length > 0 && (field[0] & 0x80) !== 0) return null;
  const text = tarString(field).trim();
  if (text.length === 0) return 0;
  if (!/^[0-7]+$/.test(text)) return null;
  const value = parseInt(text, 8);
  return Number.isSafeInteger(value) ? value : null;
}

function tarHeaderChecksum(header: Buffer): number {
  let sum = 0;
  for (let i = 0; i < 512; i++) sum += i >= 148 && i < 156 ? 0x20 : header[i];
  return sum;
}

function inspectTar(image: Buffer, limit: number): TarInfo {
  const errors: string[] = [];
  const entries = new Map<string, TarEntry>();
  let controlText: string | null = null;
  let zeroStart: number | null = null;
  let off = 0;
  let headerCount = 0;

  while (off + 512 <= limit) {
    if (headerCount++ > 32) {
      errors.push("too many tar entries");
      break;
    }
    const header = image.subarray(off, off + 512);
    if (allZero(header)) {
      zeroStart = off;
      break;
    }
    const storedChecksum = parseTarOctal(header.subarray(148, 156));
    const computedChecksum = tarHeaderChecksum(header);
    if (storedChecksum === null || storedChecksum !== computedChecksum) {
      errors.push(`tar header checksum at offset ${off} invalid (stored ${storedChecksum}, computed ${computedChecksum})`);
    }
    if (header.subarray(257, 262).toString("latin1") !== "ustar") {
      errors.push(`tar entry at offset ${off} is not ustar`);
    }
    const namePart = tarString(header.subarray(0, 100));
    const prefix = tarString(header.subarray(345, 500));
    const name = prefix.length > 0 ? `${prefix}/${namePart}` : namePart;
    const size = parseTarOctal(header.subarray(124, 136));
    if (size === null) {
      errors.push(`tar entry "${name}" has invalid size field`);
      break;
    }
    let typeChar = String.fromCharCode(header[156]);
    if (header[156] === 0) typeChar = "0";
    if (typeChar !== "0" && typeChar !== "5") {
      errors.push(`tar entry "${name}" has unsupported type "${typeChar}"`);
    }
    if (name.length === 0 || name.startsWith("/") || name.includes("\\") || name.split("/").includes("..")) {
      errors.push(`tar entry name "${name}" is unsafe`);
    }
    const dataStart = off + 512;
    const dataEnd = dataStart + size;
    const paddedEnd = dataStart + Math.ceil(size / 512) * 512;
    if (paddedEnd > limit) {
      errors.push(`tar entry "${name}" data exceeds image bounds`);
      break;
    }
    if (!allZero(image, dataEnd, paddedEnd)) {
      errors.push(`tar entry "${name}" has non-zero block padding`);
    }
    const expectedType = EXPECTED_TAR_ENTRIES.get(name);
    if (!expectedType) {
      errors.push(`unexpected tar entry "${name}"`);
    } else {
      if (typeChar !== expectedType) {
        errors.push(`tar entry "${name}" type "${typeChar}" != expected "${expectedType}"`);
      }
      if (entries.has(name)) {
        errors.push(`duplicate tar entry "${name}"`);
      } else if (typeChar === "0" || typeChar === "5") {
        entries.set(name, { name, type: typeChar, size, dataStart, dataEnd });
      }
    }
    if (typeChar === "5" && size !== 0) errors.push(`tar directory "${name}" has non-zero size ${size}`);
    if (name === TAR_CONTROL && typeChar === "0") {
      controlText = image.subarray(dataStart, dataEnd).toString("utf8");
    }
    off = paddedEnd;
  }

  if (zeroStart === null) {
    errors.push("tar end-of-archive zero blocks missing");
  } else {
    if (limit - zeroStart < 1024) {
      errors.push("tar end-of-archive has fewer than two zero blocks");
    }
    if (!allZero(image, zeroStart, limit)) {
      errors.push("non-zero bytes in tar padding before fwtool metadata");
    }
  }
  for (const name of EXPECTED_TAR_ENTRIES.keys()) {
    if (!entries.has(name)) errors.push(`missing tar entry "${name}"`);
  }
  return {
    errors,
    entries,
    controlText,
    kernel: entries.get(TAR_KERNEL) ?? null,
    root: entries.get(TAR_ROOT) ?? null,
    zeroStart,
  };
}

// ---------------------------------------------------------------------------
// Flattened Device Tree / FIT parser (no execution; bounded reads only)
// ---------------------------------------------------------------------------
type FdtNode = {
  name: string;
  props: Map<string, Buffer>;
  propOffsets: Map<string, number>;
  children: FdtNode[];
};

type FitImageInfo = {
  name: string;
  type: string | null;
  dataLength: number | null;
  dataOffset: number | null;
  hashes: { algo: string; ok: boolean }[];
};

type FitInfo = {
  size: number;
  totalsize: number | null;
  errors: string[];
  hashErrors: string[];
  images: FitImageInfo[];
  verifiedHashes: number;
  hashAlgorithms: string[];
};

function inspectFit(kernel: Buffer): FitInfo {
  const errors: string[] = [];
  const hashErrors: string[] = [];
  const images: FitImageInfo[] = [];
  const hashAlgorithms: string[] = [];
  const info: FitInfo = {
    size: kernel.length,
    totalsize: null,
    errors,
    hashErrors,
    images,
    verifiedHashes: 0,
    hashAlgorithms,
  };
  if (kernel.length < 40) {
    errors.push(`FIT kernel too small (${kernel.length} bytes)`);
    return info;
  }
  const magic = kernel.readUInt32BE(0);
  if (magic !== 0xd00dfeed) {
    errors.push(`FIT magic 0x${magic.toString(16).padStart(8, "0")} != 0xd00dfeed`);
    return info;
  }
  const totalsize = kernel.readUInt32BE(4);
  const offStruct = kernel.readUInt32BE(8);
  const offStrings = kernel.readUInt32BE(12);
  const offRsv = kernel.readUInt32BE(16);
  const version = kernel.readUInt32BE(20);
  const lastCompVersion = kernel.readUInt32BE(24);
  const sizeStrings = kernel.readUInt32BE(32);
  const sizeStruct = kernel.readUInt32BE(36);
  info.totalsize = totalsize;
  if (totalsize !== kernel.length) {
    errors.push(`FIT totalsize ${totalsize} != kernel size ${kernel.length}`);
  }
  if (version !== 17) errors.push(`FIT version ${version} != 17`);
  if (lastCompVersion > 17) errors.push(`FIT last_comp_version ${lastCompVersion} > 17`);
  const limit = Math.min(kernel.length, totalsize > 0 ? totalsize : kernel.length);
  if (offStruct < 40 || offStruct % 4 !== 0 || sizeStruct === 0 || offStruct + sizeStruct > limit) {
    errors.push("FIT structure block out of bounds");
    return info;
  }
  if (offStrings < 40 || sizeStrings === 0 || offStrings + sizeStrings > limit) {
    errors.push("FIT strings block out of bounds");
    return info;
  }
  if (offStruct + sizeStruct > offStrings && offStrings + sizeStrings > offStruct) {
    errors.push("FIT structure and strings blocks overlap");
    return info;
  }
  if (offRsv % 8 !== 0 || offRsv < 40 || offRsv + 16 > limit) {
    errors.push("FIT memory reservation block out of bounds");
    return info;
  }
  let rsvPos = offRsv;
  let rsvTerminated = false;
  for (let i = 0; i < 1024 && rsvPos + 16 <= limit; i++, rsvPos += 16) {
    if (kernel.readBigUInt64BE(rsvPos) === 0n && kernel.readBigUInt64BE(rsvPos + 8) === 0n) {
      rsvTerminated = true;
      break;
    }
  }
  if (!rsvTerminated) errors.push("FIT memory reservation table is not terminated");
  if (errors.length > 0) return info;

  const structEnd = offStruct + sizeStruct;
  const stringsStart = offStrings;
  const stringsEnd = offStrings + sizeStrings;
  let pos = offStruct;
  const stack: FdtNode[] = [];
  let root: FdtNode | null = null;
  let ended = false;
  let rootDone = false;

  const align4 = (n: number) => (n + 3) & ~3;
  const readPropName = (nameoff: number): string | null => {
    if (nameoff >= sizeStrings) return null;
    const start = stringsStart + nameoff;
    let end = start;
    while (end < stringsEnd && kernel[end] !== 0) end++;
    if (end >= stringsEnd) return null;
    return kernel.subarray(start, end).toString("utf8");
  };

  while (pos + 4 <= structEnd && !ended) {
    const token = kernel.readUInt32BE(pos);
    pos += 4;
    if (token === 0) {
      if (!allZero(kernel, pos - 4, structEnd)) errors.push("non-zero data after FDT structure padding");
      break;
    }
    if (token === 1) { // FDT_BEGIN_NODE
      if (stack.length >= 128) { errors.push("FDT nesting too deep"); break; }
      let end = pos;
      while (end < structEnd && kernel[end] !== 0) end++;
      if (end >= structEnd) { errors.push("FDT node name unterminated"); break; }
      const node: FdtNode = { name: kernel.subarray(pos, end).toString("utf8"), props: new Map(), propOffsets: new Map(), children: [] };
      if (stack.length === 0) {
        if (root) { errors.push("multiple FDT roots"); break; }
        root = node;
      } else {
        stack[stack.length - 1].children.push(node);
      }
      stack.push(node);
      pos = align4(end + 1);
      if (pos > structEnd) { errors.push("FDT node name exceeds structure block"); break; }
    } else if (token === 2) { // FDT_END_NODE
      if (stack.length === 0) { errors.push("FDT_END_NODE without node"); break; }
      stack.pop();
      if (stack.length === 0) rootDone = true;
    } else if (token === 3) { // FDT_PROP
      if (stack.length === 0) { errors.push("FDT_PROP outside node"); break; }
      if (pos + 8 > structEnd) { errors.push("FDT_PROP header truncated"); break; }
      const len = kernel.readUInt32BE(pos);
      const nameoff = kernel.readUInt32BE(pos + 4);
      pos += 8;
      if (len > structEnd - pos) { errors.push("FDT_PROP value truncated"); break; }
      const valueOffset = pos;
      const value = kernel.subarray(pos, pos + len);
      const pname = readPropName(nameoff);
      if (pname === null) { errors.push(`FDT_PROP invalid name offset ${nameoff}`); break; }
      if (stack[stack.length - 1].props.has(pname)) errors.push(`duplicate FDT property "${pname}"`);
      stack[stack.length - 1].props.set(pname, value);
      stack[stack.length - 1].propOffsets.set(pname, valueOffset);
      pos = align4(pos + len);
      if (pos > structEnd) { errors.push("FDT_PROP value exceeds structure block"); break; }
    } else if (token === 4) { // FDT_NOP
      // no payload
    } else if (token === 9) { // FDT_END
      ended = true;
      if (stack.length !== 0) errors.push("FDT_END with unclosed nodes");
      if (!rootDone) errors.push("FDT root not closed");
      if (!allZero(kernel, pos, structEnd)) errors.push("non-zero bytes after FDT_END");
    } else {
      errors.push(`unknown FDT token ${token}`);
      break;
    }
  }
  if (!ended) errors.push("FDT_END missing");
  if (stack.length !== 0) errors.push("unclosed FDT nodes");
  if (!root) errors.push("FDT root node missing");
  if (errors.length > 0 || !root) return info;

  const fdtRoot: FdtNode = root;
  const imagesNode = fdtRoot.children.find((c) => c.name === "images");
  if (!imagesNode) {
    errors.push("FIT /images node missing");
    return info;
  }
  const cleanString = (b: Buffer | undefined): string | null => {
    if (!b) return null;
    return b.toString("utf8").replace(/\0+$/g, "");
  };
  let kernelImageCount = 0;
  for (const imgNode of imagesNode.children) {
    const type = cleanString(imgNode.props.get("type"));
    const data = imgNode.props.get("data");
    const dataOffset = imgNode.propOffsets.get("data") ?? null;
    const imageInfo: FitImageInfo = {
      name: imgNode.name,
      type,
      dataLength: data ? data.length : null,
      dataOffset,
      hashes: [],
    };
    const hashNodes = imgNode.children.filter((c) => c.props.has("algo") || c.props.has("value"));
    if (type === "kernel") {
      kernelImageCount++;
      if (!data) hashErrors.push(`FIT image "${imgNode.name}" has no data property`);
      if (hashNodes.length === 0) hashErrors.push(`FIT image "${imgNode.name}" has no hash node`);
    }
    for (const hnode of hashNodes) {
      const algo = cleanString(hnode.props.get("algo")) ?? "";
      const value = hnode.props.get("value");
      if (!data) {
        hashErrors.push(`FIT hash "${hnode.name}" has no image data`);
        imageInfo.hashes.push({ algo, ok: false });
        continue;
      }
      if (!value) {
        hashErrors.push(`FIT hash "${hnode.name}" has no value`);
        imageInfo.hashes.push({ algo, ok: false });
        continue;
      }
      if (!["crc32", "sha256", "sha1", "md5", "sha512"].includes(algo)) {
        hashErrors.push(`FIT hash "${hnode.name}" uses unsupported algo "${algo}"`);
        imageInfo.hashes.push({ algo, ok: false });
        continue;
      }
      let ok = false;
      if (algo === "crc32") {
        ok = value.length === 4 && value.readUInt32BE(0) === (crc32(data) >>> 0);
      } else {
        const expected = createHash(algo).update(data).digest();
        ok = value.length === expected.length && value.equals(expected);
      }
      if (!ok) hashErrors.push(`FIT ${algo} hash mismatch for image "${imgNode.name}"`);
      if (!hashAlgorithms.includes(algo)) hashAlgorithms.push(algo);
      imageInfo.hashes.push({ algo, ok });
      if (ok) info.verifiedHashes++;
    }
    images.push(imageInfo);
  }
  if (kernelImageCount === 0) hashErrors.push("FIT has no kernel image");
  if (info.verifiedHashes === 0) hashErrors.push("FIT has no verified image hash");
  return info;
}

// ---------------------------------------------------------------------------
// SquashFS v4 root check (superblock and table bounds, zero tail padding)
// ---------------------------------------------------------------------------
type SquashInfo = {
  errors: string[];
  metrics: Record<string, unknown>;
};

function inspectSquashfs(root: Buffer): SquashInfo {
  const errors: string[] = [];
  const metrics: Record<string, unknown> = { size: root.length };
  if (root.length < 96) {
    errors.push(`squashfs root too small (${root.length} bytes)`);
    return { errors, metrics };
  }
  const magic = root.subarray(0, 4).toString("latin1");
  const magicLe = root.readUInt32LE(0);
  const inodes = root.readUInt32LE(4);
  const blockSize = root.readUInt32LE(12);
  const fragments = root.readUInt32LE(16);
  const compression = root.readUInt16LE(20);
  const blockLog = root.readUInt16LE(22);
  const major = root.readUInt16LE(28);
  const minor = root.readUInt16LE(30);
  const bytesUsedBig = root.readBigUInt64LE(40);
  const idTable = root.readBigUInt64LE(48);
  const xattrTable = root.readBigUInt64LE(56);
  const inodeTable = root.readBigUInt64LE(64);
  const dirTable = root.readBigUInt64LE(72);
  const fragTable = root.readBigUInt64LE(80);
  const lookupTable = root.readBigUInt64LE(88);
  const compressionNames: Record<number, string> = { 1: "gzip", 2: "lzma", 3: "lzo", 4: "xz", 5: "lz4", 6: "zstd" };
  Object.assign(metrics, {
    magic,
    inodes,
    block_size: blockSize,
    fragments,
    compression: compressionNames[compression] ?? compression,
    major,
    minor,
    bytes_used: bytesUsedBig.toString(),
  });
  if (magicLe !== 0x73717368) errors.push(`squashfs magic "${magic}" != "hsqs"`);
  if (major !== 4 || minor !== 0) errors.push(`squashfs version ${major}.${minor} != 4.0`);
  if (inodes === 0) errors.push("squashfs inode count is zero");
  if (blockSize < 4096 || blockSize > 1024 * 1024 || (blockSize & (blockSize - 1)) !== 0) {
    errors.push(`squashfs block_size ${blockSize} invalid`);
  } else if ((1 << blockLog) !== blockSize) {
    errors.push(`squashfs block_log ${blockLog} does not match block_size ${blockSize}`);
  }
  if (!(compression >= 1 && compression <= 6)) errors.push(`squashfs compression id ${compression} unsupported`);
  const bytesUsed = bytesUsedBig > BigInt(Number.MAX_SAFE_INTEGER) ? -1 : Number(bytesUsedBig);
  if (bytesUsed < 96 || bytesUsed > root.length) {
    errors.push(`squashfs bytes_used ${bytesUsedBig} outside root (${root.length} bytes)`);
  } else if (!allZero(root, bytesUsed, root.length)) {
    errors.push("non-zero bytes in squashfs tail padding");
  }
  const checkTable = (label: string, value: bigint, required: boolean) => {
    if (value === U64_NONE) {
      if (required) errors.push(`squashfs ${label} table missing`);
      return;
    }
    if (value < 96n || (bytesUsed >= 0 && value >= BigInt(bytesUsed))) {
      errors.push(`squashfs ${label} table offset ${value} outside data`);
    }
  };
  checkTable("id", idTable, true);
  checkTable("inode", inodeTable, true);
  checkTable("directory", dirTable, true);
  checkTable("fragment", fragTable, fragments > 0);
  checkTable("lookup", lookupTable, false);
  checkTable("xattr", xattrTable, false);
  return { errors, metrics };
}

// ---------------------------------------------------------------------------
// Full precheck
// ---------------------------------------------------------------------------
type Report = {
  tool: string;
  version: string;
  mode: "offline-read-only";
  image_path: string;
  image_bytes: number;
  expected_sha256: string;
  actual_sha256: string;
  offline_precheck: "PASS" | "FAIL";
  flash_eligible: false;
  flash_note: string;
  checks: Check[];
};

function runChecks(imagePath: string, expectedSha256: string, image: Buffer): Report {
  const checks: Check[] = [];
  const expected = expectedSha256.toLowerCase();
  const actual = sha256Hex(image);
  const shaOk = actual === expected;
  checks.push({
    id: "sha256",
    ok: shaOk,
    detail: shaOk ? `match ${actual}` : `actual ${actual} != expected ${expected}`,
    data: { actual, expected },
  });

  const fw = inspectFwtool(image);
  checks.push({
    id: "fwtool",
    ok: fw.errors.length === 0,
    detail: fw.errors.length === 0
      ? `magic FWx0, version 1, metadata size ${fw.size}, JAMCRC 0x${(fw.crcStored ?? 0).toString(16).padStart(8, "0")} verified`
      : fw.errors.join("; "),
    data: {
      metadata_start: fw.metaStart,
      metadata_size: fw.size,
      crc_stored: fw.crcStored,
      crc_computed: fw.crcComputed,
      version: fw.version,
    },
  });

  const metaErrors = validateMetadata(fw.metadata);
  checks.push({
    id: "metadata",
    ok: metaErrors.length === 0,
    detail: metaErrors.length === 0
      ? `metadata 1.1, compat 1.0, board ${DEVICE.board}, target ${DEVICE.target}, supported_devices [${DEVICE.supportedDevice}]`
      : metaErrors.join("; "),
    data: fw.metadata ? {
      metadata_version: fw.metadata.metadata_version,
      compat_version: fw.metadata.compat_version,
      supported_devices: fw.metadata.supported_devices,
      version: fw.metadata.version,
    } : undefined,
  });

  const tarLimit = fw.metaStart !== null ? fw.metaStart : image.length;
  const tar = inspectTar(image, tarLimit);
  checks.push({
    id: "tar_layout",
    ok: tar.errors.length === 0,
    detail: tar.errors.length === 0
      ? `ustar entries ok: ${[...tar.entries.keys()].join(", ")}; zero padding before metadata`
      : tar.errors.join("; "),
    data: {
      entries: [...tar.entries.values()].map((e) => ({ name: e.name, size: e.size, type: e.type })),
      zero_start: tar.zeroStart,
    },
  });

  const controlErrors: string[] = [];
  if (tar.controlText === null) {
    controlErrors.push("CONTROL entry missing or unreadable");
  } else if (tar.controlText !== EXPECTED_CONTROL) {
    controlErrors.push(`CONTROL content ${JSON.stringify(tar.controlText)} != ${JSON.stringify(EXPECTED_CONTROL)}`);
  }
  checks.push({
    id: "tar_control",
    ok: controlErrors.length === 0,
    detail: controlErrors.length === 0 ? `CONTROL = ${JSON.stringify(EXPECTED_CONTROL)}` : controlErrors.join("; "),
  });

  const kernel = tar.kernel ? image.subarray(tar.kernel.dataStart, tar.kernel.dataEnd) : null;
  if (kernel) {
    const limitOk = kernel.length > 0 && kernel.length <= KERNEL_LIMIT;
    checks.push({
      id: "fit_limit",
      ok: limitOk,
      detail: limitOk
        ? `FIT kernel ${kernel.length} bytes <= ${KERNEL_LIMIT} (headroom ${KERNEL_LIMIT - kernel.length})`
        : `FIT kernel ${kernel.length} bytes exceeds limit ${KERNEL_LIMIT} (or is empty)`,
      data: { kernel_bytes: kernel.length, limit_bytes: KERNEL_LIMIT, headroom_bytes: KERNEL_LIMIT - kernel.length },
    });
    const fit = inspectFit(kernel);
    checks.push({
      id: "fit_structure",
      ok: fit.errors.length === 0,
      detail: fit.errors.length === 0
        ? `FDT totalsize ${fit.totalsize}, structure/strings/rsvmap valid, ${fit.images.length} image node(s)`
        : fit.errors.join("; "),
      data: { totalsize: fit.totalsize, images: fit.images },
    });
    checks.push({
      id: "fit_hash",
      ok: fit.hashErrors.length === 0 && fit.verifiedHashes > 0,
      detail: fit.hashErrors.length === 0 && fit.verifiedHashes > 0
        ? `${fit.verifiedHashes} FIT image hash(es) verified (${fit.hashAlgorithms.join(", ")})`
        : [...fit.hashErrors, ...(fit.verifiedHashes === 0 ? ["no verified FIT hash"] : [])].join("; "),
      data: { verified_hashes: fit.verifiedHashes, algorithms: fit.hashAlgorithms },
    });
  } else {
    checks.push({ id: "fit_limit", ok: false, detail: "kernel entry missing; cannot check FIT limit" });
    checks.push({ id: "fit_structure", ok: false, detail: "kernel entry missing; cannot check FIT structure" });
    checks.push({ id: "fit_hash", ok: false, detail: "kernel entry missing; cannot check FIT hash" });
  }

  const root = tar.root ? image.subarray(tar.root.dataStart, tar.root.dataEnd) : null;
  if (root) {
    const sq = inspectSquashfs(root);
    checks.push({
      id: "squashfs_root",
      ok: sq.errors.length === 0,
      detail: sq.errors.length === 0
        ? `squashfs 4.0, ${sq.metrics.compression}, block_size ${sq.metrics.block_size}, bytes_used ${sq.metrics.bytes_used}, padding zero`
        : sq.errors.join("; "),
      data: sq.metrics,
    });
  } else {
    checks.push({ id: "squashfs_root", ok: false, detail: "root entry missing; cannot check squashfs" });
  }

  const ok = checks.every((c) => c.ok);
  return {
    tool: "mx4200v1-offline-sysupgrade-check",
    version: TOOL_VERSION,
    mode: "offline-read-only",
    image_path: imagePath,
    image_bytes: image.length,
    expected_sha256: expected,
    actual_sha256: actual,
    offline_precheck: ok ? "PASS" : "FAIL",
    flash_eligible: false,
    flash_note: "Offline precheck only; this is NOT authorization or proof of flash readiness. Device state, backup, recovery path and explicit approval are still required.",
    checks,
  };
}

const USAGE = "Usage: bun check-sysupgrade.ts <image.bin> --sha256 <64-hex> [--json]";

function parseArgs(argv: string[]): { imagePath: string; expectedSha256: string; json: boolean } | null {
  let imagePath = "";
  let expectedSha256 = "";
  let json = false;
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg === "--json") {
      json = true;
    } else if (arg === "--sha256") {
      expectedSha256 = argv[++i] ?? "";
    } else if (arg.startsWith("--sha256=")) {
      expectedSha256 = arg.slice("--sha256=".length);
    } else if (arg === "-h" || arg === "--help") {
      return null;
    } else if (arg.startsWith("-")) {
      return null;
    } else if (!imagePath) {
      imagePath = arg;
    } else {
      return null;
    }
  }
  if (!imagePath || !/^[0-9a-fA-F]{64}$/.test(expectedSha256)) return null;
  return { imagePath, expectedSha256, json };
}

function formatHuman(report: Report): string {
  const lines: string[] = [];
  lines.push(`MX4200v1 offline sysupgrade precheck (read-only): ${report.offline_precheck}`);
  lines.push(`image: ${report.image_path}`);
  lines.push(`size: ${report.image_bytes} bytes`);
  lines.push(`sha256: ${report.actual_sha256}`);
  for (const c of report.checks) {
    lines.push(`${c.ok ? "OK" : "FAIL"} [${c.id}] ${c.detail}`);
  }
  lines.push(`FLASH_ELIGIBLE: NO — ${report.flash_note}`);
  return lines.join("\n");
}

function main(): void {
  const parsed = parseArgs(process.argv.slice(2));
  if (!parsed) {
    console.error(USAGE);
    process.exit(2);
  }
  let image: Buffer;
  try {
    image = readFileSync(parsed.imagePath);
  } catch (err) {
    console.error(`cannot read image: ${(err as Error).message}`);
    process.exit(2);
  }
  const report = runChecks(parsed.imagePath, parsed.expectedSha256, image);
  if (parsed.json) {
    console.log(JSON.stringify(report, null, 2));
  } else {
    console.log(formatHuman(report));
  }
  process.exit(report.offline_precheck === "PASS" ? 0 : 1);
}

main();
