// Integration test of the native Viewer API. Set SCORETRACKER_VIEWER to the built executable
// (build/viewer/viewer/ScoreTracker.app/Contents/MacOS/ScoreTracker on macOS).
import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtemp, mkdir, writeFile, readFile, rm, realpath } from 'node:fs/promises';
import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { spawn, type ChildProcess } from 'node:child_process';
import { createServer, request as httpRequest } from 'node:http';
import type { AddressInfo } from 'node:net';

const viewer = process.env.SCORETRACKER_VIEWER;
const children = new Set<ChildProcess>();
// A failed assertion must never leave a Viewer running and the test process waiting on it.
process.on('exit', () => { for (const child of children) child.kill('SIGKILL'); });

async function until<T>(label: string, child: ChildProcess, probe: () => Promise<T | undefined>, milliseconds = 15000): Promise<T> {
  const deadline = Date.now() + milliseconds;
  while (Date.now() < deadline) {
    if (child.exitCode !== null) throw new Error(`Viewer exited with ${child.exitCode} before ${label}`);
    const value = await probe().catch(() => undefined);
    if (value !== undefined) return value;
    await new Promise(resolve => setTimeout(resolve, 50));
  }
  throw new Error(`Timed out waiting for ${label}`);
}
// A stand-in for the website, so the tests never send anything to the real one.
const uploads: {key?: string; body: any}[] = [];
let latest = '99.0.0';
const website = createServer(async (request, response) => {
  if (request.url === '/releases/latest') { response.end(JSON.stringify({tag_name: `v${latest}`})); return; }
  let text = '';
  for await (const chunk of request) text += chunk;
  const body = JSON.parse(text);
  uploads.push({key: request.headers.authorization, body});
  response.end(JSON.stringify({player: 'x', username: 'SilverFlipper42', results: body.games.map((game: {id: string}) => ({id: game.id, status: 'saved'}))}));
});
await new Promise<void>(resolve => website.listen(0, '127.0.0.1', resolve));
website.unref();
const site = `http://127.0.0.1:${(website.address() as AddressInfo).port}`;
function launch(args: string[]): ChildProcess {
  const child = spawn(viewer!, args, {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, SCORETRACKER_SITE: site, SCORETRACKER_UPDATES: site}});
  children.add(child);
  child.once('exit', () => children.delete(child));
  return child;
}
// Desktop sessions are ready once their token URL exists; the executable needs no console.
async function startDesktop(data: string): Promise<{child: ChildProcess; url: string}> {
  const session = join(data, 'session.url');
  await rm(session, {force: true});
  const child = launch(['--no-open', '--data-dir', data]);
  const url = await until('session.url', child, async () => (await readFile(session, 'utf8')) || undefined);
  return {child, url};
}
async function startService(args: string[], url: string): Promise<ChildProcess> {
  const child = launch(args);
  await until('the service health check', child, async () => await status(fetch(new URL('/api/health', url))) === 200 ? true : undefined);
  return child;
}
async function stop(child: ChildProcess): Promise<void> {
  if (child.exitCode !== null) return;
  const exited = new Promise(resolve => child.once('exit', resolve));
  child.kill('SIGTERM');
  const timer = setTimeout(() => child.kill('SIGKILL'), 5000);
  await exited; clearTimeout(timer);
}
// Bodies are always drained: an unread response keeps its connection busy.
const status = async (response: Promise<Response>) => { const r = await response; await r.arrayBuffer(); return r.status; };
const removeData = (path: string) => rm(path, {recursive: true, force: true, maxRetries: 10, retryDelay: 100});

