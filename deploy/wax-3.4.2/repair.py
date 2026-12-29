#!/usr/bin/env python3
"""Find and repair the voter rows wax-3.4.0 left with a negative share or rate.
  ./repair.py scan                    read-only: list the damaged rows, compare the totals (works before the upgrade)
  ./repair.py push <account> [perm]   on wax-3.4.2 only (wax-3.4.3 removes repairvoters): push repairvoters for every damaged row, scan again until CLEAN
repairvoters needs no authority over the rows: <account> only pays CPU (about 1.5 s for 34,000 rows) and NET.
push needs cleos with <account>'s key in an unlocked wallet. env: CLEOS (default cleos), API, BATCH (default 500)."""
import json, os, queue, subprocess, sys, threading, time, urllib.request, calendar

# API set: that endpoint only (it may be another chain). Otherwise the public mainnet endpoints.
HOSTS = [os.environ["API"]] if os.environ.get("API") else ["https://wax.greymass.com", "https://api.waxsweden.org", "https://wax.eosphere.io", "https://api.wax.alohaeos.com", "https://wax.eosusa.io"]
WASM = "0f6cc4d64ec635833352efe3440817760038d2cfb93aedf14361c1eefff03952"
HERE = os.path.dirname(os.path.abspath(__file__))
SHARDS, THREADS = 1024, 15

def rpc(path, body, prefer=0):
    err = None
    for attempt in range(30):      # public endpoints rate-limit: move to the next one
        try:
            req = urllib.request.Request(HOSTS[(prefer + attempt) % len(HOSTS)] + path, json.dumps(body).encode(), {"User-Agent": "curl/8", "Content-Type": "application/json"})
            return json.load(urllib.request.urlopen(req, timeout=40))
        except Exception as e:
            err = e; time.sleep(0.5 + 0.3 * attempt)
    raise RuntimeError("%s: %s" % (path, err))
def global_row():
    return rpc("/v1/chain/get_table_rows", {"json": True, "code": "eosio", "scope": "eosio", "table": "global", "limit": 1})["rows"][0]
def seconds(t):
    return calendar.timegm(time.strptime(t[:19], "%Y-%m-%dT%H:%M:%S")) + float("0" + t[19:] if t[19:] else 0)

def scan():
    """Every row of eosio/voters. Returns (damaged owners, report lines, clean)."""
    jobs = queue.Queue(); step = (1 << 64) // SHARDS
    for i in range(SHARDS): jobs.put((i * step, (i + 1) * step - 1))
    rows, failed, lock = {}, [], threading.Lock()
    def work(w):
        while True:
            try: lo, hi = jobs.get_nowait()
            except queue.Empty: return
            try:
                while True:
                    d = rpc("/v1/chain/get_table_rows", {"json": True, "code": "eosio", "scope": "eosio", "table": "voters", "limit": 1000, "key_type": "i64", "lower_bound": str(lo), "upper_bound": str(hi)}, w)
                    with lock:
                        for r in d["rows"]: rows[r["owner"]] = r
                    if not d.get("more") or not d.get("next_key"): break
                    lo = int(d["next_key"])
            except Exception as e:
                with lock: failed.append((lo, hi, str(e)))
    started = time.time()
    threads = [threading.Thread(target=work, args=(i,)) for i in range(THREADS)]
    [t.start() for t in threads]; [t.join() for t in threads]
    if failed: sys.exit("scan incomplete, %d ranges failed: %s" % (len(failed), failed[0][2]))
    g = global_row(); ref = seconds(g["total_unpaid_voteshare_last_updated"])
    damaged, rate_sum, share_sum, healthy_rate = [], 0.0, 0.0, 0.0
    for r in rows.values():
        u, rate, t = float(r["unpaid_voteshare"]), float(r["unpaid_voteshare_change_rate"]), r["unpaid_voteshare_last_updated"]
        rate_sum += rate
        share_sum += u + (0 if t.startswith("1970") else rate * (ref - seconds(t)))
        if u < 0 or rate < 0: damaged.append(r["owner"])
        else: healthy_rate += rate
    R, T = float(g["total_voteshare_change_rate"]), float(g["total_unpaid_voteshare"])
    rel = lambda a, b: abs(a - b) / max(abs(a), abs(b), 1e-300)
    sums_ok = rel(R, rate_sum) < 1e-5 and rel(T, share_sum) < 1e-5      # rows change while the scan runs
    lines = ["%d voter rows in %d s" % (len(rows), time.time() - started),
             "damaged rows (negative share or rate): %d" % len(damaged),
             "total rate   %.6e, sum over rows %.6e%s" % (R, rate_sum, "" if rel(R, rate_sum) < 1e-5 else "   DIFFERENT"),
             "total share  %.6e, sum over rows %.6e%s" % (T, share_sum, "" if rel(T, share_sum) < 1e-5 else "   DIFFERENT"),
             "voters bucket %.2f WAX" % (int(g["voters_bucket"]) / 1e8)]
    if R < 0:
        lines.append("the total share reaches zero %s UTC (rate without the damaged rows: %.4e)" % (time.strftime("%Y-%m-%d %H:%M", time.gmtime(ref + T / -R)), healthy_rate))
    return sorted(damaged), lines, not damaged and sums_ok and R >= 0 and T > 0

