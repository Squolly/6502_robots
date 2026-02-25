import cookieParser from "cookie-parser";
import express from "express";
import multer from "multer";
import { WebSocket, WebSocketServer } from "ws";
import http from "node:http";
import path from "node:path";

import { createSession, registerOrLogin, sessionToUserId } from "./auth.js";
import {
  ensureDefaultProgram,
  getRobotMeta,
  getRobotProgramPath,
  listHighscores,
  listPersistedRobotPrograms,
  listUserIds,
  resetAllScores,
  saveAsmAndAssemble,
  saveCAndCompile,
  saveBinProgram,
  setRobotScore,
  setUploadStatus,
  updateRobotMeta
} from "./storage.js";
import { SimClient } from "./simClient.js";
import { ensureMaxSize, hasExtension } from "./validation.js";

const HOST = process.env.BACKEND_HOST ?? "0.0.0.0";
const PORT = Number(process.env.BACKEND_PORT ?? 8081);
const SIM_HOST = process.env.SIM_HOST ?? "127.0.0.1";
const SIM_PORT = Number(process.env.SIM_PORT ?? 6502);
const ASSEMBLER = process.env.ASSEMBLER ?? "64tass";
const C_COMPILER = process.env.C_COMPILER ?? "cl65";

const sim = new SimClient({ host: SIM_HOST, port: SIM_PORT });
const upload = multer({ storage: multer.memoryStorage() });

type RequestWithUser = express.Request & { userId?: number };

type SnapshotRobot = {
  user_id: string;
  player_name?: string;
  robot_id: number;
  x: number;
  y: number;
  carrying: boolean;
  status: number;
  scan_busy: boolean;
  scan_side?: number;
  score?: number;
  pc: number;
  a: number;
  xreg: number;
  yreg: number;
  p: number;
  s: number;
  display_name?: string;
  color_hex?: string;
  status_history?: Array<{
    ts_ms: number;
    type: string;
    status: number;
    scan_busy: boolean;
    carrying: boolean;
  }>;
};

type SnapshotPayload = {
  ok?: boolean;
  cpu_hz?: number;
  world?: { w: number; h: number };
  items?: Array<{ x: number; y: number }>;
  robots?: SnapshotRobot[];
  scribble_render_mode?: "background" | "text";
  scribble_revision?: number;
  scribbles_full?: number[];
  scribbles_delta?: Array<{ x: number; y: number; ch: number; r: number; g: number; b: number; rev: number }>;
};

function sanitizeAssemblerError(fileName: string, raw: unknown): string {
  const base = path.basename(fileName);
  const rawMsg = typeof raw === "string" ? raw : raw instanceof Error ? raw.message : String(raw);
  const firstLine = rawMsg.split(/\r?\n/)[0] ?? "assembly failed";
  let msg = firstLine.replace(/^Error:\s*/i, "").trim();
  msg = msg.replace(/^[A-Za-z]:[\\/][^:]+:\s*/g, "");
  msg = msg.replace(/[^ -~]+/g, " ");
  if (msg.length > 180) {
    msg = `${msg.slice(0, 177)}...`;
  }
  return `${base}: ${msg || "assembly failed"}`;
}

function sanitizeCompilerError(fileName: string, raw: unknown): string {
  const base = path.basename(fileName);
  const rawMsg = typeof raw === "string" ? raw : raw instanceof Error ? raw.message : String(raw);
  const firstLine = rawMsg.split(/\r?\n/)[0] ?? "compile failed";
  let msg = firstLine.replace(/^Error:\s*/i, "").trim();
  msg = msg.replace(/^[A-Za-z]:[\\/][^:]+:\s*/g, "");
  msg = msg.replace(/[^ -~]+/g, " ");
  if (msg.length > 180) {
    msg = `${msg.slice(0, 177)}...`;
  }
  return `${base}: ${msg || "compile failed"}`;
}

function enrichSnapshotWithRobotMetadata(snap: SnapshotPayload): SnapshotPayload {
  if (!Array.isArray(snap.robots)) {
    return snap;
  }
  const robots = snap.robots.map((robot) => {
    const userId = Number(robot.user_id);
    const meta = Number.isFinite(userId) ? getRobotMeta(userId) : null;
    return {
      ...robot,
      player_name: meta?.username ?? `user ${robot.user_id}`,
      display_name: meta?.displayName ?? `Robot ${robot.user_id}`,
      color_hex: meta?.colorHex ?? "#78befa",
      score: typeof robot.score === "number" ? robot.score : (meta?.score ?? 0),
      scan_side: typeof robot.scan_side === "number" ? robot.scan_side : 7
    };
  });
  return { ...snap, robots };
}

