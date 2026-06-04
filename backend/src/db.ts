import Database from "better-sqlite3";
import path from "node:path";
import fs from "node:fs";

const dataRoot = path.resolve(process.cwd(), "backend_data");
fs.mkdirSync(dataRoot, { recursive: true });

const dbPath = path.join(dataRoot, "robots6502.sqlite");
export const db = new Database(dbPath);

db.pragma("journal_mode = WAL");

db.exec(`
CREATE TABLE IF NOT EXISTS users (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  username TEXT NOT NULL UNIQUE,
  password_hash TEXT NOT NULL,
  created_at TEXT NOT NULL,
  last_login_at TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS robots (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  user_id INTEGER NOT NULL UNIQUE,
  load_addr INTEGER NOT NULL,
  program_type TEXT NOT NULL,
  program_path TEXT NOT NULL,
  display_name TEXT,
  color_hex TEXT,
  score INTEGER NOT NULL DEFAULT 0,
  last_upload_status TEXT,
  last_upload_at TEXT,
  updated_at TEXT NOT NULL,
  FOREIGN KEY (user_id) REFERENCES users(id)
);

CREATE TABLE IF NOT EXISTS sessions (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  user_id INTEGER NOT NULL,
  token_hash TEXT NOT NULL UNIQUE,
  expires_at TEXT NOT NULL,
  created_at TEXT NOT NULL,
  FOREIGN KEY (user_id) REFERENCES users(id)
);
`);

function hasColumn(table: string, column: string): boolean {
  const rows = db.prepare(`PRAGMA table_info(${table})`).all() as Array<{ name: string }>;
  return rows.some((r) => r.name === column);
}

function ensureColumn(table: string, column: string, ddlType: string): void {
  if (!hasColumn(table, column)) {
    db.exec(`ALTER TABLE ${table} ADD COLUMN ${column} ${ddlType}`);
  }
}

ensureColumn("robots", "display_name", "TEXT");
ensureColumn("robots", "color_hex", "TEXT");
ensureColumn("robots", "score", "INTEGER NOT NULL DEFAULT 0");
ensureColumn("robots", "last_upload_status", "TEXT");
ensureColumn("robots", "last_upload_at", "TEXT");
ensureColumn("robots", "tiny_bot_type", "TEXT");

export { dataRoot };
