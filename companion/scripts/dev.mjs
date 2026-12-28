// Run the native Viewer API (no window) and Vite together, with a loopback-only API proxy.
// SCORETRACKER_VIEWER selects the executable; the default is the CMake build in build/viewer.
import { spawn } from 'node:child_process';
import { existsSync } from 'node:fs';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createServer } from 'vite';
const root = fileURLToPath(new URL('../', import.meta.url));
const stage = join(root, '../build/viewer/scoretracker-viewer');
const viewer = process.env.SCORETRACKER_VIEWER ?? (process.platform === 'darwin' ? join(stage, 'ScoreTracker.app/Contents/MacOS/ScoreTracker')
  : join(stage, 'ScoreTracker', process.platform === 'win32' ? 'ScoreTracker.exe' : 'scoretracker-viewer'));
if (!existsSync(viewer)) { console.error(`Build the native Viewer first (bash viewer/build.sh) or set SCORETRACKER_VIEWER. Missing: ${viewer}`); process.exit(1); }
const data = await mkdtemp(join(tmpdir(), 'scoretracker-dev-'));
const backend = spawn(viewer, ['--no-open', '--data-dir', data], {cwd:root, stdio:'inherit'});
let vite;
let exiting = false;
async function cleanup() {
  if (exiting) return; exiting = true;
  await vite?.close();
  if (backend.exitCode === null) { backend.kill('SIGTERM'); await new Promise(resolve => backend.once('exit', resolve)); }
  await rm(data, {recursive:true, force:true});
}
process.on('SIGINT', () => { void cleanup(); });
process.on('SIGTERM', () => { void cleanup(); });
try {
  let session;
  for (let attempt = 0; attempt < 1200; attempt++) {
    try { session = await readFile(join(data, 'session.url'), 'utf8'); break; } catch { /* The Viewer is starting */ }
    if (backend.exitCode !== null) throw new Error('The Viewer backend exited');
    await new Promise(resolve => setTimeout(resolve, 100));
  }
  if (!session) throw new Error('The Viewer backend did not start');
  const [target, token] = session.split('/#token=');
  vite = await createServer({root, server:{host:'127.0.0.1', port:1420, strictPort:true,
    proxy:{'/api': {target, changeOrigin:true, headers:{'X-ScoreTracker-Token':token}, configure(proxy) {
      proxy.on('proxyReq', req => { req.setHeader('Origin', target); });
    }}}}});
  await vite.listen(); vite.printUrls();
  backend.once('exit', () => { void cleanup(); });
} catch(error) { console.error(error); await cleanup(); process.exitCode = 1; }
