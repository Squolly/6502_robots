#!/usr/bin/env node
/**
 * Merge ca65 listing (relative addresses) with ld65 map to produce absolute addresses.
 * Usage: node scripts/merge_listing_map.mjs <program_dir>
 * Example: node scripts/merge_listing_map.mjs backend/backend_data/users/6/program
 */

import fs from "node:fs/promises";
import path from "node:path";

function parseMapFile(content) {
  const segments = new Map();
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

async function merge(dir) {
  const lstPath = path.join(dir, "program.lst");
  const mapPath = path.join(dir, "program.map");
  let mapContent, lstContent;
  try {
    [mapContent, lstContent] = await Promise.all([
      fs.readFile(mapPath, "utf8"),
      fs.readFile(lstPath, "utf8")
    ]);
  } catch (e) {
    console.error("merge_listing_map: need program.lst and program.map in", dir);
    process.exit(1);
  }
  const segmentStarts = parseMapFile(mapContent);
  if (segmentStarts.size === 0) {
    console.error("merge_listing_map: no segments found in map file");
    process.exit(1);
  }
  let currentSegment = "CODE";
  const lines = lstContent.split(/\r?\n/);
  const out = [];
  for (const line of lines) {
    const segMatch = line.match(/\.segment\s+["'](\w+)["']/);
    if (segMatch) currentSegment = segMatch[1];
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
  console.log("Updated listing with absolute addresses:", lstPath);
}

const dir = process.argv[2] || path.join(process.cwd(), "backend", "backend_data", "users", "6", "program");
merge(dir).catch((e) => {
  console.error(e);
  process.exit(1);
});
