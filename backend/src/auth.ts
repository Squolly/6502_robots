import crypto from "node:crypto";
import { promisify } from "node:util";
import { db } from "./db.js";

const SESSION_DAYS = 30;
const scryptAsync = promisify(crypto.scrypt);
const SCRYPT_N = 16384;
const SCRYPT_R = 8;
const SCRYPT_P = 1;
const SCRYPT_KEYLEN = 32;

type UserRow = {
  id: number;
  username: string;
  password_hash: string;
};

async function hashSecret(secret: string): Promise<string> {
  const salt = crypto.randomBytes(16);
  const derived = (await scryptAsync(secret, salt, SCRYPT_KEYLEN, {
    N: SCRYPT_N,
    r: SCRYPT_R,
    p: SCRYPT_P
  })) as Buffer;
  return `scrypt$N=${SCRYPT_N},r=${SCRYPT_R},p=${SCRYPT_P}$${salt.toString("hex")}$${derived.toString("hex")}`;
}

function parseScryptHash(storedHash: string): {
  n: number;
  r: number;
  p: number;
  salt: Buffer;
  digest: Buffer;
} | null {
  const parts = storedHash.split("$");
  if (parts.length !== 4 || parts[0] !== "scrypt") {
    return null;
  }
  const paramsPart = parts[1] ?? "";
  const saltHex = parts[2] ?? "";
  const digestHex = parts[3] ?? "";
  const params = Object.fromEntries(
    paramsPart.split(",").map((kv) => {
      const [k, v] = kv.split("=");
      return [k, Number(v)];
    })
  );
  if (!Number.isFinite(params.N) || !Number.isFinite(params.r) || !Number.isFinite(params.p)) {
    return null;
  }
  try {
    return {
      n: params.N,
      r: params.r,
      p: params.p,
      salt: Buffer.from(saltHex, "hex"),
      digest: Buffer.from(digestHex, "hex")
    };
  } catch {
    return null;
  }
}

async function verifySecret(storedHash: string, input: string): Promise<boolean> {
  const parsed = parseScryptHash(storedHash);
  if (!parsed) {
    return false;
  }
  const derived = (await scryptAsync(input, parsed.salt, parsed.digest.length, {
    N: parsed.n,
    r: parsed.r,
    p: parsed.p
  })) as Buffer;
  return crypto.timingSafeEqual(derived, parsed.digest);
}

export async function registerOrLogin(username: string, password: string): Promise<{ userId: number; created: boolean }> {
  const normalized = username.trim().toLowerCase();
  const existing = db
    .prepare("SELECT id, username, password_hash FROM users WHERE username = ?")
    .get(normalized) as UserRow | undefined;
  const now = new Date().toISOString();

  if (!existing) {
    const hash = await hashSecret(password);
    const insert = db
      .prepare("INSERT INTO users (username, password_hash, created_at, last_login_at) VALUES (?, ?, ?, ?)")
      .run(normalized, hash, now, now);
    return { userId: Number(insert.lastInsertRowid), created: true };
  }

  const ok = await verifySecret(existing.password_hash, password);
  if (!ok) {
    throw new Error("invalid credentials");
  }
  db.prepare("UPDATE users SET last_login_at = ? WHERE id = ?").run(now, existing.id);
  return { userId: existing.id, created: false };
}

export async function createSession(userId: number): Promise<string> {
  const rawToken = crypto.randomBytes(32).toString("hex");
  const tokenHash = await hashSecret(rawToken);
  const now = new Date();
  const expires = new Date(now.getTime() + SESSION_DAYS * 24 * 60 * 60 * 1000);
  db.prepare("INSERT INTO sessions (user_id, token_hash, expires_at, created_at) VALUES (?, ?, ?, ?)").run(
    userId,
    tokenHash,
    expires.toISOString(),
    now.toISOString()
  );
  return rawToken;
}

export async function sessionToUserId(token: string | undefined): Promise<number | null> {
  if (!token) {
    return null;
  }
  const rows = db
    .prepare("SELECT user_id, token_hash, expires_at FROM sessions ORDER BY id DESC LIMIT 200")
    .all() as Array<{ user_id: number; token_hash: string; expires_at: string }>;
  const nowIso = new Date().toISOString();
  for (const row of rows) {
    if (row.expires_at <= nowIso) {
      continue;
    }
    if (await verifySecret(row.token_hash, token)) {
      return row.user_id;
    }
  }
  return null;
}
