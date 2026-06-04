import assert from "node:assert/strict";
import { ensureMaxSize, hasExtension } from "./validation.js";

assert.equal(hasExtension("a.bin", ".bin"), true);
assert.equal(hasExtension("A.BIN", ".bin"), true);
assert.equal(hasExtension("program.asm", ".bin"), false);

ensureMaxSize(100, 101, "sample");
let threw = false;
try {
  ensureMaxSize(10, 9, "sample");
} catch {
  threw = true;
}
assert.equal(threw, true);

// eslint-disable-next-line no-console
console.log("[selftest] backend validation checks passed");