test('desktop API preserves settings, streams histories, guards sessions and deletes only the chosen stable ID', {skip: !viewer, timeout: 30000}, async t => {
  const data = await realpath(await mkdtemp(join(tmpdir(), 'scoretracker-api-')));
  let backend: {child: ChildProcess; url: string} | undefined;
  t.after(async () => { if (backend) await stop(backend.child); await removeData(data); });
  const started = Date.now();
  const step = (label: string) => console.log(`[api ${Date.now() - started} ms] ${label}`);
  const tables = join(data, 'Tables'); await mkdir(tables);
  const example = await readFile(new URL('../../tests/fixtures/scores.json', import.meta.url), 'utf8');
  await writeFile(join(tables, 'scores.json'), example);
  await writeFile(join(data, 'settings.json'), JSON.stringify({tablesRoot: tables}));
  step('starting desktop session');
  backend = await startDesktop(data);
  const firstToken = backend.url.split('#token=')[1];
  let token = firstToken;
  const request = (path: string, method = 'GET', body?: unknown, headers: Record<string, string> = {}) => fetch(new URL(path, backend!.url), {method, headers: {'X-ScoreTracker-Token': token, ...headers}, body: body === undefined ? undefined : JSON.stringify(body)});
  step('session guards');
  assert.equal(await status(fetch(new URL('/api/config', backend.url))), 401);
  assert.equal(await status(request('/api/config', 'GET', undefined, {Origin: 'https://example.org'})), 403);
  const hostStatus = await new Promise<number | undefined>((resolve, reject) => {
    const req = httpRequest(new URL('/api/config', backend!.url), {headers: {Host: 'evil.invalid', 'X-ScoreTracker-Token': token}}, response => { response.resume(); resolve(response.statusCode); });
    req.on('error', reject); req.end();
  });
  assert.equal(hostStatus, 403);
  step('page and configuration');
  const page = await request('/'); await page.arrayBuffer();
  assert.equal(page.status, 200);
  assert.match(page.headers.get('content-security-policy') ?? '', /script-src 'self' 'sha256-[A-Za-z0-9+/]+=*'/);
  assert.deepEqual(await (await request('/api/config')).json(), {tablesRoot: tables, mapsRoot: '', vpxRoot: '', configurable: true, native: true, readOnly: false});
  step('scores and stream');
  const snapshot = await (await request('/api/scores')).json();
  assert.equal(snapshot.games.length, 1);
  const messages = (await (await request('/api/scores/stream')).text()).trim().split('\n').map(line => JSON.parse(line));
  assert.equal(messages.at(-1).complete, true); assert.deepEqual(messages.at(-1).snapshot.games, snapshot.games);
  step('desktop actions');
  assert.equal(await status(request('/api/show-window', 'POST')), 200);
  assert.equal(await status(request('/api/choose-folder?kind=maps', 'POST')), 400);
  assert.equal(await (await request('/api/choose-folder', 'POST')).json(), null);
  assert.equal(await status(request('/api/config', 'POST', {tablesRoot: tables, vpxRoot: '', mapsRoot: 'old-cache'})), 200);
  assert.equal(JSON.parse(await readFile(join(data, 'settings.json'), 'utf8')).mapsRoot, '');
  assert.equal(await status(request('/api/nvram?rom=afm_113b&scoreSource=../settings.json')), 400);
  assert.equal(await status(request('/api/remove-game', 'POST', {scoreSource: 'scores.json', scoreId: '0'.repeat(32)})), 400);
  assert.equal(await readFile(join(tables, 'scores.json'), 'utf8'), example);
  step('online sync');
  const online = async (path: string, body: unknown) => (await request(path, 'POST', body)).json();
  const off = await (await request('/api/online')).json();
  assert.deepEqual(off, {available: true, enabled: false, initials: '', username: '', competition: false, games: {}});
  assert.deepEqual(await online('/api/online/sync', {sources: ['scores.json']}), {games: {}, error: '', online: off});
  assert.equal(uploads.length, 0);
  assert.equal(await status(request('/api/online', 'POST', {enabled: true, initials: 'ABCD', competition: false})), 400);
  assert.equal(await status(request('/api/online/sync', 'POST', {sources: ['../settings.json']})), 400);
  assert.equal((await online('/api/online', {enabled: true, initials: 'AN3', competition: true})).competition, true);
  assert.deepEqual(await online('/api/online/sync', {sources: ['scores.json']}), {games: {[snapshot.games[0].scoreId]: ''}, error: '',
    online: {available: true, enabled: true, initials: 'AN3', username: 'SilverFlipper42', competition: true, games: {}}});
  assert.equal((await (await request('/api/online')).json()).username, 'SilverFlipper42');
  assert.equal(uploads.length, 1); assert.equal(uploads[0].body.initials, 'AN3');
  assert.match(uploads[0].key ?? '', /^Bearer [0-9a-f]{64}$/);
  assert.equal((await (await request('/api/scores')).json()).games[0].synced, true);
  step('updates');
  const update = async () => (await request('/api/update')).json();
  assert.deepEqual(await update(), {version: '99.0.0', failed: false});
  // This copy is not where the installer puts it, so nothing is installed.
  assert.deepEqual(await online('/api/update', undefined), {started: false, error: ''});
  for (latest of ['0.0.1', 'nonsense']) assert.deepEqual(await update(), {version: '', failed: false});
  assert.equal(await status(request('/api/update', 'POST')), 400);
  step('log and removal');
  assert.equal(await status(request('/api/log', 'POST', {event: 'integration-test'})), 200);
  assert.match(await readFile(join(data, 'scoretracker-viewer.log'), 'utf8'), /integration-test/);
  assert.equal(await status(request('/api/remove-game', 'POST', {scoreSource: 'scores.json', scoreId: snapshot.games[0].scoreId})), 200);
  assert.equal(JSON.parse(await readFile(join(tables, 'scores.json'), 'utf8')).games.length, snapshot.games.length - 1);
  assert.equal(await status(request('/api/install', 'POST', {})), 404);
  step('quit');
  const first = backend.child;
  const exited = new Promise(resolve => first.once('exit', resolve));
  await status(request('/api/quit', 'POST')); await exited;
  step('second session');
  backend = await startDesktop(data); token = backend.url.split('#token=')[1];
  assert.notEqual(token, firstToken);
  assert.equal(await status(request('/api/config', 'GET', undefined, {'X-ScoreTracker-Token': firstToken})), 401);
  assert.equal((await (await request('/api/config')).json()).tablesRoot, tables);
  step('done');
});

test('service mode is read-only for every mutation endpoint', {skip: !viewer, timeout: 30000}, async t => {
  const data = await mkdtemp(join(tmpdir(), 'scoretracker-service-'));
  t.after(() => removeData(data));
  const port = 20000 + Math.floor(Math.random() * 20000);
  const url = `http://127.0.0.1:${port}/`;
  const child = await startService(['--service', '--listen', `127.0.0.1:${port}`, '--tables-root', data, '--data-dir', data], url);
  t.after(() => stop(child));
  assert.equal(await status(fetch(new URL('/api/health', url))), 200);
  assert.deepEqual(await (await fetch(new URL('/api/online', url))).json(), {available: false});
  for (const path of ['/api/config', '/api/online', '/api/online/sync', '/api/online/open', '/api/choose-folder', '/api/remove-game', '/api/show-window', '/api/log', '/api/reveal-log', '/api/quit']) {
    assert.equal(await status(fetch(new URL(path, url), {method: 'POST', body: '{}'})), 403, path);
  }
  assert.deepEqual(await (await fetch(new URL('/api/config', url))).json(), {tablesRoot: data, mapsRoot: '', vpxRoot: '/usr/bin/vpinball', configurable: false, native: false, readOnly: true});
});
