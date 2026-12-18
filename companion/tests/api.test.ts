// Integration test of the native Viewer API. Set SCORETRACKER_VIEWER to the built executable
// (build/viewer/viewer/ScoreTracker.app/Contents/MacOS/ScoreTracker on macOS).
import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtemp, mkdir, writeFile, readFile, rm, realpath } from 'node:fs/promises';
import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { spawn, type ChildProcess } from 'node:child_process';
import { request as httpRequest } from 'node:http';

const viewer = process.env.SCORETRACKER_VIEWER;

async function start(args: string[], ready: (output: string) => string | undefined): Promise<{child: ChildProcess; url: string}> {
  const child = spawn(viewer!, args, {stdio: ['ignore', 'pipe', 'inherit']});
  let output = '';
  const url = await new Promise<string>((resolve, reject) => {
    child.stdout!.on('data', chunk => { output += chunk; const found = ready(output); if (found) resolve(found); });
    child.once('exit', code => reject(new Error(`Viewer exited with ${code}`)));
  });
  return {child, url};
}
async function stop(child: ChildProcess): Promise<void> {
  if (child.exitCode !== null) return;
  const exited = new Promise(resolve => child.once('exit', resolve));
  child.kill('SIGTERM'); await exited;
}

test('desktop API preserves settings, streams histories, guards sessions and deletes only the chosen stable ID', {skip: !viewer}, async t => {
  const data = await realpath(await mkdtemp(join(tmpdir(), 'scoretracker-api-')));
  t.after(() => rm(data, {recursive: true, force: true}));
  const tables = join(data, 'Tables'); await mkdir(tables);
  const example = await readFile(new URL('../../examples/completed-game.json', import.meta.url), 'utf8');
  await writeFile(join(tables, 'scores.json'), example);
  await writeFile(join(data, 'settings.json'), JSON.stringify({tablesRoot: tables}));
  const session = async () => {
    const {child} = await start(['--no-open', '--data-dir', data], output => output.includes('ScoreTracker: ') ? 'started' : undefined);
    return {child, url: await readFile(join(data, 'session.url'), 'utf8')};
  };
  let backend = await session();
  t.after(() => stop(backend.child));
  const firstToken = backend.url.split('#token=')[1];
  let token = firstToken;
  const request = (path: string, method = 'GET', body?: unknown, headers: Record<string, string> = {}) => fetch(new URL(path, backend.url), {method, headers: {'X-ScoreTracker-Token': token, ...headers}, body: body === undefined ? undefined : JSON.stringify(body)});
  assert.equal((await fetch(new URL('/api/config', backend.url))).status, 401);
  assert.equal((await request('/api/config', 'GET', undefined, {Origin: 'https://example.org'})).status, 403);
  const hostStatus = await new Promise<number | undefined>((resolve, reject) => {
    const req = httpRequest(new URL('/api/config', backend.url), {headers: {Host: 'evil.invalid', 'X-ScoreTracker-Token': token}}, response => { response.resume(); resolve(response.statusCode); });
    req.on('error', reject); req.end();
  });
  assert.equal(hostStatus, 403);
  const page = await request('/');
  assert.equal(page.status, 200);
  assert.match(page.headers.get('content-security-policy') ?? '', /script-src 'self' 'sha256-[A-Za-z0-9+/]+=*'/);
  assert.deepEqual(await (await request('/api/config')).json(), {tablesRoot: tables, mapsRoot: '', vpxRoot: '', configurable: true, native: true, readOnly: false});
  const snapshot = await (await request('/api/scores')).json();
  assert.equal(snapshot.games.length, 1);
  const messages = (await (await request('/api/scores/stream')).text()).trim().split('\n').map(line => JSON.parse(line));
  assert.equal(messages.at(-1).complete, true); assert.deepEqual(messages.at(-1).snapshot.games, snapshot.games);
  assert.equal((await request('/api/show-window', 'POST')).status, 200);
  assert.equal((await request('/api/choose-folder?kind=maps', 'POST')).status, 400);
  assert.equal(await (await request('/api/choose-folder', 'POST')).json(), null);
  assert.equal((await request('/api/config', 'POST', {tablesRoot: tables, vpxRoot: '', mapsRoot: 'old-cache'})).status, 200);
  assert.equal(JSON.parse(await readFile(join(data, 'settings.json'), 'utf8')).mapsRoot, '');
  assert.equal((await request('/api/nvram?rom=afm_113b&scoreSource=../settings.json')).status, 400);
  assert.equal((await request('/api/remove-game', 'POST', {scoreSource: 'scores.json', scoreId: '0'.repeat(32)})).status, 400);
  assert.equal(await readFile(join(tables, 'scores.json'), 'utf8'), example);
  assert.equal((await request('/api/log', 'POST', {event: 'integration-test'})).status, 200);
  assert.match(await readFile(join(data, 'scoretracker-viewer.log'), 'utf8'), /integration-test/);
  assert.equal((await request('/api/remove-game', 'POST', {scoreSource: 'scores.json', scoreId: snapshot.games[0].scoreId})).status, 200);
  assert.equal(JSON.parse(await readFile(join(tables, 'scores.json'), 'utf8')).games.length, snapshot.games.length - 1);
  assert.equal((await request('/api/install', 'POST', {})).status, 404);
  const exited = new Promise(resolve => backend.child.once('exit', resolve));
  await request('/api/quit', 'POST'); await exited;
  backend = await session(); token = backend.url.split('#token=')[1];
  assert.notEqual(token, firstToken);
  assert.equal((await request('/api/config', 'GET', undefined, {'X-ScoreTracker-Token': firstToken})).status, 401);
  assert.equal((await (await request('/api/config')).json()).tablesRoot, tables);
});

test('service mode is read-only for every mutation endpoint', {skip: !viewer}, async t => {
  const data = await mkdtemp(join(tmpdir(), 'scoretracker-service-'));
  t.after(() => rm(data, {recursive: true, force: true}));
  const port = 20000 + Math.floor(Math.random() * 20000);
  const {child, url} = await start(['--service', '--listen', `127.0.0.1:${port}`, '--tables-root', data, '--data-dir', data],
    output => output.match(/ScoreTracker: (\S+)/)?.[1]);
  t.after(() => stop(child));
  assert.equal((await fetch(new URL('/api/health', url))).status, 200);
  for (const path of ['/api/config', '/api/choose-folder', '/api/remove-game', '/api/show-window', '/api/log', '/api/reveal-log', '/api/quit']) {
    assert.equal((await fetch(new URL(path, url), {method: 'POST', body: '{}'})).status, 403, path);
  }
  assert.deepEqual(await (await fetch(new URL('/api/config', url))).json(), {tablesRoot: data, mapsRoot: '', vpxRoot: '/usr/bin/vpinball', configurable: false, native: false, readOnly: true});
});