function syncScoresFromSnapshot(snap: SnapshotPayload): void {
  if (!Array.isArray(snap.robots)) {
    return;
  }
  for (const robot of snap.robots) {
    const userId = Number(robot.user_id);
    if (!Number.isFinite(userId) || typeof robot.score !== "number") {
      continue;
    }
    setRobotScore(userId, robot.score);
  }
}

const app = express();
app.use(express.json({ limit: "2mb" }));
app.use(cookieParser());

app.use(async (req: RequestWithUser, _res, next) => {
  const userId = await sessionToUserId(req.cookies?.session_token as string | undefined);
  req.userId = userId ?? undefined;
  next();
});

app.post("/api/auth/login", async (req, res) => {
  try {
    const { username, password } = req.body as { username?: string; password?: string };
    if (!username || !password || username.length < 2 || password.length < 4) {
      res.status(400).json({ ok: false, error: "invalid username/password" });
      return;
    }

    const auth = await registerOrLogin(username, password);
    const session = await createSession(auth.userId);
    res.cookie("session_token", session, {
      httpOnly: true,
      sameSite: "lax",
      secure: false,
      maxAge: 30 * 24 * 60 * 60 * 1000
    });

    // Only add/replace robot for new users. Existing users' robots stay in their current state.
    if (auth.created) {
      const defaultBin = await ensureDefaultProgram(auth.userId);
      await sim.send({ cmd: "replace_robot", user_id: String(auth.userId), binary_path: defaultBin, load_addr: 0x8000 });
    }

    const meta = getRobotMeta(auth.userId);
    res.json({
      ok: true,
      created: auth.created,
      userId: auth.userId,
      robot: meta
        ? {
            displayName: meta.displayName,
            colorHex: meta.colorHex,
            score: meta.score,
            lastUploadStatus: meta.lastUploadStatus,
            lastUploadAt: meta.lastUploadAt
          }
        : null
    });
  } catch (error) {
    res.status(401).json({ ok: false, error: String(error) });
  }
});

function requireAuth(req: RequestWithUser, res: express.Response, next: express.NextFunction): void {
  if (!req.userId) {
    res.status(401).json({ ok: false, error: "not authenticated" });
    return;
  }
  next();
}

app.post("/api/program/bin", requireAuth, upload.single("file"), async (req: RequestWithUser, res) => {
  try {
    const file = req.file;
    if (!file) {
      res.status(400).json({ ok: false, error: "missing file" });
      return;
    }
    if (!hasExtension(file.originalname, ".bin")) {
      res.status(400).json({ ok: false, error: "expected .bin file" });
      return;
    }
    ensureMaxSize(file.size, 65536, "binary upload");
    const programPath = await saveBinProgram(req.userId!, file.buffer);
    const reply = await sim.send<{ ok: boolean; error?: string }>({
      cmd: "replace_robot",
      user_id: String(req.userId),
      binary_path: programPath,
      load_addr: 0x8000
    });
    if (!reply.ok) {
      const status = `${path.basename(file.originalname)}: ${reply.error ?? "simulation replace failed"}`;
      setUploadStatus(req.userId!, status);
      res.status(500).json({ ok: false, status, error: reply.error ?? "simulation replace failed" });
      return;
    }
    setUploadStatus(req.userId!, "OK!");
    res.json({ ok: true, path: programPath, status: "OK!" });
  } catch (error) {
    const status = `${path.basename(req.file?.originalname ?? "program.bin")}: ${error instanceof Error ? error.message : String(error)}`;
    if (req.userId) {
      setUploadStatus(req.userId, status);
    }
    res.status(400).json({ ok: false, status, error: status });
  }
});

