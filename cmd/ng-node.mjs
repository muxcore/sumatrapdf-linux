#!/usr/bin/env node
// Node.js runner for cmd/ng-*.ts scripts without requiring Bun.
// Usage: node cmd/ng-node.mjs cmd/ng-build.ts -dbg [args...]

import { spawn as cpSpawn, spawnSync as cpSpawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, globSync, mkdirSync, readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { registerHooks } from "node:module";
import { constants as osConstants } from "node:os";
import { dirname, join, resolve as pathResolve } from "node:path";
import { Readable } from "node:stream";
import { fileURLToPath, pathToFileURL } from "node:url";
import { gzipSync } from "node:zlib";

function which(cmd) {
  const pathEnv = process.env.PATH || "";
  for (const dir of pathEnv.split(":")) {
    if (!dir) continue;
    const full = join(dir, cmd);
    try {
      const st = statSync(full);
      if (st.isFile() && (st.mode & 0o111) !== 0) return full;
    } catch {}
  }
  return null;
}

function globToRegExp(pattern) {
  let re = "^";
  for (let i = 0; i < pattern.length; i++) {
    const c = pattern[i];
    if (c === "*") {
      if (pattern[i + 1] === "*") {
        if (pattern[i + 2] === "/") {
          re += "(?:.*/)?";
          i += 2;
        } else {
          re += ".*";
          i += 1;
        }
      } else {
        re += "[^/]*";
      }
    } else if (c === "?") {
      re += "[^/]";
    } else if ("\\^$.|+()[]{}".includes(c)) {
      re += "\\" + c;
    } else {
      re += c;
    }
  }
  re += "$";
  return new RegExp(re);
}

function hasDotSegment(p) {
  return p.split(/[\\/]/).some((seg) => seg.startsWith(".") && seg !== "." && seg !== "..");
}

function* walkDir(baseDir, relPrefix, onlyFiles, re) {
  let entries;
  try {
    entries = readdirSync(baseDir, { withFileTypes: true });
  } catch {
    return;
  }
  for (const entry of entries) {
    const rel = relPrefix ? `${relPrefix}/${entry.name}` : entry.name;
    const full = join(baseDir, entry.name);
    let isDir = entry.isDirectory();
    if (entry.isSymbolicLink()) {
      try {
        isDir = statSync(full).isDirectory();
      } catch {
        continue;
      }
    }
    if (isDir) {
      if (!onlyFiles && re.test(rel)) yield rel;
      yield* walkDir(full, rel, onlyFiles, re);
    } else if (re.test(rel)) {
      yield rel;
    }
  }
}

class Glob {
  constructor(pattern) {
    this.pattern = pattern;
  }
  match(str) {
    return globToRegExp(this.pattern).test(str);
  }
  *scanSync(opts = {}) {
    const cwd = opts.cwd || process.cwd();
    const onlyFiles = opts.onlyFiles ?? true;
    const includeDot = opts.dot === true;
    if (includeDot) {
      const re = globToRegExp(this.pattern);
      yield* walkDir(cwd, "", onlyFiles, re);
      return;
    }
    const matches = globSync(this.pattern, {
      cwd,
      exclude: (p) => hasDotSegment(p),
    });
    for (const m of matches) {
      if (hasDotSegment(m)) continue;
      if (onlyFiles) {
        try {
          if (statSync(join(cwd, m)).isDirectory()) continue;
        } catch {
          continue;
        }
      }
      yield m;
    }
  }
}

function mapStdio(opt) {
  return opt || "pipe";
}

function signalExitCode(signal) {
  if (!signal) return 1;
  const num = osConstants.signals?.[signal];
  return typeof num === "number" ? 128 + num : 1;
}

function isBinaryOrTextInput(val) {
  return typeof val === "string" || ArrayBuffer.isView(val) || val instanceof ArrayBuffer;
}

if (!globalThis.Bun) {
  globalThis.Bun = {
    Glob,
    which,
    spawnSync(cmd, opts = {}) {
      const [exe, ...args] = cmd;
      const hasStdinData =
        opts.input !== undefined ||
        (opts.stdin !== undefined &&
          opts.stdin !== null &&
          opts.stdin !== "pipe" &&
          opts.stdin !== "inherit" &&
          opts.stdin !== "ignore" &&
          isBinaryOrTextInput(opts.stdin));
      const input = opts.input !== undefined ? opts.input : hasStdinData ? opts.stdin : undefined;
      const stdinStdio = hasStdinData ? "pipe" : mapStdio(opts.stdin);
      const res = cpSpawnSync(exe, args, {
        cwd: opts.cwd,
        env: opts.env,
        input,
        timeout: opts.timeout,
        maxBuffer: opts.maxBuffer ?? 64 * 1024 * 1024,
        killSignal: opts.killSignal,
        stdio: [stdinStdio, mapStdio(opts.stdout), mapStdio(opts.stderr)],
      });
      const signalCode = res.signal ?? null;
      const exitCode =
        res.status !== null ? res.status : signalCode ? signalExitCode(signalCode) : res.error ? 1 : 0;
      return {
        exitCode,
        signalCode,
        success: res.status === 0 && !signalCode && !res.error,
        stdout: res.stdout ? Buffer.from(res.stdout) : Buffer.alloc(0),
        stderr: res.stderr ? Buffer.from(res.stderr) : Buffer.alloc(0),
      };
    },
    spawn(cmd, opts = {}) {
      const [exe, ...args] = cmd;
      const child = cpSpawn(exe, args, {
        cwd: opts.cwd,
        env: opts.env,
        timeout: opts.timeout,
        killSignal: opts.killSignal,
        stdio: [mapStdio(opts.stdin), mapStdio(opts.stdout), mapStdio(opts.stderr)],
      });
      const proc = {
        pid: child.pid,
        exitCode: null,
        signalCode: null,
        killed: false,
        kill(sig) {
          return child.kill(sig);
        },
        exited: null,
        stdout: child.stdout ? Readable.toWeb(child.stdout) : undefined,
        stderr: child.stderr ? Readable.toWeb(child.stderr) : undefined,
      };
      proc.exited = new Promise((res) => {
        child.on("close", (code, signal) => {
          proc.exitCode = code;
          proc.signalCode = signal ?? null;
          proc.killed = child.killed || signal !== null;
          res(code !== null ? code : signalExitCode(signal));
        });
        child.on("error", () => {
          proc.exitCode = 1;
          res(1);
        });
      });
      return proc;
    },
    file(p) {
      return {
        get size() {
          try {
            return statSync(p).size;
          } catch {
            return 0;
          }
        },
        async text() {
          return readFileSync(p, "utf8");
        },
      };
    },
    async write(p, data) {
      mkdirSync(dirname(p), { recursive: true });
      writeFileSync(p, data);
    },
    gzipSync,
    CryptoHasher: class {
      constructor(alg) {
        this.h = createHash(alg);
      }
      update(d) {
        this.h.update(d);
        return this;
      }
      digest(enc) {
        return this.h.digest(enc);
      }
    },
  };
}

registerHooks({
  resolve(specifier, context, nextResolve) {
    if (specifier === "bun") {
      return { url: "data:text/javascript,export const Glob = globalThis.Bun.Glob; export default globalThis.Bun;", shortCircuit: true };
    }
    if (specifier === "minio") {
      return { url: "data:text/javascript,export const Client = class {}; export default {};", shortCircuit: true };
    }
    if (
      (specifier.startsWith("./") || specifier.startsWith("../")) &&
      context.parentURL?.startsWith("file://")
    ) {
      const parentDir = dirname(fileURLToPath(context.parentURL));
      if (specifier.endsWith(".js")) {
        const cand = pathResolve(parentDir, specifier.slice(0, -3) + ".ts");
        if (existsSync(cand)) {
          return { url: pathToFileURL(cand).href, shortCircuit: true };
        }
      }
      if (!/\.(ts|tsx|js|mjs|cjs|json)$/.test(specifier)) {
        for (const ext of [".ts", ".js", "/index.ts", "/index.js"]) {
          const cand = pathResolve(parentDir, specifier + ext);
          if (existsSync(cand)) {
            return { url: pathToFileURL(cand).href, shortCircuit: true };
          }
        }
      }
    }
    return nextResolve(specifier, context);
  },
  load(url, context, nextLoad) {
    const res = nextLoad(url, context);
    if (typeof res.source === "string" && res.source.includes("import.meta.dir")) {
      return { ...res, source: res.source.replaceAll("import.meta.dir", "import.meta.dirname") };
    }
    if (res.source instanceof Uint8Array) {
      const str = new TextDecoder().decode(res.source);
      if (str.includes("import.meta.dir")) {
        return { ...res, source: str.replaceAll("import.meta.dir", "import.meta.dirname") };
      }
    }
    return res;
  },
});

const script = process.argv[2];
if (!script) {
  console.error("Usage: node cmd/ng-node.mjs <script.ts> [args...]");
  process.exit(1);
}
process.argv = [process.argv[0], pathResolve(script), ...process.argv.slice(3)];
await import(pathToFileURL(pathResolve(script)).href);
