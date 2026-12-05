// Costean OS pool form helpers (pure, unit tested). Field names match bitaxeorg ESP-Miner v2.15.4
// PATCH /api/system { pools: [{ id, stratumURL, stratumPort, stratumUser, stratumPassword, ... }] }.

export const SLOTS = 4;

/** Protocol dropdown. One choice sets the stratum protocol and the TLS mode the firmware stores:
 *  SV1 = stratumProtocol SV1 + stratumTLS 0, SV1_TLS = SV1 + 1 (built-in CA bundle), SV1_TLS_CUSTOM = SV1 + 2
 *  (the pool's own certificate in stratumCert), SV2 = stratumProtocol SV2 (Noise encrypted, no TLS). */
export const MODES = [
  { value: 'SV1', label: 'Stratum V1' },
  { value: 'SV1_TLS', label: 'Stratum V1 + TLS' },
  { value: 'SV1_TLS_CUSTOM', label: 'Stratum V1 + TLS (custom cert)' },
  { value: 'SV2', label: 'Stratum V2' },
];
export const CERT_MAX = 3000;   // firmware limit for stratumCert
export function modeOf(protocol, tls) {
  if (protocol === 'SV2') return 'SV2';
  const t = Number(tls) || 0;
  return t === 1 ? 'SV1_TLS' : t === 2 ? 'SV1_TLS_CUSTOM' : 'SV1';
}
/** Typing stratum+ssl:// (or tls) in the URL box must never leave a plain-text pool: it upgrades "Stratum V1" to TLS.
 *  stratum+tcp:// with a TLS mode keeps TLS (the dropdown is the explicit choice, so there is no silent downgrade). */
export function modeForUrl(url, mode) {
  return mode === 'SV1' && parseUrl(url).tls === 1 ? 'SV1_TLS' : mode;
}
export const isTls = mode => mode === 'SV1_TLS' || mode === 'SV1_TLS_CUSTOM';

/** "stratum+tcp://host:3333" | "host:3333" | "host" -> { host, port, tls } (port/tls null when not given). */
export function parseUrl(input) {
  let s = String(input ?? '').trim();
  let tls = null;
  const m = /^([a-z0-9+.-]+):\/\//i.exec(s);
  if (m) { const sch = m[1].toLowerCase(); tls = sch.includes('ssl') || sch.includes('tls') ? 1 : 0; s = s.slice(m[0].length); }
  s = s.replace(/\/+$/, '');
  let port = null;
  const i = s.lastIndexOf(':');
  if (i > 0 && /^\d+$/.test(s.slice(i + 1))) { port = Number(s.slice(i + 1)); s = s.slice(0, i); }
  return { host: s, port, tls };
}

/** "bc1q...xyz.rig1" -> { address: "bc1q...xyz", worker: "rig1" }. Bitcoin addresses never contain a dot. */
export function splitUser(user) {
  const u = String(user ?? '');
  const i = u.indexOf('.');
  return i < 0 ? { address: u, worker: '' } : { address: u.slice(0, i), worker: u.slice(i + 1) };
}
export function joinUser(address, worker) {
  const a = String(address ?? '').trim(), w = String(worker ?? '').trim();
  return a && w ? `${a}.${w}` : a;
}

/** Form rows (one per slot) from /api/system/info. */
export function formFromInfo(info) {
  const src = Array.isArray(info?.pools) ? info.pools : [];
  return Array.from({ length: SLOTS }, (_, id) => {
    const p = src.find(x => x.id === id);
    const { address, worker } = splitUser(p?.stratumUser);
    return { id, url: p?.stratumURL || '', port: p?.stratumPort || 3333, address, worker, password: '',
      mode: modeOf(p?.stratumProtocol || 'SV1', p?.stratumTLS), cert: p?.stratumCert || '', splitPercent: p?.splitPercent ?? 0, existed: !!p?.stratumURL };
  });
}

export const isFilled = r => !!(String(r.url || '').trim() || String(r.address || '').trim());