def push(auth):
    cleos = os.environ.get("CLEOS", "cleos").split() + ["-u", HOSTS[0]]
    live = rpc("/v1/chain/get_code_hash", {"account_name": "eosio"})["code_hash"]
    if live != WASM: sys.exit("eosio does not run the upgrade yet: " + live)
    size = int(os.environ.get("BATCH", "500"))
    for round_ in (1, 2, 3, 4):
        damaged, lines, clean = scan()
        print("\n".join(lines))
        if clean: print("CLEAN"); return
        if not damaged: print("no damaged rows, totals not settled yet: scanning again"); time.sleep(5); continue
        i = cpu = 0
        while i < len(damaged):
            batch = damaged[i:i + size]
            p = subprocess.run(cleos + ["push", "action", "eosio", "repairvoters", json.dumps({"voters": batch}), "-p", auth, "-j"], capture_output=True, text=True)
            out = p.stdout + p.stderr
            if p.returncode == 0:
                try: used = json.loads(p.stdout)["processed"]["receipt"]["cpu_usage_us"]
                except Exception: used = 0
                cpu += used; i += len(batch)
                print("ok   rows %d-%d of %d   %d us" % (i - len(batch) + 1, i, len(damaged), used), flush=True)
            elif "no damaged vote share" in out:
                i += len(batch); print("done already: rows %d-%d" % (i - len(batch) + 1, i), flush=True)
            elif size > 25 and any(x in out for x in ("deadline", "tx_cpu_usage_exceeded", "billed CPU time", "too much CPU", "leeway")):
                size //= 2; print("too much CPU for one transaction: batches of %d now" % size, flush=True)
            else:
                sys.exit("FAILED at row %d (%s), nothing lost, run push again:\n%s" % (i + 1, batch[0], out[-1500:]))
        print("round %d pushed, %.2f s of CPU; scanning again" % (round_, cpu / 1e6))
        time.sleep(3)
    sys.exit("NOT CLEAN after 4 rounds: run ./repair.py scan and read the differences")

if len(sys.argv) == 2 and sys.argv[1] == "scan":
    damaged, lines, clean = scan()
    json.dump(damaged, open(os.path.join(HERE, "damaged.json"), "w"))
    print("\n".join(lines)); print("CLEAN" if clean else "NOT CLEAN: %d rows to repair, listed in damaged.json" % len(damaged))
    sys.exit(0 if clean else 1)
elif len(sys.argv) in (3, 4) and sys.argv[1] == "push":
    push(sys.argv[2] + "@" + (sys.argv[3] if len(sys.argv) == 4 else "active"))
else:
    sys.exit(__doc__)
