// Check + preview: the Pools page offers "Stratum V1 + TLS", saves it (stratumTLS 1 / 2) and shows the last TLS error. Mock only.
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process'; import fs from 'node:fs';
const OUT = process.argv[2] || '.'; fs.mkdirSync(OUT, { recursive: true });
let fail = 0; const ok = (c, m) => { console.log(c ? '  ✓' : '  ✗', m); if (!c) fail++; };
const PEM = '-----BEGIN CERTIFICATE-----\nMIIBfakefakefake\n-----END CERTIFICATE-----';
const port = 8141;
const srv = spawn('node', ['e2e/mock-server.mjs'], { stdio: 'ignore', env: { ...process.env, PORT: String(port), SCENARIO: 'normal', SINGLE: '1', POOL_ERR: "TLS: the pool's certificate is for a different host name. Check the pool URL. [esp 0x801a, mbedtls -0x2700, cert 0x4]" } });
await new Promise(r => setTimeout(r, 900));
const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
try {
  const page = await (await browser.newContext({ viewport: { width: 1400, height: 1000 } })).newPage(); const errs = []; page.on('pageerror', e => errs.push(e.message));
  const U = `http://127.0.0.1:${port}/`;
  await page.goto(U + '#/pools'); await page.waitForSelector('[data-testid=pool-0]'); await page.waitForTimeout(1500);
  const opts = await page.locator('[data-testid=pool-0-mode] option').allTextContents();
  ok(JSON.stringify(opts) === JSON.stringify(['Stratum V1', 'Stratum V1 + TLS', 'Stratum V1 + TLS (custom cert)', 'Stratum V2']), `dropdown options: ${opts.join(' | ')}`);
  ok((await page.locator('[data-testid=pool-1-err]').count()) === 1 && (await page.textContent('[data-testid=pool-1-err]')).includes('different host name'), 'last TLS error shown on the pool');
  // pool 1 (main) -> TLS on port 4333
  await page.selectOption('[data-testid=pool-0-mode]', 'SV1_TLS'); await page.fill('[data-testid=pool-0-port]', '4333');
  ok((await page.locator('[data-testid=pool-0-tlshint]').count()) === 1, 'TLS hint shown');
  // fallback: custom certificate, cert box appears
  await page.selectOption('[data-testid=pool-1-mode]', 'SV1_TLS_CUSTOM');
  ok((await page.locator('[data-testid=pool-1-cert]').count()) === 1, 'certificate box appears for custom certificate');
  await page.click('[data-testid=pool-save]'); await page.waitForTimeout(600);
  ok((await page.textContent('[data-testid=pool-err]')).includes('certificate'), 'custom certificate without a PEM is refused in the form');
  await page.fill('[data-testid=pool-1-cert]', PEM);
  // third pool typed with a stratum+ssl:// URL while the dropdown says plain V1
  await page.fill('[data-testid=pool-2-url]', 'stratum+ssl://third.example:5555'); await page.fill('[data-testid=pool-2-address]', 'bc1qthird'); await page.locator('[data-testid=pool-2-url]').blur();
  ok((await page.inputValue('[data-testid=pool-2-mode]')) === 'SV1_TLS', 'stratum+ssl:// URL switches the dropdown to TLS');
  await page.locator('[data-testid=pool-0]').screenshot({ path: `${OUT}/pools-tls-selected.png` });
  // expanded view of the dropdown for the preview (native popups are not captured in headless)
  await page.evaluate(() => { const s = document.querySelector('[data-testid=pool-0-mode]'); s.size = 4; s.style.height = '130px'; });
  await page.locator('[data-testid=pool-0]').screenshot({ path: `${OUT}/pools-dropdown-open.png` });
  await page.evaluate(() => { const s = document.querySelector('[data-testid=pool-0-mode]'); s.size = 1; s.style.height = ''; });
  await page.click('[data-testid=pool-save]'); await page.waitForSelector('[data-testid=pool-saved]');
  const w = (await (await fetch(U + '__writes')).json()).filter(x => x.m === 'PATCH' && x.p === '/api/system');
  const sent = JSON.parse(w[w.length - 1].body).pools;
  const by = id => sent.find(p => p.id === id);
  ok(by(0).stratumTLS === 1 && by(0).stratumProtocol === 'SV1' && by(0).stratumPort === 4333, 'pool 1 saved as SV1 + TLS (bundle) on 4333');
  ok(by(1).stratumTLS === 2 && by(1).stratumCert === PEM, 'pool 2 saved as TLS with custom certificate');
  ok(by(2).stratumTLS === 1 && by(2).stratumURL === 'third.example' && by(2).stratumPort === 5555, 'pool 3: stratum+ssl:// URL saved as TLS');
  ok(!sent.some(p => 'lastError' in p), 'read-only lastError is not sent back');
  await page.reload(); await page.waitForSelector('[data-testid=pool-0]'); await page.waitForTimeout(1500);
  ok((await page.inputValue('[data-testid=pool-0-mode]')) === 'SV1_TLS' && (await page.inputValue('[data-testid=pool-1-mode]')) === 'SV1_TLS_CUSTOM' && (await page.inputValue('[data-testid=pool-2-mode]')) === 'SV1_TLS', 'after a reload the dropdowns still show the saved TLS modes');
  ok((await page.inputValue('[data-testid=pool-1-cert]')) === PEM, 'certificate read back');
  await page.selectOption('[data-testid=pool-0-mode]', 'SV2'); await page.click('[data-testid=pool-save]'); await page.waitForTimeout(800);
  const w2 = (await (await fetch(U + '__writes')).json()).filter(x => x.m === 'PATCH' && x.p === '/api/system'); const s2 = JSON.parse(w2[w2.length - 1].body).pools.find(p => p.id === 0);
  ok(s2.stratumProtocol === 'SV2', 'Stratum V2 still selectable and saved');
  await page.selectOption('[data-testid=pool-0-mode]', 'SV1'); await page.click('[data-testid=pool-save]'); await page.waitForTimeout(800);
  const w3 = (await (await fetch(U + '__writes')).json()).filter(x => x.m === 'PATCH' && x.p === '/api/system'); const s3 = JSON.parse(w3[w3.length - 1].body).pools.find(p => p.id === 0);
  ok(s3.stratumProtocol === 'SV1' && s3.stratumTLS === 0, 'plain Stratum V1 still saved with TLS off');
  await page.screenshot({ path: `${OUT}/pools-page.png`, fullPage: true });
  ok(errs.length === 0, `no page errors ${errs.join('|')}`);
} finally { await browser.close(); srv.kill(); }
process.exit(fail ? 1 : 0);
