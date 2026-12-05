// Preview/check: the dashboard Pool card and the Pools page show a live 🔒 TLS badge,
// only when the miner reports tlsConnected (a successful handshake), never from the saved setting alone. Mock only.
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process'; import fs from 'node:fs';
const OUT = process.argv[2] || '.'; fs.mkdirSync(OUT, { recursive: true });
let fail = 0; const ok = (c, m) => { console.log(c ? '  ✓' : '  ✗', m); if (!c) fail++; };

async function withMock(env, port, fn) {
  const srv = spawn('node', ['e2e/mock-server.mjs'], { stdio: 'ignore', env: { ...process.env, PORT: String(port), SCENARIO: 'normal', SINGLE: '1', ...env } });
  await new Promise(r => setTimeout(r, 900));
  try { await fn(`http://127.0.0.1:${port}/`); } finally { srv.kill(); }
}

const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
try {
  // 1) Saved TLS setting only, no live handshake: the badge must not appear.
  await withMock({}, 8151, async (U) => {
    const page = await (await browser.newContext({ viewport: { width: 1400, height: 900 } })).newPage();
    const errs = []; page.on('pageerror', e => errs.push(e.message));
    await fetch(U + 'api/system', { method: 'PATCH', headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ pools: [{ id: 0, stratumURL: 'canada.mining-dutch.nl', stratumPort: 9996, stratumUser: 'bc1qDEMOdemoDEMO.costean', stratumPassword: '*****', stratumProtocol: 'SV1', stratumTLS: 1 }] }) });
    await page.goto(U + '#/dashboard'); await page.waitForSelector('[data-testid=active-pool]'); await page.waitForTimeout(1500);
    ok((await page.locator('[data-testid=active-pool-tls]').count()) === 0, 'no TLS badge when only the saved setting is on');
    await page.goto(U + '#/pools'); await page.waitForSelector('[data-testid=pool-0]'); await page.waitForTimeout(800);
    ok((await page.locator('[data-testid=pool-0-tls]').count()) === 0, 'Pools page also hides the badge without a live handshake');
    ok(errs.length === 0, `saved-only: no page errors ${errs.join('|')}`);
    await page.close();
  });

  // 2) Live handshake (CA bundle): badge on the dashboard Pool card and the Pools page.
  await withMock({ ACTIVE_TLS: '1' }, 8152, async (U) => {
    const page = await (await browser.newContext({ viewport: { width: 1400, height: 900 } })).newPage();
    const errs = []; page.on('pageerror', e => errs.push(e.message));
    await fetch(U + 'api/system', { method: 'PATCH', headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ pools: [{ id: 0, stratumURL: 'canada.mining-dutch.nl', stratumPort: 9996, stratumUser: 'bc1qDEMOdemoDEMO.costean', stratumPassword: '*****', stratumProtocol: 'SV1', stratumTLS: 1 }] }) });
    await page.goto(U + '#/dashboard'); await page.waitForSelector('[data-testid=active-pool]'); await page.waitForTimeout(2000);
    const host = await page.textContent('[data-testid=active-pool]');
    const badge = await page.textContent('[data-testid=active-pool-tls]');
    ok(host.includes('canada.mining-dutch.nl:9996'), `dashboard host ${host}`);
    ok((badge || '').includes('TLS') && !(badge || '').includes('custom'), `dashboard TLS badge "${(badge || '').trim()}"`);
    await page.locator('[data-testid=dash-stats]').screenshot({ path: `${OUT}/dashboard-pool-tls.png` });
    await page.goto(U + '#/pools'); await page.waitForSelector('[data-testid=pool-0]'); await page.waitForTimeout(1000);
    ok((await page.textContent('[data-testid=pool-0-tls]')).includes('TLS'), 'Pools page shows the live TLS badge on the mining pool');
    ok((await page.locator('[data-testid=pool-1-tls]').count()) === 0, 'unused fallback does not get a live TLS badge');
    await page.locator('[data-testid=pool-0]').screenshot({ path: `${OUT}/pools-tls-live.png` });
    ok(errs.length === 0, `live TLS: no page errors ${errs.join('|')}`);
    await page.close();
  });

  // 3) Custom certificate live session.
  await withMock({ ACTIVE_TLS_CUSTOM: '1' }, 8153, async (U) => {
    const page = await (await browser.newContext({ viewport: { width: 1400, height: 900 } })).newPage();
    await page.goto(U + '#/dashboard'); await page.waitForSelector('[data-testid=active-pool-tls]'); await page.waitForTimeout(1200);
    ok((await page.textContent('[data-testid=active-pool-tls]')).includes('custom cert'), 'custom-cert badge on the dashboard');
    await page.close();
  });
} finally { await browser.close(); }
process.exit(fail ? 1 : 0);