/** Returns an error string or null. */
export function validateForm(rows, { primary = 0 } = {}) {
  for (const r of rows) {
    if (!isFilled(r)) { if (r.id === primary) return `Pool ${r.id + 1} is the main pool: enter its URL and your address.`; continue; }
    const { host, port } = parseUrl(r.url);
    if (!host) return `Pool ${r.id + 1}: enter the pool URL.`;
    if (/\s/.test(host)) return `Pool ${r.id + 1}: the URL can't contain spaces.`;
    const pt = port ?? Number(r.port);
    if (!Number.isInteger(pt) || pt < 1 || pt > 65535) return `Pool ${r.id + 1}: port must be 1-65535.`;
    if (r.mode === 'SV1_TLS_CUSTOM') {
      const c = String(r.cert || '').trim();
      if (!/-----BEGIN CERTIFICATE-----[\s\S]*-----END CERTIFICATE-----/.test(c)) return `Pool ${r.id + 1}: paste the pool's certificate (PEM, starting with -----BEGIN CERTIFICATE-----), or choose "Stratum V1 + TLS".`;
      if (c.length > CERT_MAX) return `Pool ${r.id + 1}: the certificate is too long (max ${CERT_MAX} characters). Paste only the CA or server certificate.`;
    }
    if (!String(r.address || '').trim()) return `Pool ${r.id + 1}: enter your wallet address or pool username.`;
    if (joinUser(r.address, r.worker).length > 255) return `Pool ${r.id + 1}: address + worker is too long.`;
    if (/\s/.test(joinUser(r.address, r.worker))) return `Pool ${r.id + 1}: address and worker can't contain spaces.`;
  }
  return null;
}

/** PATCH body. Sends only filled slots, each as the whole stored record with the edited fields
 *  (difficulty, V2 settings... are sent back unchanged so they are not reset; TLS mode and certificate come from the dropdown). */
export function buildPoolsBody(info, rows, splitOn) {
  const src = Array.isArray(info?.pools) ? info.pools : [];
  const pools = rows.filter(isFilled).map(r => {
    const orig = src.find(x => x.id === r.id) || {};
    const { host, port } = parseUrl(r.url);
    const mode = modeForUrl(r.url, r.mode || modeOf(orig.stratumProtocol, orig.stratumTLS));
    const o = { ...orig, id: r.id, stratumURL: host, stratumPort: port ?? (Number(r.port) || 3333), stratumUser: joinUser(r.address, r.worker),
      stratumPassword: r.password ? r.password : (orig.stratumURL ? '*****' : 'x'), stratumProtocol: mode === 'SV2' ? 'SV2' : 'SV1', splitPercent: Number(r.splitPercent) || 0 };
    delete o.lastError;   // read-only status from the miner
    delete o.tlsConnected;
    if (mode !== 'SV2') {   // SV2 has its own encryption: leave the stored TLS fields alone
      o.stratumTLS = mode === 'SV1_TLS' ? 1 : mode === 'SV1_TLS_CUSTOM' ? 2 : 0;
      o.stratumCert = mode === 'SV1_TLS_CUSTOM' ? String(r.cert || '').trim() : (orig.stratumCert ?? '');
    }
    return o;
  });
  return { poolSplitEnabled: !!splitOn, pools };
}
/** Slots the user emptied that held a pool before (cleared with DELETE /api/system/pools/{id}). */
export const clearedSlots = rows => rows.filter(r => r.existed && !isFilled(r)).map(r => r.id);

/** Compare what was sent with what the miner reports back. [] = everything stuck. */
export function verifyPools(info, sent) {
  const src = Array.isArray(info?.pools) ? info.pools : [];
  const bad = [];
  for (const s of sent) {
    const p = src.find(x => x.id === s.id);
    if (!p || p.stratumURL !== s.stratumURL || Number(p.stratumPort) !== Number(s.stratumPort) || p.stratumUser !== s.stratumUser
      || (s.stratumProtocol !== undefined && p.stratumProtocol !== s.stratumProtocol)
      || (s.stratumProtocol !== 'SV2' && s.stratumTLS !== undefined && Number(p.stratumTLS) !== Number(s.stratumTLS))) bad.push(s.id);
  }
  return bad;
}
