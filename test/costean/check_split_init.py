#!/usr/bin/env python3
"""Guard for the 1.2.0-costean.2 split-pool crash: split mode never runs the single-pool task that
allocates the share-timing table, so pool_split_init() must allocate it, and every lookup must be
NULL safe. Also: split JSON-RPC ids must come from the per-pool id blocks, not a bare send_uid++."""
import re, sys, pathlib
root = pathlib.Path(__file__).resolve().parents[2]
bad = 0
def t(rel): return (root / rel).read_text()
if 'request_timing_init()' not in t('main/pool_split.c'):
    print('FAILED: pool_split_init does not call request_timing_init()'); bad = 1
rt = t('components/stratum/request_timing.c')
if len(re.findall(r'!s_timings', rt)) < 3:
    print('FAILED: request_timing.c lookups must guard against a NULL table'); bad = 1
if 'static RequestTiming' in t('components/stratum/stratum_api.c'):
    print('FAILED: stratum_api.c owns a private timing table again'); bad = 1
for rel in ('main/tasks/stratum_split_task.c', 'main/tasks/asic_result_task.c'):
    s = re.sub(r'//[^\n]*|/\*.*?\*/', '', t(rel), flags=re.S)
    if re.search(r'rt->send_uid\s*\+\+', s):
        print(f'FAILED: {rel} uses rt->send_uid++ (use pool_split_alloc_uid)'); bad = 1
cj = t('main/tasks/create_jobs_task.c')
m = re.search(r'if \(pool_split_is_active\(\)\) \{(.*?)\n        \}\n\n        // Read protocol', cj, re.S)
if not m or 'ulTaskNotifyTake' not in m.group(1) or 'split_next_send_us' not in m.group(1):
    print('FAILED: the split job loop in create_jobs_task.c is not paced (costean.3: jobs every ~2 ms, every nonce diff 0)'); bad = 1
elif re.search(r'ASIC_set_version_mask\(GLOBAL_STATE, vmask\);\s*\n\s*generate_work', m.group(1)):
    print('FAILED: version mask written before every split job'); bad = 1
print('split init guard:', 'FAILED' if bad else 'ok')
sys.exit(bad)
