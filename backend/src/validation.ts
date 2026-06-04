export function hasExtension(fileName: string, ext: string): boolean {
  return fileName.toLowerCase().endsWith(ext.toLowerCase());
}

export function ensureMaxSize(size: number, max: number, what: string): void {
  if (size > max) {
    throw new Error(`${what} exceeds max size ${max} bytes`);
  }
}
