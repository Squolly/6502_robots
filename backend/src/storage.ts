import fs from "node:fs/promises";
import path from "node:path";
import { execFile } from "node:child_process";
import { promisify } from "node:util";
import { fileURLToPath } from "node:url";
import { dataRoot, db } from "./db.js";

const execFileAsync = promisify(execFile);
const moduleDir = path.dirname(fileURLToPath(import.meta.url));

const DEFAULT_PROGRAM = Buffer.from([
  0xa9, 0x02, // LDA #2 (right)
  0x8d, 0x00, 0xff, // STA $FF00
  0xa9, 0x01, // LDA #1 (move cmd)
  0x8d, 0x01, 0xff, // STA $FF01
  0x4c, 0x00, 0x80 // JMP $8000
]);

export function userProgramDir(userId: number): string {
  return path.join(dataRoot, "users", String(userId), "program");
}

export type TinyBotType = "DumbBot" | "SimpleBot" | "ForkBot" | null;

export type RobotMeta = {
  userId: number;
  username: string;
  displayName: string;
  colorHex: string;
  score: number;
  lastUploadStatus: string;
  lastUploadAt: string | null;
  loadAddr: number;
  programPath: string;
  tinyBotType: TinyBotType;
};

export type PersistedRobotProgram = {
  userId: number;
  loadAddr: number;
  programPath: string;
  tinyBotType: TinyBotType;
  score: number;
};

function defaultColorHex(userId: number): string {
  const palette = ["#50dcc8", "#dc78dc", "#e6b45a", "#78befa", "#7de37f", "#f07f6e", "#9a8cff", "#f2cb5d"];
  return palette[Math.abs(userId) % palette.length];
}

function defaultDisplayName(userId: number, username: string): string {
  const trimmed = username.trim();
  if (trimmed.length > 0) {
    return trimmed;
  }
  return `Robot ${userId}`;
}

export async function ensureDefaultProgram(userId: number): Promise<string> {
  const dir = userProgramDir(userId);
  await fs.mkdir(dir, { recursive: true });
  const binPath = path.join(dir, "program.bin");
  await fs.writeFile(binPath, DEFAULT_PROGRAM);
  upsertRobotProgram(userId, "bin", binPath, 0x8000);
  db.prepare("UPDATE robots SET last_upload_status = ?, last_upload_at = ? WHERE user_id = ?").run(
    "OK!",
    new Date().toISOString(),
    userId
  );
  return binPath;
}

export async function saveBinProgram(userId: number, bytes: Buffer): Promise<string> {
  if (bytes.length === 0) {
    throw new Error("binary file is empty");
  }
  if (bytes.length > 65536) {
    throw new Error("binary larger than 64KB");
  }
  const dir = userProgramDir(userId);
  await fs.mkdir(dir, { recursive: true });
  const binPath = path.join(dir, "program.bin");
  await fs.writeFile(binPath, bytes);
  upsertRobotProgram(userId, "bin", binPath, 0x8000);
  return binPath;
}

export async function saveAsmAndAssemble(
  userId: number,
  asmContent: Buffer,
  assemblerExecutable: string
): Promise<string> {
  const dir = userProgramDir(userId);
  await fs.mkdir(dir, { recursive: true });
  const asmPath = path.join(dir, "program.asm");
  const binPath = path.join(dir, "program.bin");
  const lstPath = path.join(dir, "program.lst");

  await fs.writeFile(asmPath, asmContent);
  try {
    const args = ["--flat", "-o", binPath];
    if (assemblerExecutable.includes("64tass")) {
      args.push("-L", lstPath);
    }
    args.push(asmPath);
    await execFileAsync(assemblerExecutable, args, {
      windowsHide: true
    });
  } catch (error) {
    const withStreams = error as { stderr?: string; stdout?: string; message?: string };
    const msg = (withStreams.stderr ?? withStreams.stdout ?? withStreams.message ?? "assembly failed")
      .split(/\r?\n/)
      .find((line) => line.trim().length > 0) ?? "assembly failed";
    throw new Error(msg.trim());
  }

  const stat = await fs.stat(binPath);
  if (stat.size <= 0 || stat.size > 65536) {
    throw new Error("assembler output invalid size");
  }
  upsertRobotProgram(userId, "asm", binPath, 0x8000);
  return binPath;
}

