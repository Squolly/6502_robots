import { useEffect, useMemo, useRef, useState } from "react";

import forestTilesUrl from "../tiles/ForestTiles.png";

type TinyBotSlot = { bot_id: number; type: "DumbBot" | "SimpleBot" | "ForkBot" | "TinyRobot"; state: "Contained" | "Deployed" | "PickedUp" };

type RobotSnap = {
  user_id?: string;
  player_name?: string;
  robot_id: number;
  owner_id?: number;
  bot_id?: number;
  is_tiny?: boolean;
  has_tiny_bot?: boolean;
  tiny_bot_type?: "DumbBot" | "SimpleBot" | "ForkBot";
  tiny_bots?: TinyBotSlot[];
  x: number;
  y: number;
  carrying: boolean;
  solar_panel_deployed?: boolean;
  sleeping?: boolean;
  status: number;
  battery?: number;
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

type Snapshot = {
  world: { w: number; h: number };
  items: Array<{ x: number; y: number }>;
  robots: RobotSnap[];
  cpu_hz: number;
  daylight?: number;
  time_of_day?: number;  // 0-24h simulated clock
  days_elapsed?: number;
  scribble_render_mode?: "background" | "text";
  scribble_revision?: number;
  scribbles_full?: number[];
  scribbles_delta?: Array<{ x: number; y: number; ch: number; r: number; g: number; b: number; rev: number }>;
};

function makeEmptyScribbleBuffer(world: { w: number; h: number }): number[] {
  const size = Math.max(0, world.w * world.h * 4);
  return new Array<number>(size).fill(0);
}

function mergeSnapshotWithScribbles(prev: Snapshot | null, next: Snapshot): Snapshot {
  const width = next.world.w;
  const height = next.world.h;
  let full = Array.isArray(next.scribbles_full) ? [...next.scribbles_full] : null;
  if (!full) {
    if (prev && prev.world.w === width && prev.world.h === height && Array.isArray(prev.scribbles_full)) {
      full = [...prev.scribbles_full];
    } else {
      full = makeEmptyScribbleBuffer(next.world);
    }
  }

  if (Array.isArray(next.scribbles_delta) && next.scribbles_delta.length > 0) {
    for (const delta of next.scribbles_delta) {
      if (delta.x < 0 || delta.y < 0 || delta.x >= width || delta.y >= height) {
        continue;
      }
      const idx = (delta.y * width + delta.x) * 4;
      full[idx] = delta.ch & 0xff;
      full[idx + 1] = delta.r & 0xff;
      full[idx + 2] = delta.g & 0xff;
      full[idx + 3] = delta.b & 0xff;
    }
  }

  return { ...next, scribbles_full: full };
}

type MemoryResp = {
  ok: boolean;
  robot_id: number;
  memory: number[];
  trail: number[];
};

type TinyBotType = "DumbBot" | "SimpleBot" | "ForkBot" | null;

type MyRobotMeta = {
  userId: number;
  username: string;
  displayName: string;
  colorHex: string;
  score: number;
  lastUploadStatus: string;
  lastUploadAt: string | null;
  tinyBotType?: TinyBotType;
};

type HighscoreEntry = {
  userId: number;
  username: string;
  displayName: string;
  score: number;
};

function debugWindowValues(memory: number[] | null | undefined): number[] {
  if (!memory || memory.length < 0xFF50) {
    return [];
  }
  const values: number[] = [];
  for (let addr = 0xFF40; addr <= 0xFF4F; addr += 1) {
    values.push(memory[addr] ?? 0);
  }
  return values;
}

function downloadMemoryHexDump(memory: number[], robotId: number): void {
  const lines: string[] = [];
  for (let addr = 0; addr < 65536; addr += 16) {
    const addrStr = addr.toString(16).toUpperCase().padStart(4, "0");
    const bytes = Array.from({ length: 16 }, (_, i) => {
      const b = memory[addr + i] ?? 0;
      return (b & 0xff).toString(16).toUpperCase().padStart(2, "0");
    });
    lines.push(
      `${addrStr}   ${bytes.slice(0, 8).join(" ")}   ${bytes.slice(8, 16).join(" ")}`
    );
  }
  const blob = new Blob([lines.join("\n")], { type: "text/plain" });
  const url = URL.createObjectURL(blob);
  const a = document.createElement("a");
  a.href = url;
  a.download = `robot_${robotId}_memory.txt`;
  a.click();
  URL.revokeObjectURL(url);
}

function jet(value: number): string {
  const x = value / 255;
  const clamp = (v: number) => Math.max(0, Math.min(1, v));
  const r = clamp(1.5 - Math.abs(4 * x - 3));
  const g = clamp(1.5 - Math.abs(4 * x - 2));
  const b = clamp(1.5 - Math.abs(4 * x - 1));
  return `rgb(${Math.floor(r * 255)} ${Math.floor(g * 255)} ${Math.floor(b * 255)})`;
}

export function App() {
  const maxWorldZoom = 20;
  const scanOverlayLingerMs = 700;
  const fallbackSnapshot = useMemo<Snapshot>(
    () => ({ world: { w: 256, h: 256 }, items: [], robots: [], cpu_hz: 0, scribbles_full: makeEmptyScribbleBuffer({ w: 256, h: 256 }) }),
    []
  );
  const [username, setUsername] = useState("");
  const [password, setPassword] = useState("");
  const [currentUserId, setCurrentUserId] = useState<number | null>(null);
  const [loggedIn, setLoggedIn] = useState(false);
  const [snapshot, setSnapshot] = useState<Snapshot | null>(null);
  const [wsConnected, setWsConnected] = useState(false);
  const [apiReachable, setApiReachable] = useState(true);
  const [activeRobotId, setActiveRobotId] = useState<number | null>(null);
  const [hoveredRobotId, setHoveredRobotId] = useState<number | null>(null);
  const [followActive, setFollowActive] = useState(false);
  const [worldZoom, setWorldZoom] = useState(1);
  const [cameraPan, setCameraPan] = useState({ x: 0, y: 0 });
  const [memory, setMemory] = useState<MemoryResp | null>(null);
  const [myMeta, setMyMeta] = useState<MyRobotMeta | null>(null);
  const [editName, setEditName] = useState("");
  const [editColor, setEditColor] = useState("#78befa");
  const [saveMetaStatus, setSaveMetaStatus] = useState<"idle" | "saving" | "saved">("idle");
  const [saveMetaSavedAt, setSaveMetaSavedAt] = useState<Date | null>(null);
  const [error, setError] = useState<string>("");
  const [highscores, setHighscores] = useState<HighscoreEntry[]>([]);
  const [debugMode, setDebugMode] = useState(false);
  const [showForestTiles, setShowForestTiles] = useState(false);
  const [forestTilesImg, setForestTilesImg] = useState<HTMLImageElement | null>(null);
  const worldRef = useRef<HTMLCanvasElement | null>(null);

  useEffect(() => {
    const img = new Image();
    img.onload = () => setForestTilesImg(img);
    img.src = forestTilesUrl;
  }, []);
  const dragRef = useRef<{ dragging: boolean; moved: boolean }>({ dragging: false, moved: false });

  async function refreshMyRobotMeta(): Promise<void> {
    const res = await fetch("/api/robot/me");
    if (!res.ok) {
      return;
    }
    const data = (await res.json()) as { ok: boolean } & MyRobotMeta;
    if (!data.ok) {
      return;
    }
    setMyMeta(data);
    setEditName(data.displayName);
    setEditColor(data.colorHex);
    if (currentUserId == null) {
      setCurrentUserId(data.userId);
    }
  }

  async function refreshHighscores(): Promise<void> {
    const res = await fetch("/api/highscores?limit=20");
    if (!res.ok) {
      return;
    }
    const data = (await res.json()) as { ok: boolean; highscores?: HighscoreEntry[] };
    if (!data.ok || !Array.isArray(data.highscores)) {
      return;
    }
    setHighscores(data.highscores);
  }

  useEffect(() => {
    const ws = new WebSocket(`ws://${window.location.host}/ws`);
    ws.onopen = () => setWsConnected(true);
    ws.onmessage = (ev) => {
      const next = JSON.parse(ev.data) as Snapshot;
      setSnapshot((prev) => mergeSnapshotWithScribbles(prev, next));
    };
    ws.onerror = () => setWsConnected(false);
    ws.onclose = () => setWsConnected(false);
    return () => ws.close();
  }, []);

  useEffect(() => {
    const timer = window.setInterval(() => {
      void fetch("/api/snapshot")
        .then((r) => (r.ok ? r.json() : Promise.reject(new Error("snapshot unavailable"))))
        .then((snap: Snapshot) => {
          setApiReachable(true);
          setSnapshot((prev) => mergeSnapshotWithScribbles(prev, snap));
        })
        .catch(() => {
          setApiReachable(false);
        });
    }, 1000);
    return () => window.clearInterval(timer);
  }, []);

  useEffect(() => {
    void refreshHighscores();
    const timer = window.setInterval(() => {
      void refreshHighscores();
    }, 2000);
    return () => window.clearInterval(timer);
  }, []);

  useEffect(() => {
    if (activeRobotId == null) {
      setMemory(null);
      return;
    }

    const refreshMemory = () => {
      void fetch(`/api/memory/${activeRobotId}`)
        .then((r) => r.json())
        .then((m: MemoryResp) => setMemory(m))
        .catch(() => {});
    };

    refreshMemory();
    const timer = window.setInterval(refreshMemory, 150);
    return () => window.clearInterval(timer);
  }, [activeRobotId]);

  useEffect(() => {
    if (!loggedIn) {
      return;
    }
    void refreshMyRobotMeta();
    const timer = window.setInterval(() => void refreshMyRobotMeta(), 2000);
    return () => window.clearInterval(timer);
  }, [loggedIn]);

  const worldCanvasSize = useMemo(() => ({ w: 960, h: 640 }), []);

  useEffect(() => {
    const onKey = (ev: KeyboardEvent) => {
      const panStep = 40;
      if (ev.key === "+" || ev.key === "=") {
        setWorldZoom((z) => Math.min(maxWorldZoom, z * 1.15));
      } else if (ev.key === "-") {
        setWorldZoom((z) => Math.max(0.3, z / 1.15));
      } else if ((ev.key === "f" || ev.key === "F") && activeRobotId != null) {
        setFollowActive((f) => !f);
      } else if (ev.key === "a" || ev.key === "A" || ev.key === "ArrowLeft") {
        setFollowActive(false);
        setCameraPan((p) => ({ x: p.x + panStep, y: p.y }));
      } else if (ev.key === "d" || ev.key === "D" || ev.key === "ArrowRight") {
        setFollowActive(false);
        setCameraPan((p) => ({ x: p.x - panStep, y: p.y }));
      } else if (ev.key === "w" || ev.key === "W" || ev.key === "ArrowUp") {
        setFollowActive(false);
        setCameraPan((p) => ({ x: p.x, y: p.y + panStep }));
      } else if (ev.key === "s" || ev.key === "S" || ev.key === "ArrowDown") {
        setFollowActive(false);
        setCameraPan((p) => ({ x: p.x, y: p.y - panStep }));
      }
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [activeRobotId]);

  useEffect(() => {
    const canvas = worldRef.current;
    const snap = snapshot ?? fallbackSnapshot;
    if (!canvas) {
      return;
    }
    const ctx = canvas.getContext("2d");
    if (!ctx) {
      return;
    }
    const fitTile = Math.floor(Math.min(worldCanvasSize.w / snap.world.w, worldCanvasSize.h / snap.world.h));
    const tile = Math.max(4, Math.floor(fitTile * worldZoom));
    const worldPxW = snap.world.w * tile;
    const worldPxH = snap.world.h * tile;

    let offsetX = cameraPan.x;
    let offsetY = cameraPan.y;
    if (followActive && activeRobotId != null) {
      const followed = snap.robots.find((r) => r.robot_id === activeRobotId);
      if (followed) {
        offsetX = worldCanvasSize.w * 0.5 - (followed.x * tile + tile / 2);
        offsetY = worldCanvasSize.h * 0.5 - (followed.y * tile + tile / 2);
      }
    }
    if (worldPxW <= worldCanvasSize.w) {
      offsetX = (worldCanvasSize.w - worldPxW) / 2;
    } else {
      offsetX = Math.min(0, Math.max(worldCanvasSize.w - worldPxW, offsetX));
    }
    if (worldPxH <= worldCanvasSize.h) {
      offsetY = (worldCanvasSize.h - worldPxH) / 2;
    } else {
      offsetY = Math.min(0, Math.max(worldCanvasSize.h - worldPxH, offsetY));
    }
    if (!followActive) {
      setCameraPan((prev) => {
        if (Math.abs(prev.x - offsetX) < 0.001 && Math.abs(prev.y - offsetY) < 0.001) {
          return prev;
        }
        return { x: offsetX, y: offsetY };
      });
    }
    const lightLevel = (snap.daylight ?? 255) / 255;
    const lightRadiusTiles = 5;
    const tileBrightness = (gx: number, gy: number): number => {
      let robotFactor = 0;
      for (const robot of snap.robots) {
        if (robot.sleeping) continue;
        if ((robot.battery ?? 0) <= 0) continue;
        const dx = gx + 0.5 - robot.x;
        const dy = gy + 0.5 - robot.y;
        const d = Math.sqrt(dx * dx + dy * dy);
        const f = Math.max(0, 1 - d / lightRadiusTiles);
        if (f > robotFactor) robotFactor = f;
      }
      return Math.min(1, lightLevel + (1 - lightLevel) * robotFactor);
    };
    const itemBrightness = (gx: number, gy: number): number => tileBrightness(gx, gy);
    const skipThreshold = 0.01;
    const bgR = Math.round(16 * lightLevel);
    const bgG = Math.round(18 * lightLevel);
    const bgB = Math.round(26 * lightLevel);

    ctx.fillStyle = `rgb(${bgR}, ${bgG}, ${bgB})`;
    ctx.fillRect(0, 0, canvas.width, canvas.height);
    ctx.strokeStyle = "rgb(36 44 58)";
    const tileCols = 6;
    const tileRows = 6;
    const srcTileW = forestTilesImg ? forestTilesImg.width / tileCols : 0;
    const srcTileH = forestTilesImg ? forestTilesImg.height / tileRows : 0;
    const tileIndexFor = (gx: number, gy: number): number => {
      let h = (gx * 374761393 + gy * 668265263) >>> 0;
      h = (h ^ (h >>> 13)) * 1274126177;
      return ((h ^ (h >>> 16)) >>> 0) % 3;
    };
    for (let y = 0; y < snap.world.h; y += 1) {
      for (let x = 0; x < snap.world.w; x += 1) {
        const tileBright = tileBrightness(x, y);
        if (tileBright <= skipThreshold) continue;
        const dx = offsetX + x * tile;
        const dy = offsetY + y * tile;
        if (showForestTiles && forestTilesImg && srcTileW > 0 && srcTileH > 0) {
          const tileIndex = tileIndexFor(x, y);
          const sx = tileIndex * srcTileW;
          const sy = 0;
          ctx.globalAlpha = tileBright;
          ctx.drawImage(forestTilesImg, sx, sy, srcTileW, srcTileH, dx, dy, tile, tile);
          ctx.globalAlpha = 1;
          if (y === 0 && x < 5) {
            ctx.fillStyle = `rgba(70, 210, 120, ${0.25 * tileBright})`;
            ctx.fillRect(dx, dy, tile, tile);
          }
        } else {
          if (y === 0 && x < 5) {
            ctx.fillStyle = `rgba(70, 210, 120, ${0.25 * tileBright})`;
            ctx.fillRect(dx, dy, tile, tile);
          }
        }
        ctx.strokeStyle = `rgba(36, 44, 58, ${tileBright})`;
        ctx.strokeRect(dx, dy, tile, tile);
      }
    }
    const scribbles = snap.scribbles_full;
    const scribbleRenderMode = snap.scribble_render_mode === "text" ? "text" : "background";
    if (Array.isArray(scribbles) && scribbles.length >= snap.world.w * snap.world.h * 4) {
      const fontPx = Math.max(8, Math.floor(tile * 0.75));
      ctx.font = `${fontPx}px Consolas, monospace`;
      ctx.textAlign = "center";
      ctx.textBaseline = "middle";
      for (let y = 0; y < snap.world.h; y += 1) {
        for (let x = 0; x < snap.world.w; x += 1) {
          const tileBright = tileBrightness(x, y);
          if (tileBright <= skipThreshold) continue;
          const idx = (y * snap.world.w + x) * 4;
          const ch = scribbles[idx] ?? 0;
          const r = scribbles[idx + 1] ?? 0;
          const g = scribbles[idx + 2] ?? 0;
          const b = scribbles[idx + 3] ?? 0;
          if (ch === 0 && r === 0 && g === 0 && b === 0) {
            continue;
          }
          const px = offsetX + x * tile;
          const py = offsetY + y * tile;
          if (scribbleRenderMode === "background") {
            ctx.fillStyle = `rgba(${r}, ${g}, ${b}, ${0.35 * tileBright})`;
            ctx.fillRect(px, py, tile, tile);
          }
          if (ch >= 32) {
            ctx.fillStyle = scribbleRenderMode === "text"
              ? `rgba(${r}, ${g}, ${b}, ${tileBright})`
              : `rgba(245, 247, 252, ${tileBright})`;
            ctx.fillText(String.fromCharCode(ch), px + tile / 2, py + tile / 2);
          }
        }
      }
      ctx.textAlign = "start";
      ctx.textBaseline = "alphabetic";
    }

    ctx.fillStyle = "rgb(245 206 78)";
    for (const item of snap.items) {
      const itemBright = itemBrightness(item.x, item.y);
      if (itemBright <= skipThreshold) continue;
      ctx.globalAlpha = itemBright;
      ctx.beginPath();
      ctx.arc(offsetX + item.x * tile + tile / 2, offsetY + item.y * tile + tile / 2, Math.max(2, tile / 5), 0, Math.PI * 2);
      ctx.fill();
      ctx.globalAlpha = 1;
    }

    const nowMs = Date.now();
    const shouldShowScanOverlay = (robot: RobotSnap): boolean => {
      if (robot.scan_busy) {
        return true;
      }
      const history = robot.status_history;
      if (!history || history.length === 0) {
        return false;
      }
      for (let i = history.length - 1; i >= 0; i -= 1) {
        const ev = history[i];
        if (ev.type === "scan_end" || ev.type === "scan_start") {
          return nowMs - ev.ts_ms <= scanOverlayLingerMs;
        }
      }
      return false;
    };
    const robotUiStatus = (robot: RobotSnap): string => {
      if (robot.sleeping) {
        return "sleeping";
      }
      if (robot.scan_busy) {
        return "scanning";
      }
      const history = robot.status_history;
      if (history && history.length > 0) {
        for (let i = history.length - 1; i >= 0; i -= 1) {
          const ev = history[i];
          if (ev.type === "scan_end") {
            const age = nowMs - ev.ts_ms;
            if (age >= 0 && age <= scanOverlayLingerMs) {
              return `scan done ${Math.max(0, Math.ceil((scanOverlayLingerMs - age) / 100) / 10)}s`;
            }
            break;
          }
        }
      }
      if (robot.carrying) {
        return "carrying";
      }
      return "idle";
    };

    ctx.globalAlpha = 1;
    // First pass: draw all glows behind robots (gradient, alpha)
    if (lightLevel < 0.5) {
      for (const robot of snap.robots) {
        if (robot.sleeping) continue;
        if ((robot.battery ?? 0) <= 0) continue;
        const isTiny = robot.is_tiny === true;
        const body = isTiny ? Math.max(3, Math.floor(tile * 0.6)) : Math.max(4, tile - 6);
        const cx = offsetX + robot.x * tile + tile / 2;
        const cy = offsetY + robot.y * tile + tile / 2;
        const base = robot.color_hex && /^#[0-9a-fA-F]{6}$/.test(robot.color_hex)
          ? robot.color_hex
          : isTiny ? "#5a9fd4" : "#78befa";
        const glowRadius = body + tile;
        const grad = ctx.createRadialGradient(cx, cy, 0, cx, cy, glowRadius);
        const rgb = base.match(/^#([0-9a-fA-F]{2})([0-9a-fA-F]{2})([0-9a-fA-F]{2})$/);
        const rr = rgb ? parseInt(rgb[1], 16) : 120;
        const gg = rgb ? parseInt(rgb[2], 16) : 190;
        const bb = rgb ? parseInt(rgb[3], 16) : 250;
        grad.addColorStop(0, `rgba(${rr}, ${gg}, ${bb}, 0.6)`);
        grad.addColorStop(0.5, `rgba(${rr}, ${gg}, ${bb}, 0.2)`);
        grad.addColorStop(1, `rgba(${rr}, ${gg}, ${bb}, 0)`);
        ctx.fillStyle = grad;
        ctx.beginPath();
        ctx.arc(cx, cy, glowRadius, 0, Math.PI * 2);
        ctx.fill();
      }
    }
    // Second pass: draw robot bodies
    for (const robot of snap.robots) {
      const isTiny = robot.is_tiny === true;
      const body = isTiny ? Math.max(3, Math.floor(tile * 0.6)) : Math.max(4, tile - 6);
      const px = offsetX + robot.x * tile + (tile - body) / 2;
      const py = offsetY + robot.y * tile + (tile - body) / 2;
      const cx = offsetX + robot.x * tile + tile / 2;
      const cy = offsetY + robot.y * tile + tile / 2;
      const base = robot.color_hex && /^#[0-9a-fA-F]{6}$/.test(robot.color_hex)
        ? robot.color_hex
        : isTiny
          ? "#5a9fd4"
          : "#78befa";
      const m = base.match(/^#([0-9a-fA-F]{2})([0-9a-fA-F]{2})([0-9a-fA-F]{2})$/);
      const r = m ? parseInt(m[1], 16) : 120;
      const g = m ? parseInt(m[2], 16) : 190;
      const b = m ? parseInt(m[3], 16) : 250;
      const robotBright = tileBrightness(robot.x, robot.y);
      ctx.fillStyle = `rgb(${Math.floor(r * robotBright)}, ${Math.floor(g * robotBright)}, ${Math.floor(b * robotBright)})`;
      ctx.fillRect(px, py, body, body);
      if (robot.robot_id === activeRobotId) {
        ctx.strokeStyle = "#22cc44";
        ctx.lineWidth = 2;
        ctx.strokeRect(px - 1, py - 1, body + 2, body + 2);
        ctx.lineWidth = 1;
      }
      if (robot.carrying) {
        ctx.fillStyle = "rgb(255 225 120)";
        ctx.beginPath();
        ctx.arc(px + body - 4, py + 4, 4, 0, Math.PI * 2);
        ctx.fill();
      }
      if (!isTiny && robot.tiny_bots && robot.tiny_bots.length > 0) {
        const count = robot.tiny_bots.length;
        const sq = Math.max(2, Math.floor(body * 0.18));
        const gap = 1;
        ctx.fillStyle = "#000";
        for (let i = 0; i < count; i++) {
          const sqX = px + 2 + i * (sq + gap);
          const sqY = py + body - sq - 2;
          ctx.fillRect(sqX, sqY, sq, sq);
        }
      } else if (!isTiny && robot.tiny_bot_type) {
        const count = robot.tiny_bot_type === "DumbBot" ? 1 : robot.tiny_bot_type === "SimpleBot" ? 2 : 3;
        const sq = Math.max(2, Math.floor(body * 0.18));
        const gap = 1;
        ctx.fillStyle = "#000";
        for (let i = 0; i < count; i++) {
          const sqX = px + 2 + i * (sq + gap);
          const sqY = py + body - sq - 2;
          ctx.fillRect(sqX, sqY, sq, sq);
        }
      }
      // Battery bar (green→yellow→red, transparent background)
      {
        const battery = robot.battery ?? 10000;
        const barW = 3;
        const barH = body;
        const barX = px + body + 2;
        const barY = py;
        const pct = battery / 65535;
        const fillH = Math.floor(barH * pct);
        if (fillH > 0) {
          let r: number;
          let g: number;
          if (pct >= 0.5) {
            const t = (pct - 0.5) * 2;
            r = Math.floor(255 * (1 - t));
            g = 255;
          } else {
            const t = pct * 2;
            r = 255;
            g = Math.floor(255 * t);
          }
          ctx.fillStyle = `rgb(${r}, ${g}, 0)`;
          ctx.fillRect(barX, barY + (barH - fillH), barW, fillH);
        }
      }
      // Solar panel indicator (black square with blue # on robot)
      if (robot.solar_panel_deployed) {
        const sq = Math.max(6, Math.floor(tile * 0.5));
        const sqX = offsetX + robot.x * tile + (tile - sq) / 2;
        const sqY = offsetY + robot.y * tile + (tile - sq) / 2;
        ctx.fillStyle = "rgb(20 20 25)";
        ctx.fillRect(sqX, sqY, sq, sq);
        ctx.strokeStyle = "rgb(60 80 120)";
        ctx.strokeRect(sqX, sqY, sq, sq);
        ctx.fillStyle = "rgb(80 140 220)";
        ctx.font = `${Math.max(8, Math.floor(sq * 0.8))}px Segoe UI`;
        ctx.textAlign = "center";
        ctx.textBaseline = "middle";
        ctx.fillText("#", sqX + sq / 2, sqY + sq / 2);
        ctx.textAlign = "left";
        ctx.textBaseline = "alphabetic";
      } else if (robot.sleeping) {
        ctx.fillStyle = "rgb(50 90 160)";
        ctx.font = `${Math.max(8, Math.floor(tile * 0.5))}px Segoe UI`;
        ctx.textAlign = "center";
        ctx.textBaseline = "middle";
        ctx.fillText("Zz", cx, cy);
        ctx.textAlign = "left";
        ctx.textBaseline = "alphabetic";
      }
      if (shouldShowScanOverlay(robot)) {
        const side = Math.max(1, Math.min(16, robot.scan_side ?? 7));
        const minOff = -Math.floor(side / 2);
        ctx.fillStyle = "rgba(255, 160, 0, 0.20)";
        const sx = offsetX + (robot.x + minOff) * tile;
        const sy = offsetY + (robot.y + minOff) * tile;
        ctx.fillRect(sx, sy, tile * side, tile * side);
      }
      const label = robot.display_name?.trim().length
        ? robot.display_name
        : isTiny
          ? `Tiny(R${robot.owner_id ?? "?"})`
          : `R${robot.robot_id}`;
      ctx.font = "12px Segoe UI";
      const tw = ctx.measureText(label).width;
      const tx = px + body * 0.5 - tw * 0.5;
      const labelBelow = robot.y === 0;
      const rectY = labelBelow ? py + body + 2 : py - 17;
      const ty = labelBelow ? py + body + 16 : py - 6;
      ctx.fillStyle = "rgba(0 0 0 / 0.55)";
      ctx.fillRect(tx - 4, rectY, tw + 8, 14);
      ctx.fillStyle = "rgb(232 236 246)";
      ctx.fillText(label, tx, ty);
      ctx.globalAlpha = 1;
    }


    if (hoveredRobotId != null) {
      const hovered = snap.robots.find((r) => r.robot_id === hoveredRobotId);
      if (hovered) {
        const px = offsetX + hovered.x * tile + tile + 6;
        const py = offsetY + hovered.y * tile - 4;
        const title = hovered.display_name?.trim().length ? hovered.display_name : `R${hovered.robot_id}`;
        const status = `status: ${robotUiStatus(hovered)}`;
        ctx.font = "12px Segoe UI";
        const w = Math.max(ctx.measureText(title).width, ctx.measureText(status).width) + 12;
        const h = 30;
        ctx.fillStyle = "rgba(12 14 22 / 0.9)";
        ctx.fillRect(px, py, w, h);
        ctx.strokeStyle = "rgba(120 130 160 / 0.8)";
        ctx.strokeRect(px, py, w, h);
        ctx.fillStyle = "rgb(236 240 250)";
        ctx.fillText(title, px + 6, py + 12);
        ctx.fillStyle = "rgb(184 191 214)";
        ctx.fillText(status, px + 6, py + 25);
      }
    }
  }, [
    snapshot,
    activeRobotId,
    hoveredRobotId,
    followActive,
    cameraPan.x,
    cameraPan.y,
    worldZoom,
    scanOverlayLingerMs,
    worldCanvasSize.h,
    worldCanvasSize.w,
    fallbackSnapshot,
    forestTilesImg,
    showForestTiles
  ]);

  async function login(): Promise<void> {
    setError("");
    const res = await fetch("/api/auth/login", {
      method: "POST",
      headers: { "content-type": "application/json" },
      body: JSON.stringify({ username, password })
    });
    const data = (await res.json()) as { ok: boolean; error?: string; userId?: number };
    if (!data.ok) {
      setError(data.error ?? "login failed");
      return;
    }
    if (typeof data.userId === "number") {
      setCurrentUserId(data.userId);
    }
    setLoggedIn(true);
  }

  async function uploadProgram(kind: "asm" | "bin" | "c", file: File): Promise<void> {
    setError("");
    const form = new FormData();
    form.append("file", file);
    const res = await fetch(`/api/program/${kind}`, { method: "POST", body: form });
    const data = (await res.json()) as { ok: boolean; error?: string; status?: string };
    if (!data.ok) {
      setError(data.status ?? data.error ?? "upload failed");
      await refreshMyRobotMeta();
      return;
    }
    setError("");
    await refreshMyRobotMeta();
  }

  async function saveMyRobotMeta(): Promise<void> {
    if (!loggedIn) {
      return;
    }
    setError("");
    setSaveMetaStatus("saving");
    const res = await fetch("/api/robot/me", {
      method: "PATCH",
      headers: { "content-type": "application/json" },
      body: JSON.stringify({ displayName: editName, colorHex: editColor })
    });
    const data = (await res.json()) as { ok: boolean; error?: string };
    if (!data.ok) {
      setError(data.error ?? "failed to update robot metadata");
      setSaveMetaStatus("idle");
      return;
    }
    await refreshMyRobotMeta();
    setSaveMetaStatus("saved");
    setSaveMetaSavedAt(new Date());
    setTimeout(() => {
      setSaveMetaStatus("idle");
      setSaveMetaSavedAt(null);
    }, 3000);
  }

  async function buyTinyBot(type: "DumbBot" | "SimpleBot" | "ForkBot"): Promise<void> {
    if (!loggedIn) {
      return;
    }
    setError("");
    const res = await fetch("/api/buy-tiny-bot", {
      method: "POST",
      headers: { "content-type": "application/json" },
      body: JSON.stringify({ type })
    });
    const data = (await res.json()) as { ok: boolean; error?: string; newScore?: number };
    if (!data.ok) {
      setError(data.error ?? "purchase failed");
      return;
    }
    await refreshMyRobotMeta();
  }

  const displaySnapshot = snapshot ?? fallbackSnapshot;
  const selectedRobot =
    activeRobotId == null ? null : displaySnapshot.robots.find((r) => r.robot_id === activeRobotId) ?? null;
  const selectedUserName = selectedRobot?.player_name ?? null;

  return (
    <div className="layout">
      <div className="left">
        <h1>6502 ROBOTS (Browser)</h1>
        <p className="status">{wsConnected ? "Live connection: ONLINE" : "Live connection: OFFLINE (showing fallback grid)"}</p>
        {!apiReachable && <p className="error">Backend offline on port 8081. Start backend to enable live simulation data.</p>}
        <div className="card controls">
          <button onClick={() => setWorldZoom((z) => Math.min(maxWorldZoom, z * 1.15))}>Zoom in (+)</button>
          <button onClick={() => setWorldZoom((z) => Math.max(0.3, z / 1.15))}>Zoom out (-)</button>
          <button
            onClick={() => {
              setWorldZoom(1);
              setCameraPan({ x: 0, y: 0 });
            }}
          >
            Fit map to page
          </button>
          <button disabled={activeRobotId == null} onClick={() => setFollowActive((f) => !f)}>
            {followActive ? "Stop follow bot (F)" : "Follow bot (F)"}
          </button>
          <label style={{ display: "flex", alignItems: "center", gap: 6, marginTop: 8 }}>
            <input
              type="checkbox"
              checked={showForestTiles}
              onChange={(e) => setShowForestTiles(e.target.checked)}
            />
            Forest tiles
          </label>
        </div>
        <p className="status">Pan: WASD / Arrow keys / mouse drag</p>
        {error && <p className="error">{error}</p>}
        <div className="clockAbovePlayfield">
          {(() => {
            const t = displaySnapshot.time_of_day ?? 0;
            const h = Math.floor(t) % 24;
            const m = Math.floor((t % 1) * 60);
            const days = displaySnapshot.days_elapsed ?? 0;
            return `Day ${days} · Time: ${String(h).padStart(2, "0")}:${String(m).padStart(2, "0")} (24h)`;
          })()}
        </div>
        <canvas
          className="worldCanvas"
          ref={worldRef}
          width={worldCanvasSize.w}
          height={worldCanvasSize.h}
          onMouseDown={(e) => {
            if (e.button !== 0 && e.button !== 1) {
              return;
            }
            dragRef.current.dragging = true;
            dragRef.current.moved = false;
          }}
          onMouseMove={(e) => {
            const rect = (e.target as HTMLCanvasElement).getBoundingClientRect();
            const scaleX = worldCanvasSize.w / rect.width;
            const scaleY = worldCanvasSize.h / rect.height;
            const dx = e.movementX * scaleX;
            const dy = e.movementY * scaleY;
            if (dragRef.current.dragging && !followActive && (Math.abs(dx) > 0.01 || Math.abs(dy) > 0.01)) {
              dragRef.current.moved = true;
              setCameraPan((p) => ({ x: p.x + dx, y: p.y + dy }));
            }

            const snap = snapshot ?? fallbackSnapshot;
            const mx = ((e.clientX - rect.left) * worldCanvasSize.w) / rect.width;
            const my = ((e.clientY - rect.top) * worldCanvasSize.h) / rect.height;
            const fitTile = Math.floor(Math.min(worldCanvasSize.w / snap.world.w, worldCanvasSize.h / snap.world.h));
            const tile = Math.max(4, Math.floor(fitTile * worldZoom));
            const worldPxW = snap.world.w * tile;
            const worldPxH = snap.world.h * tile;
            const offsetX =
              worldPxW <= worldCanvasSize.w ? (worldCanvasSize.w - worldPxW) / 2 : Math.min(0, Math.max(worldCanvasSize.w - worldPxW, cameraPan.x));
            const offsetY =
              worldPxH <= worldCanvasSize.h ? (worldCanvasSize.h - worldPxH) / 2 : Math.min(0, Math.max(worldCanvasSize.h - worldPxH, cameraPan.y));
            const gx = Math.floor((mx - offsetX) / tile);
            const gy = Math.floor((my - offsetY) / tile);
            const robot = snap.robots.find((r) => r.x === gx && r.y === gy);
            setHoveredRobotId(robot?.robot_id ?? null);
          }}
          onMouseUp={() => {
            dragRef.current.dragging = false;
          }}
          onMouseLeave={() => {
            dragRef.current.dragging = false;
            setHoveredRobotId(null);
          }}
          onClick={(e) => {
            if (dragRef.current.moved) {
              dragRef.current.moved = false;
              return;
            }
            const snap = snapshot ?? fallbackSnapshot;
            const rect = (e.target as HTMLCanvasElement).getBoundingClientRect();
            const mx = ((e.clientX - rect.left) * worldCanvasSize.w) / rect.width;
            const my = ((e.clientY - rect.top) * worldCanvasSize.h) / rect.height;
            const fitTile = Math.floor(Math.min(worldCanvasSize.w / snap.world.w, worldCanvasSize.h / snap.world.h));
            const tile = Math.max(4, Math.floor(fitTile * worldZoom));
            const worldPxW = snap.world.w * tile;
            const worldPxH = snap.world.h * tile;
            const offsetX =
              worldPxW <= worldCanvasSize.w ? (worldCanvasSize.w - worldPxW) / 2 : Math.min(0, Math.max(worldCanvasSize.w - worldPxW, cameraPan.x));
            const offsetY =
              worldPxH <= worldCanvasSize.h ? (worldCanvasSize.h - worldPxH) / 2 : Math.min(0, Math.max(worldCanvasSize.h - worldPxH, cameraPan.y));
            const gx = Math.floor((mx - offsetX) / tile);
            const gy = Math.floor((my - offsetY) / tile);
            const robot = snap.robots.find((r) => r.x === gx && r.y === gy);
            setActiveRobotId(robot?.robot_id ?? null);
          }}
        />
      </div>
      <div className="right">
        {!loggedIn && (
          <div className="card">
            <h2>Login / Register</h2>
            <input placeholder="Username" value={username} onChange={(e) => setUsername(e.target.value)} />
            <input
              placeholder="Password"
              type="password"
              value={password}
              onChange={(e) => setPassword(e.target.value)}
            />
            <button onClick={() => void login()}>Enter</button>
          </div>
        )}
        {loggedIn && (
          <div className="card">
            <h2>My Robot</h2>
            <label>
              Name
              <input value={editName} maxLength={32} onChange={(e) => setEditName(e.target.value)} />
            </label>
            <label>
              Color
              <input type="color" value={editColor} onChange={(e) => setEditColor(e.target.value)} />
            </label>
            <button onClick={() => void saveMyRobotMeta()} disabled={saveMetaStatus === "saving"}>
              {saveMetaStatus === "saving" ? "Saving..." : "Save name and color"}
            </button>
            {saveMetaStatus === "saved" && saveMetaSavedAt && (
              <p className="status" style={{ color: "#64dc78" }}>
                Saved! {saveMetaSavedAt.toLocaleTimeString()}
              </p>
            )}
            <p className="status">Roboeuros (€): {myMeta?.score ?? 0}</p>
            <p className="status">
              {myMeta?.tinyBotType
                ? `Tiny bot: ${myMeta.tinyBotType}`
                : "Tiny bot: none (buy in shop)"}
            </p>
            <p className="status">
              Upload status: {myMeta?.lastUploadStatus ?? "n/a"}
              {myMeta?.lastUploadAt ? ` (${new Date(myMeta.lastUploadAt).toLocaleTimeString()})` : ""}
            </p>
          </div>
        )}
        {loggedIn && (
          <div className="card">
            <h2>Upload Program</h2>
            <label>
              ASM:
              <input
                type="file"
                accept=".asm"
                onClick={(e) => {
                  e.currentTarget.value = "";
                }}
                onChange={(e) => {
                  const f = e.currentTarget.files?.[0];
                  e.currentTarget.value = "";
                  if (f) {
                    void uploadProgram("asm", f);
                  }
                }}
              />
            </label>
            <label>
              BIN:
              <input
                type="file"
                accept=".bin"
                onClick={(e) => {
                  e.currentTarget.value = "";
                }}
                onChange={(e) => {
                  const f = e.currentTarget.files?.[0];
                  e.currentTarget.value = "";
                  if (f) {
                    void uploadProgram("bin", f);
                  }
                }}
              />
            </label>
            <label>
              C:
              <input
                type="file"
                accept=".c"
                onClick={(e) => {
                  e.currentTarget.value = "";
                }}
                onChange={(e) => {
                  const f = e.currentTarget.files?.[0];
                  e.currentTarget.value = "";
                  if (f) {
                    void uploadProgram("c", f);
                  }
                }}
              />
            </label>
          </div>
        )}
        {loggedIn && (
          <div className="card">
            <h2>Tiny Bot Shop</h2>
            <p className="status">Roboeuros (€): {myMeta?.score ?? 0}</p>
            <div className="robots">
              <button
                className="robotBtn"
                disabled={(myMeta?.tinyBotType ?? null) !== null || (myMeta?.score ?? 0) < 5}
                onClick={() => void buyTinyBot("DumbBot")}
                title="Buy DumbBot (5€) – command-driven, no CPU"
              >
                DumbBot (5€)
              </button>
              <button
                className="robotBtn"
                disabled={
                  (myMeta?.tinyBotType === "SimpleBot" || myMeta?.tinyBotType === "ForkBot") ||
                  (myMeta?.score ?? 0) < 25
                }
                onClick={() => void buyTinyBot("SimpleBot")}
                title="Buy SimpleBot (25€) – 6502 + 64KB, VM later"
              >
                SimpleBot (25€)
              </button>
              <button
                className="robotBtn"
                disabled={myMeta?.tinyBotType === "ForkBot" || (myMeta?.score ?? 0) < 100}
                onClick={() => void buyTinyBot("ForkBot")}
                title="Buy ForkBot (100€) – full fork of parent"
              >
                ForkBot (100€)
              </button>
            </div>
          </div>
        )}
        <div className="card">
          <h2>Robots</h2>
          <p>CPU Hz: {displaySnapshot.cpu_hz?.toFixed(1) ?? "-"}</p>
          <p>
            Day {displaySnapshot.days_elapsed ?? 0} · Time:{" "}
            {(() => {
              const t = displaySnapshot.time_of_day ?? 0;
              const h = Math.floor(t) % 24;
              const m = Math.floor((t % 1) * 60);
              return `${String(h).padStart(2, "0")}:${String(m).padStart(2, "0")}`;
            })()}{" "}
            (24h)
          </p>
          <div className="robots">
            {displaySnapshot.robots.map((r) => (
              <button key={r.robot_id} className="robotBtn" onClick={() => setActiveRobotId(r.robot_id)}>
                R{String(r.robot_id).padStart(2, "0")} {r.display_name ?? `Robot ${r.user_id}`} pos=({r.x},{r.y}) PC=
                {r.pc.toString(16)} €{r.score ?? 0}
              </button>
            ))}
          </div>
        </div>
        <div className="card">
          <h2>Highscores</h2>
          <div className="robots">
            {highscores.map((entry, idx) => (
              <div key={`${entry.userId}-${idx}`} className="status">
                #{idx + 1} {entry.displayName} ({entry.username}) - {entry.score}€
              </div>
            ))}
            {highscores.length === 0 && <p className="status">No scores yet.</p>}
          </div>
        </div>
        <div className="card">
          <h2>Selected Robot</h2>
          {!selectedRobot && <p>No robot selected.</p>}
          {selectedRobot && (
            <>
              <p>Name: {selectedRobot.display_name ?? `Robot ${selectedRobot.user_id}`}</p>
              <p>Player: {selectedUserName ?? `user ${selectedRobot.user_id}`}</p>
              <p>Roboeuros (€): {selectedRobot.score ?? 0}</p>
              <p>
                Position: ({selectedRobot.x}, {selectedRobot.y})
              </p>
              <p>
                Status: {selectedRobot.sleeping ? "sleeping" : selectedRobot.scan_busy ? "scanning" : selectedRobot.carrying ? "carrying" : "idle"}
              </p>
              <p>Status events: {selectedRobot.status_history?.length ?? 0} / 32</p>
            </>
          )}
        </div>
        <div className="card">
          <h2>Debug (PC crash trace)</h2>
          <p className="status">
            When enabled, traces execution. If PC jumps to &lt;0x1000 (invalid), a crash dump is written.
          </p>
          <button
            type="button"
            onClick={async () => {
              try {
                const res = await fetch("/api/debug-mode", {
                  method: "PATCH",
                  headers: { "content-type": "application/json" },
                  body: JSON.stringify({ enable: !debugMode })
                });
                const data = (await res.json()) as { ok: boolean; debug_trace_enabled?: boolean };
                if (data.ok) {
                  setDebugMode(Boolean(data.debug_trace_enabled));
                }
              } catch {
                // ignore
              }
            }}
          >
            {debugMode ? "Disable debug trace" : "Enable debug trace"}
          </button>
          <button
            type="button"
            onClick={async () => {
              try {
                const res = await fetch("/api/debug-dump");
                if (!res.ok) {
                  const data = (await res.json()) as { error?: string };
                  setError(data.error ?? "No crash dump available");
                  return;
                }
                const blob = await res.blob();
                const url = URL.createObjectURL(blob);
                const a = document.createElement("a");
                a.href = url;
                a.download = res.headers.get("content-disposition")?.match(/filename="([^"]+)"/)?.[1] ?? "crash_dump.txt";
                a.click();
                URL.revokeObjectURL(url);
                setError("");
              } catch (e) {
                setError(String(e));
              }
            }}
          >
            Download crash dump
          </button>
          {debugMode && (
            <p className="status">
              Debug trace ON. If a robot&apos;s PC goes &lt;0x1000, a dump will be created.
            </p>
          )}
        </div>
        <div className="card">
          <h2>Memory</h2>
          {!memory?.ok && <p>Select a robot to view memory map.</p>}
          {memory?.ok && (
            <div>
              <button
                type="button"
                onClick={() =>
                  downloadMemoryHexDump(memory.memory, memory.robot_id)
                }
              >
                Download memory (hex)
              </button>
              <p className="status">Debug FF40-FF4F</p>
              <div className="debugGrid">
                {debugWindowValues(memory.memory).map((value, idx) => (
                  <div
                    key={idx}
                    className="debugCell"
                    title={`0x${(0xFF40 + idx).toString(16).toUpperCase()}`}
                  >
                    {value}
                  </div>
                ))}
              </div>
            </div>
          )}
          {memory?.ok && (
            <canvas
              width={256}
              height={256}
              ref={(node) => {
                if (!node || !memory.ok) {
                  return;
                }
                const c = node.getContext("2d");
                if (!c) {
                  return;
                }
                const img = c.createImageData(256, 256);
                for (let i = 0; i < 65536; i += 1) {
                  const color = jet(memory.memory[i] ?? 0);
                  const m = color.match(/\d+/g);
                  if (!m) {
                    continue;
                  }
                  const r = Number(m[0]);
                  const g = Number(m[1]);
                  const b = Number(m[2]);
                  const t = Math.max(0, Math.min(1, memory.trail[i] ?? 0));
                  const idx = i * 4;
                  img.data[idx + 0] = Math.floor(r + (255 - r) * t * 0.7);
                  img.data[idx + 1] = Math.floor(g + (255 - g) * t * 0.7);
                  img.data[idx + 2] = Math.floor(b + (255 - b) * t * 0.7);
                  img.data[idx + 3] = 255;
                }
                c.putImageData(img, 0, 0);
              }}
            />
          )}
        </div>
      </div>
    </div>
  );
}
