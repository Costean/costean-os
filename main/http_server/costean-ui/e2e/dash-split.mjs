// Preview: dashboard with mocked split data (two pools 50/50, or the default 3-pool demo). Never talks to a real miner.
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process';
const out = process.argv[2] || 'dashboard-split.png', split2 = process.env.SPLIT2 === '1', port = 8123;
const srv = spawn('node', ['e2e/mock-server.mjs'], { stdio: 'ignore', env: { ...process.env, PORT: String(port), SCENARIO: 'normal' } });
await new Promise(r => setTimeout(r, 900));
const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
try {
  const page = await (await browser.newContext({ viewport: { width: 1440, height: 1000 } })).newPage();
  const errs = []; page.on('pageerror', e => errs.push(e.message));
  await page.goto(`http://127.0.0.1:${port}/#/dashboard`); await page.waitForSelector('[data-testid=dash-pools]', { timeout: 15000 }); await page.waitForTimeout(3500);
  const n = await page.locator('[data-testid^=dash-pool-]').count(); const t = await page.textContent('[data-testid=dash-pools]');
  console.log('pool rows:', n, '|', t.replace(/\s+/g, ' ').slice(0, 200), '| errors:', errs.length);
  if (n !== (split2 ? 2 : 3) || errs.length) process.exitCode = 1;
  await page.locator('section.strip').first().scrollIntoViewIfNeeded();
  await page.screenshot({ path: out, fullPage: true });
  await page.goto(`http://127.0.0.1:${port}/#/split`); await page.waitForTimeout(2500);
  const js = await page.locator('[data-testid^=split-pool-]').allTextContents();
  console.log('job shares:', js.map(x => (x.match(/Job share\s*([\d.]+)/) || [])[1]).join(' + '));
  await page.screenshot({ path: out.replace('.png', '-poolspage.png'), fullPage: true });
} finally { await browser.close(); srv.kill(); }
