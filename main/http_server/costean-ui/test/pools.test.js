import { describe, it, expect } from 'vitest';
import { parseUrl, splitUser, joinUser, formFromInfo, validateForm, buildPoolsBody, verifyPools, clearedSlots, modeOf, modeForUrl, MODES } from '../src/lib/pools.js';

const PEM = '-----BEGIN CERTIFICATE-----\nMIIBfake\n-----END CERTIFICATE-----';
const INFO = { pools: [
  { id: 0, stratumProtocol: 'SV1', stratumURL: 'public-pool.io', stratumPort: 3333, stratumUser: 'bc1qold.bitaxe', stratumPassword: '*****', stratumTLS: 0, stratumSuggestedDifficulty: 1000, stratumCert: '', stratumDecodeCoinbase: true, splitPercent: 0 },
  { id: 1, stratumProtocol: 'SV1', stratumURL: 'solo.ckpool.org', stratumPort: 3333, stratumUser: 'bc1qold.bitaxe', stratumPassword: '*****', stratumTLS: 2, stratumCert: PEM, stratumSuggestedDifficulty: 512, splitPercent: 0 }] };

describe('pool form', () => {
  it('parses urls', () => {
    expect(parseUrl('stratum+tcp://pool.example.com:4333')).toEqual({ host: 'pool.example.com', port: 4333, tls: 0 });
    expect(parseUrl('stratum+ssl://pool.example.com:443')).toEqual({ host: 'pool.example.com', port: 443, tls: 1 });
    expect(parseUrl(' pool.example.com ')).toEqual({ host: 'pool.example.com', port: null, tls: null });
  });
  it('splits and joins address.worker', () => {
    expect(splitUser('bc1qabc.rig1')).toEqual({ address: 'bc1qabc', worker: 'rig1' });
    expect(splitUser('user')).toEqual({ address: 'user', worker: '' });
    expect(joinUser(' bc1qabc ', ' rig1 ')).toBe('bc1qabc.rig1'); expect(joinUser('bc1qabc', '')).toBe('bc1qabc');
  });
  it('never sends empty slots (the costean.1/.2 bug: one empty slot made the miner reject the whole save)', () => {
    const rows = formFromInfo(INFO);
    rows[0].url = 'stratum+tcp://my-pool.example:3334'; rows[0].address = 'bc1qnew'; rows[0].worker = 'gamma';
    const b = buildPoolsBody(INFO, rows, false);
    expect(b.pools.map(p => p.id)).toEqual([0, 1]);
    expect(b.pools.every(p => p.stratumURL && p.stratumUser)).toBe(true);
    expect(b.pools[0]).toMatchObject({ stratumURL: 'my-pool.example', stratumPort: 3334, stratumUser: 'bc1qnew.gamma', stratumPassword: '*****', stratumTLS: 0, stratumSuggestedDifficulty: 1000 });
    expect(b.pools[1]).toMatchObject({ stratumTLS: 2, stratumSuggestedDifficulty: 512, stratumPassword: '*****' });   // untouched fields kept
  });
  it('new password and new slot', () => {
    const rows = formFromInfo(INFO); rows[2].url = 'third.example:3333'; rows[2].address = 'bc1qthird'; rows[0].password = 'secret';
    const b = buildPoolsBody(INFO, rows, false);
    expect(b.pools.find(p => p.id === 2)).toMatchObject({ stratumURL: 'third.example', stratumPort: 3333, stratumPassword: 'x' });
    expect(b.pools.find(p => p.id === 0).stratumPassword).toBe('secret');
  });
  it('validates', () => {
    const rows = formFromInfo(INFO); expect(validateForm(rows)).toBeNull();
    rows[0].address = ''; expect(validateForm(rows)).toMatch(/address/);
    const r2 = formFromInfo(INFO); r2[0].url = ''; r2[0].address = ''; expect(validateForm(r2)).toMatch(/main pool/);
    const r3 = formFromInfo(INFO); r3[0].url = 'host:99999'; expect(validateForm(r3)).toMatch(/port/);
  });
  it('verifies read-back and cleared slots', () => {
    const rows = formFromInfo(INFO); const b = buildPoolsBody(INFO, rows, false);
    expect(verifyPools(INFO, b.pools)).toEqual([]);
    rows[0].address = 'bc1qother'; expect(verifyPools(INFO, buildPoolsBody(INFO, rows, false).pools)).toEqual([0]);
    const r = formFromInfo(INFO); r[1].url = ''; r[1].address = ''; r[1].worker = ''; expect(clearedSlots(r)).toEqual([1]);
  });

  it('protocol dropdown offers Stratum V1 + TLS and maps to the stored fields', () => {
    expect(MODES.map(m => m.label)).toEqual(['Stratum V1', 'Stratum V1 + TLS', 'Stratum V1 + TLS (custom cert)', 'Stratum V2']);
    expect(modeOf('SV1', 0)).toBe('SV1'); expect(modeOf('SV1', 1)).toBe('SV1_TLS'); expect(modeOf('SV1', 2)).toBe('SV1_TLS_CUSTOM');
    expect(modeOf('SV2', 1)).toBe('SV2'); expect(modeOf(undefined, undefined)).toBe('SV1');
    const rows = formFromInfo(INFO);
    expect(rows[0].mode).toBe('SV1'); expect(rows[1].mode).toBe('SV1_TLS_CUSTOM'); expect(rows[1].cert).toBe(PEM);
  });
  it('TLS with the built-in CA bundle: stratumTLS 1, protocol SV1, and it reads back', () => {
    const rows = formFromInfo(INFO); rows[0].mode = 'SV1_TLS'; rows[0].port = 3336;
    const b = buildPoolsBody(INFO, rows, false);
    expect(b.pools[0]).toMatchObject({ stratumProtocol: 'SV1', stratumTLS: 1, stratumPort: 3336 });
    const back = { pools: b.pools.map(p => ({ ...p, stratumPassword: '*****' })) };
    expect(verifyPools(back, b.pools)).toEqual([]);
    expect(verifyPools(INFO, b.pools)).toEqual([0]);            // miner still reports plain TLS 0: flagged
    expect(validateForm(rows)).toBeNull();
    expect(formFromInfo(back)[0].mode).toBe('SV1_TLS');          // survives a reload of the form
  });
  it('custom certificate: needs a PEM, is sent as stratumTLS 2 + stratumCert', () => {
    const rows = formFromInfo(INFO); rows[0].mode = 'SV1_TLS_CUSTOM';
    expect(validateForm(rows)).toMatch(/certificate/);
    rows[0].cert = 'garbage'; expect(validateForm(rows)).toMatch(/BEGIN CERTIFICATE/);
    rows[0].cert = PEM + '\n'; expect(validateForm(rows)).toBeNull();
    rows[0].cert = '-----BEGIN CERTIFICATE-----\n' + 'A'.repeat(3000) + '\n-----END CERTIFICATE-----'; expect(validateForm(rows)).toMatch(/too long/);
    rows[0].cert = PEM + '\n';
    expect(buildPoolsBody(INFO, rows, false).pools[0]).toMatchObject({ stratumTLS: 2, stratumCert: PEM });
  });
  it('switching back to plain V1 sends TLS 0 and keeps the stored cert; V2 leaves TLS fields alone', () => {
    const rows = formFromInfo(INFO); rows[1].mode = 'SV1';
    expect(buildPoolsBody(INFO, rows, false).pools[1]).toMatchObject({ stratumProtocol: 'SV1', stratumTLS: 0, stratumCert: PEM });
    rows[1].mode = 'SV2';
    const o = buildPoolsBody(INFO, rows, false).pools[1];
    expect(o).toMatchObject({ stratumProtocol: 'SV2', stratumTLS: 2 });
  });
  it('a stratum+ssl:// URL never leaves a plain-text pool; stratum+tcp:// never downgrades a TLS choice', () => {
    expect(modeForUrl('stratum+ssl://x.example:443', 'SV1')).toBe('SV1_TLS');
    expect(modeForUrl('stratum+tls://x.example', 'SV1')).toBe('SV1_TLS');
    expect(modeForUrl('stratum+tcp://x.example', 'SV1_TLS')).toBe('SV1_TLS');
    expect(modeForUrl('x.example', 'SV2')).toBe('SV2');
    const rows = formFromInfo(INFO); rows[0].url = 'stratum+ssl://x.example:4333';   // mode still SV1: Save must still use TLS
    expect(buildPoolsBody(INFO, rows, false).pools[0]).toMatchObject({ stratumURL: 'x.example', stratumPort: 4333, stratumTLS: 1 });
    rows[0].mode = 'SV1_TLS'; rows[0].url = 'stratum+tcp://x.example:4333';
    expect(buildPoolsBody(INFO, rows, false).pools[0].stratumTLS).toBe(1);
  });
  it('does not send the read-only lastError back', () => {
    const info = { pools: [{ ...INFO.pools[0], lastError: 'TLS: x' }, INFO.pools[1]] };
    expect('lastError' in buildPoolsBody(info, formFromInfo(info), false).pools[0]).toBe(false);
    const info2 = { pools: [{ ...INFO.pools[0], tlsConnected: 1 }, INFO.pools[1]] };
    expect('tlsConnected' in buildPoolsBody(info2, formFromInfo(info2), false).pools[0]).toBe(false);
  });
});
