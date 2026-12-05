// Costean OS 1.2 helpers: profiles, schedules, pool split and rollup history. Pure functions, unit tested.
export const PROFILES = [
  { id: 'eco', label: 'Eco', blurb: 'Lower clock and voltage. Quieter, cooler, best J/TH.' },
  { id: 'stock', label: 'Stock', blurb: 'The board maker\'s default operating point.' },
  { id: 'turbo', label: 'Turbo', blurb: 'A modest step above stock. Still inside the safety limits.' },
  { id: 'custom', label: 'Manual', blurb: 'Your own frequency and voltage from Mining & Tuning (the default).' },
];
// Custom 1 / Custom 2: extra profiles the user can turn on, name and set (costean.5)
export const USER_PROFILES = [
  { id: 'user1', label: 'Custom 1', blurb: 'Your own extra profile.' },
  { id: 'user2', label: 'Custom 2', blurb: 'Your own extra profile.' },
];
export const EDITABLE = ['eco', 'stock', 'turbo', 'user1', 'user2'];
export const PROFILE_RANGE = { mhz: [400, 1000], mv: [1000, 1300] };
export const STOCK_POINT = { mhz: 525, mv: 1150 };   // the board maker's point; anything above needs the TURBO phrase
// names the user gave the profiles, from GET /api/costean status.profiles (set by the store on every refresh)
let NAMES = {};
export function setProfileNames(list) { NAMES = {}; for (const p of list || []) if (p?.id && p.name) NAMES[p.id] = p.name; }
export const profileLabel = id => NAMES[id] || [...PROFILES, ...USER_PROFILES].find(p => p.id === id)?.label || (id === 'none' ? 'No change' : id || '-');
/** Profiles to show / pick: Eco, Stock, Turbo, Manual, then Custom 1 / 2 when turned on, with the user's names and values. */
export function profileChoices(status) {
  const list = status?.profiles || [];
  const by = id => list.find(p => p.id === id);
  const base = PROFILES.map(p => ({ ...p, label: by(p.id)?.name || p.label, edited: !!by(p.id)?.edited }));
  const extra = USER_PROFILES.filter(p => by(p.id)?.enabled).map(p => ({ ...p, label: by(p.id)?.name || p.label, edited: true }));
  return [...base, ...extra];
}
export const aboveStock = op => !!op && (op.mhz > STOCK_POINT.mhz || op.mv > STOCK_POINT.mv);
/** Mirrors firmware checkProfilePoint602 / checkProfileName. Returns an error string or null. */
export function validateProfileEdit(e) {
  if (!Number.isInteger(e.mhz) || e.mhz < 400 || e.mhz > 1000) return 'frequency must be 400-1000 MHz';
  if (!Number.isInteger(e.mv) || e.mv < 1000 || e.mv > 1300) return 'core voltage must be 1000-1300 mV';
  const n = e.name ?? '';
  if (n.length > 12) return 'name is at most 12 characters';
  if (/["\\]/.test(n) || /[^\x20-\x7e]/.test(n)) return 'name: letters, digits, spaces and simple punctuation only';
  return null;
}
/** PATCH body for the profile editor: only what changed, per profile. rows = [{id, name, mhz, mv, enabled}] */
export function profilesPatch(rows, status) {
  const cur = Object.fromEntries((status?.profiles || []).map(p => [p.id, p]));
  const out = {};
  for (const r of rows) {
    const c = cur[r.id]; if (!c || !EDITABLE.includes(r.id)) continue;
    const d = {};
    if (r.mhz !== c.mhz || r.mv !== c.mv) { d.mhz = r.mhz; d.mv = r.mv; }
    const name = (r.name || '').trim();
    if (name !== c.name) d.name = name === c.defaultName ? '' : name;
    if (r.id.startsWith('user') && !!r.enabled !== !!c.enabled) d.enabled = !!r.enabled;
    if (Object.keys(d).length) out[r.id] = d;
  }
  return Object.keys(out).length ? { profiles: out } : null;
}
export const LCD_MODES = [['normal', 'Normal'], ['dim', 'Dim'], ['off', 'Screen off']];
export const DAYS = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'];
export const ALL_DAYS = 0x7f, WEEKDAYS = 0x3e, WEEKEND = 0x41;

export const hhmm = m => `${String(Math.floor(m / 60) % 24).padStart(2, '0')}:${String(m % 60).padStart(2, '0')}`;
export function parseHHMM(s) {
  const m = /^\s*(\d{1,2}):(\d{2})\s*$/.exec(s || ''); if (!m) return null;
  const h = +m[1], mi = +m[2]; return h < 24 && mi < 60 ? h * 60 + mi : null;
}
export function daysLabel(mask) {
  mask &= 0x7f;
  if (mask === ALL_DAYS) return 'Every day'; if (mask === WEEKDAYS) return 'Weekdays'; if (mask === WEEKEND) return 'Weekends'; if (!mask) return 'Never';
  return DAYS.filter((_, i) => mask & (1 << i)).join(', ');
}
export const toggleDay = (mask, i) => (mask ^ (1 << i)) & 0x7f;
export const windowMinutes = w => (w.end > w.start ? w.end - w.start : 1440 - w.start + w.end);
export const allDay = w => w.start === w.end;
export const crossesMidnight = w => w.end <= w.start;

/** Mirrors firmware Schedule::validate. Returns an error string or null. */
export function validateWindow(w) {
  if (!Number.isInteger(w.start) || !Number.isInteger(w.end) || w.start < 0 || w.start >= 1440 || w.end < 0 || w.end >= 1440) return 'times must be 00:00-23:59';
  if (!(w.days & 0x7f)) return 'pick at least one day';
  if ((!w.profile || w.profile === 'none') && (!w.lcd || w.lcd === 'normal')) return 'window changes nothing: pick a profile or a screen mode';
  if ((w.name || '').length > 19) return 'name is at most 19 characters';
  return null;
}
export function validateSchedule(windows) {
  if (windows.length > 8) return 'at most 8 windows';
  for (let i = 0; i < windows.length; i++) { const e = validateWindow(windows[i]); if (e) return `Window ${i + 1}: ${e}`; }
  return null;
}
/** Is the window active at local weekday (0=Sun) and minute? Overnight windows belong to the day they start. */
export function activeAt(w, wd, min) {
  if (!w.on) return false; const d = b => !!(w.days & (1 << ((b + 7) % 7)));
  if (w.end > w.start) return d(wd) && min >= w.start && min < w.end;
  return (d(wd) && min >= w.start) || (d(wd - 1) && min < w.end);
}
/** 7x24 coverage grid for the week preview: cell = {profile, lcd} of the winning window or null. */
const RANK = { eco: 1, stock: 2, custom: 3, turbo: 4, user1: 5, user2: 6 }, LRANK = { off: 2, dim: 1, normal: 0 };
export function weekGrid(windows) {
  const g = [];
  for (let d = 0; d < 7; d++) { const row = []; for (let h = 0; h < 24; h++) {
    let p = null, l = null; for (const w of windows) if (activeAt(w, d, h * 60 + 30)) {
      if (w.profile && w.profile !== 'none' && (p == null || RANK[w.profile] < RANK[p])) p = w.profile;
      if (w.lcd && w.lcd !== 'normal' && (l == null || LRANK[w.lcd] > LRANK[l])) l = w.lcd;
    } row.push(p || l ? { profile: p, lcd: l } : null); } g.push(row); }
  return g;
}
export const blankWindow = () => ({ on: true, days: ALL_DAYS, start: 23 * 60, end: 6 * 60, profile: 'eco', lcd: 'dim', name: 'Quiet night' });

/** Mirrors firmware PoolSplit effective weights: dead pools give their share to healthy ones in proportion. */
export function effectiveSplit(weights, healthy) {
  const n = weights.length; const live = weights.map((w, i) => healthy[i] ? w : 0); const sum = live.reduce((a, b) => a + b, 0);
  if (sum > 0) return largestRemainder(live.map(w => w * 100 / sum));
  const backups = healthy.map((h, i) => h ? i : -1).filter(i => i >= 0);
  if (!backups.length) return Array(n).fill(0);
  const e = Array(n).fill(0); backups.forEach(i => e[i] = 100 / backups.length); return largestRemainder(e);
}
export function largestRemainder(v) {
  const f = v.map(Math.floor); let rest = 100 - f.reduce((a, b) => a + b, 0);
  if (v.every(x => x === 0)) return f;
  const order = v.map((x, i) => [x - Math.floor(x), i]).sort((a, b) => b[0] - a[0] || a[1] - b[1]);
  for (let k = 0; rest > 0 && k < order.length; k++, rest--) f[order[k][1]]++;
  return f;
}
export const rejectPct = (acc, rej) => (acc + rej) ? rej * 100 / (acc + rej) : 0;
export const shortHost = u => String(u || '').replace(/^[a-z+]+:\/\//i, '').replace(/[:/].*$/, '');
/** Live TLS badge text from the miner's handshake flag (tlsConnected / activeTls): 1 = CA bundle, 2 = custom certificate.
 *  Never use the saved stratumTLS setting — that can be on while the socket is down or still connecting. */
export function tlsLiveLabel(v) {
  const n = Number(v) || 0;
  return n === 2 ? 'TLS (custom cert)' : n === 1 ? 'TLS' : '';
}
/** The pool the miner is mining on right now (split off). Follows the firmware's active pool, which moves to the
 *  fallback on failover and back to the main pool when it recovers; the configured order is never used to guess.
 *  Returns null while split mining is running (several pools) or when no pool is known. */
export function activePool(info) {
  if (!info || info.poolSplitActive) return null;
  const pools = (info.pools || []).filter(p => p.stratumURL);
  const fb = info.activePoolRole ? info.activePoolRole === 'fallback' : !!info.isUsingFallbackStratum;
  const idx = info.activePoolIndex != null && info.activePoolIndex >= 0 ? info.activePoolIndex : (fb ? info.secondaryPoolIndex : info.primaryPoolIndex);
  const p = pools.find(x => x.id === idx);
  if (!p) return null;
  return { id: p.id, host: shortHost(p.stratumURL), port: p.stratumPort, url: p.stratumURL, fallback: fb, role: fb ? 'fallback pool' : 'primary pool', tls: tlsLiveLabel(p.tlsConnected) };
}
/** Pool rows for the split page from Bitaxe /api/system/info (pools[] + poolSplitStats[]). Up to 4 weighted pools, 0 % pools are backups. */
export function poolRows(info) {
  const pools = (info?.pools || []).filter(p => p.stratumURL);
  const stats = info?.poolSplitStats || [];
  return pools.map((p, i) => {
    const s = stats.find(x => x.id === p.id) || {};
    const acc = s.sharesAccepted || 0, rej = s.sharesRejected || 0;
    return {
      i, id: p.id, host: shortHost(p.stratumURL), url: p.stratumURL, port: p.stratumPort, user: p.stratumUser, configured: true,
      weight: p.splitPercent || 0, backup: s.backup ?? !(p.splitPercent > 0),
      connected: !!s.connected, healthy: s.healthy ?? !!s.connected, inSplit: s.id != null,
      tls: tlsLiveLabel(p.tlsConnected),
      effective: s.effectivePercent ?? null, jobShare: s.jobShare ?? null, credited: s.creditedGhs ?? null,
      accepted: acc, rejected: rej, rej: rejectPct(acc, rej), diff: s.difficulty,
    };
  });
}
/** Mirrors firmware validation: when enabled, 2-4 pools with weight > 0 that sum to exactly 100. */
export function validateSplit(weights, enabled) {
  if (!enabled) return null;
  const w = weights.filter(x => x > 0);
  if (w.length < 2) return 'give at least two pools a share above 0 %';
  if (w.length > 4) return 'at most 4 pools can share the hashrate (others stay at 0 % as backups)';
  if (weights.some(x => !Number.isInteger(x) || x < 0 || x > 100)) return 'shares are whole numbers from 0 to 100';
  const sum = w.reduce((a, b) => a + b, 0);
  return sum === 100 ? null : `shares add up to ${sum} %, they must add up to 100 %`;
}
/** Even split across n weighted pools (largest remainder, so it always sums to 100). */
export const evenSplit = n => largestRemainder(Array(n).fill(100 / n));
/** PATCH /api/system body for the split page. Each pool object is sent whole (as read from the miner,
 *  password masked as ***** so the firmware keeps the stored one) because the firmware rewrites the full record. */
export function splitBody(info, weights, enabled) {
  const pools = (info?.pools || []).filter(p => p.stratumURL).map((p, i) => ({ ...p, stratumPassword: '*****', splitPercent: weights[i] ?? 0 }));
  return { poolSplitEnabled: enabled ? 1 : 0, pools };
}

/** Rollup history (15-minute points that survive a reboot) -> chart series. */
export function decodeRollup(h) {
  if (!h || !Array.isArray(h.ghs)) return { points: [], gaps: 0 };
  const step = (h.slotSec || 900) * 1000, t0 = (h.start || 0) * 1000; let gaps = 0;
  const points = h.ghs.map((g, i) => { if (g == null) gaps++; const fl = h.flags?.[i] || 0;
    return { t: t0 + i * step, ths: g == null ? null : g / 1000, w: h.watts?.[i] ?? null, chip: h.chipTemp?.[i] ?? null, vr: h.vrTemp?.[i] ?? null, jth: h.jth?.[i] ?? null,
      throttled: !!(fl & 1), failover: !!(fl & 2), scheduled: !!(fl & 4), tuned: !!(fl & 8) }; });
  return { points, gaps };
}
export function rollupSummary(points) {
  const ok = points.filter(p => p.ths != null); if (!ok.length) return null;
  const avg = k => ok.reduce((a, p) => a + (p[k] ?? 0), 0) / ok.filter(p => p[k] != null).length || 0;
  return { hours: ok.length / 4, avgThs: avg('ths'), avgW: avg('w'), avgJth: avg('jth'), maxChip: Math.max(...ok.map(p => p.chip ?? 0)),
    kwh: ok.reduce((a, p) => a + (p.w || 0) * 0.25, 0) / 1000, throttledH: ok.filter(p => p.throttled).length / 4, failoverH: ok.filter(p => p.failover).length / 4 };
}
/** Plain-language governor state. */
export function governorText(s) {
  if (!s) return { level: 'mute', text: 'Waiting for the miner' };
  const g = s.governor || {};
  if (!g.mining) return { level: 'mute', text: 'Not mining right now' };
  switch (g.state) {
    case 'throttled': return { level: 'warn', text: `Throttling: ${g.reason || 'over a limit'}. Clock lowered ${g.throttleSteps * (s.envelope?.stepMhz || 25)} MHz.` };
    case 'backed-off': return { level: 'warn', text: `Auto-tune backed off: ${g.reason || 'errors or heat'}. It will not retry that step.` };
    case 'tuning': return { level: 'ok', text: `Auto-tune testing +${g.tuneSteps * (s.envelope?.stepMhz || 25)} MHz.` };
    default: return { level: 'ok', text: g.reason ? g.reason[0].toUpperCase() + g.reason.slice(1) : 'Holding target. Headroom OK.' };
  }
}

/** Auto-tune searcher phase label and colour for the Lode UI. */
export const TUNER_GOALS = [
  { id: 'efficiency', label: 'Best efficiency', blurb: 'Holds voltage, climbs only while J/TH keeps falling, then trims voltage down.' },
  { id: 'hashrate', label: 'Most hashrate', blurb: 'Climbs until a heat, power or error wall, then trims voltage down.' },
  { id: 'power', label: 'Hashrate under a power cap', blurb: 'Same climb, but stops before your power cap (measured at the 5 V input).' },
];
export function tunerPhase(st) {
  const t = st?.tuner;
  if (!t || !t.enabled) return { id: 'off', pill: 'OFF', level: 'mute', text: 'Auto-tune is off' };
  const map = {
    searching: { pill: 'SEARCHING', level: 'ok', text: 'Measuring a candidate point' },
    trimming: { pill: 'TRIMMING', level: 'warn', text: 'Lowering voltage at the best clock' },
    locked: { pill: 'LOCKED', level: 'ok', text: 'Stable point found' },
    watching: { pill: 'WATCHING', level: 'ok', text: 'Re-checking the locked point' },
    backoff: { pill: 'BACKING OFF', level: 'warn', text: 'The last point was not stable' },
  };
  return { id: t.phase || 'off', ...(map[t.phase] || { pill: String(t.phase || 'OFF').toUpperCase(), level: 'mute', text: '' }) };
}