app.post("/api/program/asm", requireAuth, upload.single("file"), async (req: RequestWithUser, res) => {
  try {
    const file = req.file;
    if (!file) {
      res.status(400).json({ ok: false, error: "missing file" });
      return;
    }
    if (!hasExtension(file.originalname, ".asm")) {
      res.status(400).json({ ok: false, error: "expected .asm file" });
      return;
    }
    ensureMaxSize(file.size, 512 * 1024, "asm upload");
    const programPath = await saveAsmAndAssemble(req.userId!, file.buffer, ASSEMBLER);
    const reply = await sim.send<{ ok: boolean; error?: string }>({
      cmd: "replace_robot",
      user_id: String(req.userId),
      binary_path: programPath,
      load_addr: 0x8000
    });
    if (!reply.ok) {
      const status = `${path.basename(file.originalname)}: ${reply.error ?? "simulation replace failed"}`;
      setUploadStatus(req.userId!, status);
      res.status(500).json({ ok: false, status, error: reply.error ?? "simulation replace failed" });
      return;
    }
    setUploadStatus(req.userId!, "OK!");
    res.json({ ok: true, path: programPath, status: "OK!" });
  } catch (error) {
    const status = sanitizeAssemblerError(req.file?.originalname ?? "program.asm", error);
    if (req.userId) {
      setUploadStatus(req.userId, status);
    }
    res.status(400).json({ ok: false, status, error: status });
  }
});

app.post("/api/program/c", requireAuth, upload.single("file"), async (req: RequestWithUser, res) => {
  try {
    const file = req.file;
    if (!file) {
      res.status(400).json({ ok: false, error: "missing file" });
      return;
    }
    if (!hasExtension(file.originalname, ".c")) {
      res.status(400).json({ ok: false, error: "expected .c file" });
      return;
    }
    ensureMaxSize(file.size, 512 * 1024, "C upload");
    const programPath = await saveCAndCompile(req.userId!, file.buffer, C_COMPILER);
    const reply = await sim.send<{ ok: boolean; error?: string }>({
      cmd: "replace_robot",
      user_id: String(req.userId),
      binary_path: programPath,
      load_addr: 0x8000
    });
    if (!reply.ok) {
      const status = `${path.basename(file.originalname)}: ${reply.error ?? "simulation replace failed"}`;
      setUploadStatus(req.userId!, status);
      res.status(500).json({ ok: false, status, error: reply.error ?? "simulation replace failed" });
      return;
    }
    setUploadStatus(req.userId!, "OK!");
    res.json({ ok: true, path: programPath, status: "OK!" });
  } catch (error) {
    const status = sanitizeCompilerError(req.file?.originalname ?? "program.c", error);
    if (req.userId) {
      setUploadStatus(req.userId, status);
    }
    res.status(400).json({ ok: false, status, error: status });
  }
});

app.get("/api/robot/me", requireAuth, (req: RequestWithUser, res) => {
  const meta = getRobotMeta(req.userId!);
  if (!meta) {
    res.status(404).json({ ok: false, error: "robot metadata not found" });
    return;
  }
  res.json({
    ok: true,
    userId: meta.userId,
    username: meta.username,
    displayName: meta.displayName,
    colorHex: meta.colorHex,
    score: meta.score,
    lastUploadStatus: meta.lastUploadStatus,
    lastUploadAt: meta.lastUploadAt
  });
});

app.patch("/api/robot/me", requireAuth, (req: RequestWithUser, res) => {
  const body = req.body as { displayName?: string; colorHex?: string };
  const displayName = (body.displayName ?? "").trim();
  const colorHex = (body.colorHex ?? "").trim();
  if (displayName.length < 1 || displayName.length > 32) {
    res.status(400).json({ ok: false, error: "displayName must be 1..32 chars" });
    return;
  }
  if (!/^#[0-9a-fA-F]{6}$/.test(colorHex)) {
    res.status(400).json({ ok: false, error: "colorHex must be #RRGGBB" });
    return;
  }
  const updated = updateRobotMeta(req.userId!, displayName, colorHex);
  if (!updated) {
    res.status(404).json({ ok: false, error: "robot metadata not found" });
    return;
  }
  res.json({
    ok: true,
    displayName: updated.displayName,
    colorHex: updated.colorHex,
    score: updated.score,
    lastUploadStatus: updated.lastUploadStatus,
    lastUploadAt: updated.lastUploadAt
  });
});

app.get("/api/highscores", (_req, res) => {
  const limitRaw = Number((_req.query.limit as string | undefined) ?? 20);
  const highscores = listHighscores(Number.isFinite(limitRaw) ? limitRaw : 20);
  res.json({ ok: true, highscores });
});