/**
 * Parse ld65 map file for segment start addresses.
 * Handles formats: "NAME  $8000  ..." or "NAME  8000  ..."
 */
function parseMapFile(content: string): Map<string, number> {
  const segments = new Map<string, number>();
  const lines = content.split(/\r?\n/);
  let inSegmentList = false;
  for (const line of lines) {
    if (/^Segment list|^Name\s+Start/i.test(line)) {
      inSegmentList = true;
      continue;
    }
    if (inSegmentList && /^-+/.test(line)) continue;
    const match = line.match(/^(\w+)\s+\$?([0-9a-fA-F]+)\s/);
    if (match) {
      const [, name, hex] = match;
      const addr = parseInt(hex, 16);
      if (addr <= 0xffff && !segments.has(name)) {
        segments.set(name, addr);
      }
    }
  }
  return segments;
}

/**
 * Merge ca65 listing (relative addresses) with ld65 map to produce absolute addresses.
 * Replaces "NNNNNNr" with "0xAAAA" (absolute) in the listing.
 */
async function mergeListingWithMap(lstPath: string, mapPath: string): Promise<void> {
  let mapContent: string;
  let lstContent: string;
  try {
    [mapContent, lstContent] = await Promise.all([
      fs.readFile(mapPath, "utf8"),
      fs.readFile(lstPath, "utf8")
    ]);
  } catch {
    return; // map or lst missing, skip merge
  }
  const segmentStarts = parseMapFile(mapContent);
  if (segmentStarts.size === 0) return;

  let currentSegment = "CODE"; // default
  const segmentOrder = ["STARTUP", "LOWCODE", "CODE", "RODATA", "DATA", "BSS"];
  const lines = lstContent.split(/\r?\n/);
  const out: string[] = [];

  for (const line of lines) {
    const segMatch = line.match(/\.segment\s+["'](\w+)["']/);
    if (segMatch) {
      currentSegment = segMatch[1];
    }
    const base = segmentStarts.get(currentSegment) ?? segmentStarts.get("CODE") ?? 0x8000;
    const addrMatch = line.match(/^([0-9a-fA-F]{6})r\s+/);
    if (addrMatch) {
      const rel = parseInt(addrMatch[1], 16);
      const abs = base + rel;
      const absStr = abs <= 0xffff ? abs.toString(16).toUpperCase().padStart(4, "0") : "????";
      out.push(line.replace(/^[0-9a-fA-F]{6}r/, `0x${absStr}`));
    } else {
      out.push(line);
    }
  }
  await fs.writeFile(lstPath, out.join("\n"), "utf8");
}

export async function saveCAndCompile(
  userId: number,
  cContent: Buffer,
  cCompilerExecutable: string
): Promise<string> {
  if (cContent.length === 0) {
    throw new Error("C file is empty");
  }
  const dir = userProgramDir(userId);
  await fs.mkdir(dir, { recursive: true });
  const cPath = path.join(dir, "program.c");
  const cfgPath = path.join(dir, "program.cfg");
  const binPath = path.join(dir, "program.bin");
  const lstPath = path.join(dir, "program.lst");
  const mapPath = path.join(dir, "program.map");

  await fs.writeFile(cPath, cContent);

  // Freestanding robot target: place CODE at $8000 and emit raw binary.
  const linkerCfg = [
    "FEATURES {",
    "    STARTADDRESS: default = $8000;",
    "}",
    "SYMBOLS {",
    "    __STACKSIZE__: value = $0100, type = weak;",
    "}",
    "MEMORY {",
    "    ZP:   file = \"\", start = $0002, size = $001A, type = rw, define = yes;",
    "    RAM:  file = %O,  start = %S,    size = $7E00, type = rw, define = yes;",
    "}",
    "SEGMENTS {",
    "    ZEROPAGE: load = ZP,  type = zp;",
    "    STARTUP:  load = RAM, type = ro,  optional = yes;",
    "    LOWCODE:  load = RAM, type = ro,  optional = yes;",
    "    CODE:     load = RAM, type = ro,  define = yes;",
    "    RODATA:   load = RAM, type = ro,  define = yes;",
    "    DATA:     load = RAM, type = rw,  define = yes;",
    "    BSS:      load = RAM, type = bss, define = yes;",
    "}",
    ""
  ].join("\n");
  await fs.writeFile(cfgPath, linkerCfg, "utf8");

  try {
    const startupAsmPath = path.resolve(moduleDir, "..", "cc65_startup.s");
    const myRobotDir = path.resolve(moduleDir, "..", "..", "my_robot");
    await execFileAsync(cCompilerExecutable, ["-t", "none", "-O", "-I", myRobotDir, "-C", cfgPath, "-l", lstPath, "-Wl", `-m,${mapPath}`, "-o", binPath, startupAsmPath, cPath], {
      windowsHide: true
    });
    await mergeListingWithMap(lstPath, mapPath);
  } catch (error) {
    const withStreams = error as { stderr?: string; stdout?: string; message?: string };
    const msg = (withStreams.stderr ?? withStreams.stdout ?? withStreams.message ?? "C compilation failed")
      .split(/\r?\n/)
      .find((line) => line.trim().length > 0) ?? "C compilation failed";
    throw new Error(msg.trim());
  }

  const stat = await fs.stat(binPath);
  if (stat.size <= 0 || stat.size > 65536) {
    throw new Error("compiler output invalid size");
  }
  upsertRobotProgram(userId, "c", binPath, 0x8000);
  return binPath;
}

function upsertRobotProgram(userId: number, programType: string, programPath: string, loadAddr: number): void {
  const now = new Date().toISOString();
  const user = db.prepare("SELECT username FROM users WHERE id = ?").get(userId) as { username?: string } | undefined;
  const username = user?.username ?? `user${userId}`;
  const existing = db
    .prepare("SELECT display_name, color_hex, last_upload_status FROM robots WHERE user_id = ?")
    .get(userId) as { display_name?: string; color_hex?: string; last_upload_status?: string } | undefined;
  const displayName = existing?.display_name && existing.display_name.trim().length > 0
    ? existing.display_name
    : defaultDisplayName(userId, username);
  const colorHex = existing?.color_hex && /^#[0-9a-fA-F]{6}$/.test(existing.color_hex)
    ? existing.color_hex
    : defaultColorHex(userId);
  const lastStatus = existing?.last_upload_status && existing.last_upload_status.trim().length > 0
    ? existing.last_upload_status
    : "OK!";

  db.prepare(
    `
    INSERT INTO robots (user_id, load_addr, program_type, program_path, display_name, color_hex, score, last_upload_status, last_upload_at, updated_at)
    VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
    ON CONFLICT(user_id) DO UPDATE SET
      load_addr = excluded.load_addr,
      program_type = excluded.program_type,
      program_path = excluded.program_path,
      display_name = COALESCE(NULLIF(robots.display_name, ''), excluded.display_name),
      color_hex = COALESCE(NULLIF(robots.color_hex, ''), excluded.color_hex),
      score = COALESCE(robots.score, excluded.score),
      last_upload_status = COALESCE(NULLIF(robots.last_upload_status, ''), excluded.last_upload_status),
      last_upload_at = excluded.last_upload_at,
      updated_at = excluded.updated_at
    `
  ).run(userId, loadAddr, programType, programPath, displayName, colorHex, 0, lastStatus, now, now);
}

export function getRobotProgramPath(userId: number): string | null {
  const row = db.prepare("SELECT program_path FROM robots WHERE user_id = ?").get(userId) as
    | { program_path: string }
    | undefined;
  return row?.program_path ?? null;
}

export function setUploadStatus(userId: number, status: string): void {
  db.prepare("UPDATE robots SET last_upload_status = ?, last_upload_at = ?, updated_at = ? WHERE user_id = ?").run(
    status,
    new Date().toISOString(),
    new Date().toISOString(),
    userId
  );
}

export function getRobotMeta(userId: number): RobotMeta | null {
  const row = db
    .prepare(
      `
      SELECT r.user_id, u.username, r.display_name, r.color_hex, r.score, r.last_upload_status, r.last_upload_at, r.load_addr, r.program_path, r.tiny_bot_type
      FROM robots r
      JOIN users u ON u.id = r.user_id
      WHERE r.user_id = ?
      `
    )
    .get(userId) as
    | {
        user_id: number;
        username: string;
        display_name: string | null;
        color_hex: string | null;
        score: number | null;
        last_upload_status: string | null;
        last_upload_at: string | null;
        load_addr: number;
        program_path: string;
        tiny_bot_type: string | null;
      }
    | undefined;
  if (!row) {
    return null;
  }
  const tinyBotType = parseTinyBotType(row.tiny_bot_type);
  return {
    userId: row.user_id,
    username: row.username,
    displayName: row.display_name && row.display_name.trim().length > 0
      ? row.display_name
      : defaultDisplayName(row.user_id, row.username),
    colorHex: row.color_hex && /^#[0-9a-fA-F]{6}$/.test(row.color_hex) ? row.color_hex : defaultColorHex(row.user_id),
    score: Math.max(0, row.score ?? 0),
    lastUploadStatus: row.last_upload_status && row.last_upload_status.trim().length > 0 ? row.last_upload_status : "OK!",
    lastUploadAt: row.last_upload_at,
    loadAddr: row.load_addr,
    programPath: row.program_path,
    tinyBotType
  };
}

function parseTinyBotType(val: string | null | undefined): TinyBotType {
  if (val === "DumbBot" || val === "SimpleBot" || val === "ForkBot") {
    return val;
  }
  return null;
}

export function getRobotTinyBotType(userId: number): TinyBotType {
  const row = db.prepare("SELECT tiny_bot_type FROM robots WHERE user_id = ?").get(userId) as
    | { tiny_bot_type: string | null }
    | undefined;
  return parseTinyBotType(row?.tiny_bot_type);
}

export function setRobotTinyBotType(userId: number, type: TinyBotType): void {
  db.prepare("UPDATE robots SET tiny_bot_type = ?, updated_at = ? WHERE user_id = ?").run(
    type,
    new Date().toISOString(),
    userId
  );
}

export function setRobotScore(userId: number, score: number): void {
  db.prepare("UPDATE robots SET score = ?, updated_at = ? WHERE user_id = ?").run(
    Math.max(0, Math.floor(score)),
    new Date().toISOString(),
    userId
  );
}

export function resetAllScores(): void {
  db.prepare("UPDATE robots SET score = 0, updated_at = ?").run(new Date().toISOString());
}

export type HighscoreEntry = {
  userId: number;
  username: string;
  displayName: string;
  score: number;
};

export function listHighscores(limit = 20): HighscoreEntry[] {
  const safeLimit = Math.max(1, Math.min(200, Math.floor(limit)));
  const rows = db
    .prepare(
      `
      SELECT r.user_id, u.username, r.display_name, r.score
      FROM robots r
      JOIN users u ON u.id = r.user_id
      ORDER BY r.score DESC, r.user_id ASC
      LIMIT ?
      `
    )
    .all(safeLimit) as Array<{ user_id: number; username: string; display_name: string | null; score: number | null }>;
  return rows.map((row) => ({
    userId: row.user_id,
    username: row.username,
    displayName: row.display_name && row.display_name.trim().length > 0 ? row.display_name : defaultDisplayName(row.user_id, row.username),
    score: Math.max(0, row.score ?? 0)
  }));
}

export function updateRobotMeta(userId: number, displayName: string, colorHex: string): RobotMeta | null {
  db.prepare("UPDATE robots SET display_name = ?, color_hex = ?, updated_at = ? WHERE user_id = ?").run(
    displayName,
    colorHex,
    new Date().toISOString(),
    userId
  );
  return getRobotMeta(userId);
}

export function listPersistedRobotPrograms(): PersistedRobotProgram[] {
  const rows = db
    .prepare("SELECT user_id, load_addr, program_path, tiny_bot_type, score FROM robots ORDER BY user_id ASC")
    .all() as Array<{
      user_id: number;
      load_addr: number;
      program_path: string;
      tiny_bot_type: string | null;
      score: number | null;
    }>;
  return rows.map((r) => ({
    userId: r.user_id,
    loadAddr: r.load_addr,
    programPath: r.program_path,
    tinyBotType: parseTinyBotType(r.tiny_bot_type),
    score: Math.max(0, r.score ?? 0)
  }));
}

export function listUserIds(): number[] {
  const rows = db.prepare("SELECT id FROM users ORDER BY id ASC").all() as Array<{ id: number }>;
  return rows.map((r) => r.id);
}
