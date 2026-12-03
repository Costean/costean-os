// Preview/check: split off, pools weighted 0 / 100, miner on main pool (then on the fallback). Mock only.
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process'; import fs from 'node:fs';
const OUT = process.argv[2] || '.'; fs.mkdirSync(OUT, { recursive: true });
let fail = 0; const ok = (c, m) => { console.log(c ? '  ✓' : '  ✗', m); if (!c) fail++; };
const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
for (const [name, fb, port] of [['main', '0', 8131], ['fallback', '1', 8132]]) {
  const srv = spawn('node', ['e2e/mock-server.mjs'], { stdio: 'ignore', env: { ...process.env, PORT: String(port), SCENARIO: 'normal', SINGLE: '1', FALLBACK: fb } });
  await new Promise(r => setTimeout(r, 900));
  try {
    const page = await (await browser.newContext({ viewport: { width: 1280, height: 900 } })).newPage(); const errs = []; page.on('pageerror', e => errs.push(e.message));
    await page.goto(`http://127.0.0.1:${port}/#/dashboard`); await page.waitForSelector('[data-testid=active-pool]', { timeout: 15000 }); await page.waitForTimeout(2500);
    const host = await page.textContent('[data-testid=active-pool]'), role = await page.textContent('[data-testid=active-pool-role]');
    ok(host.includes(fb === '1' ? 'second-pool.example:7331' : 'east-pool.example:3333'), `${name}: dashboard pool ${host}`);
    ok(role.includes(fb === '1' ? 'fallback pool' : 'primary pool') && role.includes(fb === '1' ? 'Pool 2' : 'Pool 1'), `${name}: dashboard role "${role.trim()}"`);
    await page.locator('section.strip').first().screenshot({ path: `${OUT}/dashboard-pool-${name}.png` });
    await page.goto(`http://127.0.0.1:${port}/#/split`); await page.waitForSelector('[data-testid=mining-now]'); await page.waitForTimeout(1500);
    const mn = await page.textContent('[data-testid=mining-now-pool]');
    ok(mn.includes(fb === '1' ? 'second-pool.example' : 'east-pool.example'), `${name}: split page "Mining now" ${mn.trim()}`);
    ok((await page.locator('[data-testid^=split-pool-]').count()) === 0, `${name}: no idle pool cards while split is off`);
    ok((await page.locator('[data-testid=split-off-note]').count()) === 1, `${name}: weights marked as not in use`);
    await page.screenshot({ path: `${OUT}/split-off-${name}.png`, fullPage: true });
    await page.goto(`http://127.0.0.1:${port}/#/pools`); await page.waitForSelector('[data-testid=pool-0]'); await page.waitForTimeout(1200);
    ok((await page.locator(`[data-testid=mining-now-${fb === '1' ? 1 : 0}]`).count()) === 1 && (await page.locator(`[data-testid=mining-now-${fb === '1' ? 0 : 1}]`).count()) === 0, `${name}: Pools page tags the mining pool`);
    ok(errs.length === 0, `${name}: no page errors ${errs.join('|')}`);
  } finally { srv.kill(); }
}
await browser.close(); process.exit(fail ? 1 : 0);