app.post("/api/admin/reset-scores", requireAuth, async (_req, res) => {
  try {
    const reply = await sim.send<{ ok: boolean; error?: string }>({ cmd: "reset_scores" });
    if (!reply.ok) {
      res.status(500).json({ ok: false, error: reply.error ?? "failed to reset simulation scores" });
      return;
    }
    resetAllScores();
    res.json({ ok: true });
  } catch (error) {
    res.status(500).json({ ok: false, error: String(error) });
  }
});

app.get("/api/snapshot", async (_req, res) => {
  try {
    const snap = (await sim.send({ cmd: "snapshot" })) as SnapshotPayload;
    syncScoresFromSnapshot(snap);
    const enriched = enrichSnapshotWithRobotMetadata(snap);
    res.json(enriched);
  } catch (error) {
    res.status(500).json({ ok: false, error: String(error) });
  }
});

app.get("/api/memory/:robotId", async (req, res) => {
  try {
    const robotId = Number(req.params.robotId);
    const mem = await sim.send({ cmd: "memory", robot_id: robotId });
    res.json(mem);
  } catch (error) {
    res.status(500).json({ ok: false, error: String(error) });
  }
});

app.use("/", express.static("frontend/dist"));

const httpServer = http.createServer(app);
const wss = new WebSocketServer({ server: httpServer, path: "/ws" });
const wsLastScribbleRevision = new WeakMap<WebSocket, number>();

wss.on("connection", (socket) => {
  wsLastScribbleRevision.delete(socket);
  socket.on("close", () => {
    wsLastScribbleRevision.delete(socket);
  });
});

async function restoreRobotsFromPersistence(): Promise<boolean> {
  // Set sim CPU to 1000 Hz on startup
  await sim.send({ cmd: "set_cpu_hz", cpu_hz: 1000 });

  // Ensure all users have a robot (create default program for users without one)
  for (const userId of listUserIds()) {
    if (!getRobotProgramPath(userId)) {
      await ensureDefaultProgram(userId);
    }
  }

  const persisted = listPersistedRobotPrograms();
  if (persisted.length === 0) {
    return true;
  }

  for (const robot of persisted) {
    const reply = await sim.send<{ ok: boolean; error?: string }>({
      cmd: "replace_robot",
      user_id: String(robot.userId),
      binary_path: robot.programPath,
      load_addr: robot.loadAddr
    });
    if (!reply.ok) {
      throw new Error(reply.error ?? "replace_robot failed");
    }
  }
  return true;
}

setInterval(async () => {
  for (const client of wss.clients) {
    if (client.readyState === client.OPEN) {
      const lastRevision = wsLastScribbleRevision.get(client);
      const request =
        typeof lastRevision === "number"
          ? { cmd: "snapshot", scribbles_full: 0, scribble_since: lastRevision }
          : { cmd: "snapshot", scribbles_full: 1 };
      try {
        const snap = (await sim.send(request)) as SnapshotPayload;
        syncScoresFromSnapshot(snap);
        const revision = typeof snap.scribble_revision === "number" ? snap.scribble_revision : lastRevision ?? 0;
        wsLastScribbleRevision.set(client, revision);
        client.send(JSON.stringify(enrichSnapshotWithRobotMetadata(snap)));
      } catch {
        // Ignore per-client snapshot errors and try again on next tick.
      }
    }
  }
}, 100);

httpServer.listen(PORT, HOST, () => {
  // eslint-disable-next-line no-console
  console.log(`[backend] listening at http://${HOST}:${PORT}`);

  let attempts = 0;
  const maxAttempts = 40;
  const retryMs = 3000;

  function tryRestore(): void {
    attempts += 1;
    void restoreRobotsFromPersistence()
      .then(() => {
        // eslint-disable-next-line no-console
        console.log("[backend] restored persisted robots to simulation.");
        if (timer) clearInterval(timer);
      })
      .catch((err) => {
        if (attempts >= maxAttempts) {
          // eslint-disable-next-line no-console
          console.error(`[backend] robot restore failed after ${attempts} attempts: ${String(err)}`);
          if (timer) clearInterval(timer);
          return;
        }
        // eslint-disable-next-line no-console
        console.warn(`[backend] restore attempt ${attempts}/${maxAttempts} failed, retrying...`);
      });
  }

  let timer: ReturnType<typeof setInterval> | null = null;
  tryRestore(); // Run immediately
  timer = setInterval(tryRestore, retryMs);
});
