#!/usr/bin/env python3
"""Read-only checks for the wax-3.4.2 proposals. Holds no keys, sends nothing.
  ./check.py            before proposing: what propose.json holds, against mainnet
  ./check.py chain      after proposing: the proposals on chain are propose.json; approvals
  ./check.py after      after exec: eosio runs the new code, the inline limit is restored
env: API (default https://wax.greymass.com), PROPOSER (default 4tioi.waa)"""
import hashlib, json, os, struct, sys, time, urllib.request

API = os.environ.get("API", "https://wax.greymass.com")
PROPOSER = os.environ.get("PROPOSER", "4tioi.waa")
WASM = "0f6cc4d64ec635833352efe3440817760038d2cfb93aedf14361c1eefff03952"
LIVE = "7bb732e861cbfb28adc148174782d4e6e40ce59d798e4fc471f7797492011cf6"   # wax-3.4.0
HERE = os.path.dirname(os.path.abspath(__file__))
CH = ".12345abcdefghijklmnopqrstuvwxyz"

def rpc(path, body):
    req = urllib.request.Request(API + path, json.dumps(body).encode(), {"User-Agent": "curl/8", "Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=40))
def rows(code, scope, table, limit=100):
    return rpc("/v1/chain/get_table_rows", {"code": code, "scope": scope, "table": table, "json": True, "limit": limit})["rows"]
def s2n(s):
    v = 0
    for i, c in enumerate(s[:12]): v |= CH.index(c) << (64 - 5 * (i + 1))
    return v | (CH.index(s[12]) & 15 if len(s) > 12 else 0)
def n2s(v):
    return "".join(CH[(v & 15) if i == 12 else (v >> (64 - 5 * (i + 1))) & 31] for i in range(13)).rstrip(".")
class Reader:
    def __init__(s, b): s.b = b; s.p = 0
    def take(s, n):
        x = s.b[s.p:s.p + n]; assert len(x) == n, "truncated"; s.p += n; return x
    def num(s, f): return struct.unpack("<" + f, s.take(struct.calcsize(f)))[0]
    def var(s):
        v = sh = 0
        while True:
            c = s.take(1)[0]; v |= (c & 0x7f) << sh; sh += 7
            if not c & 0x80: return v
    def name(s): return n2s(s.num("Q"))
    def levels(s): return [{"actor": s.name(), "permission": s.name()} for _ in range(s.var())]
    def actions(s): return [{"account": s.name(), "name": s.name(), "authorization": s.levels(), "data": s.take(s.var()).hex()} for _ in range(s.var())]
def load():        # propose.json -> {proposal name: (requested, transaction, its packed bytes)}
    outer = json.load(open(os.path.join(HERE, "propose.json")))
    out = {}
    for a in outer["actions"]:
        assert (a["account"], a["name"]) == ("eosio.msig", "propose") and a["authorization"] == [{"actor": PROPOSER, "permission": "active"}], "propose.json is not two eosio.msig proposals by " + PROPOSER
        r = Reader(bytes.fromhex(a["data"]))
        assert r.name() == PROPOSER
        name = r.name(); requested = r.levels(); start = r.p
        t = {"expiration": r.num("I"), "ref_block_num": r.num("H"), "ref_block_prefix": r.num("I"), "max_net_usage_words": r.var(), "max_cpu_usage_ms": r.num("B"), "delay_sec": r.var()}
        assert r.actions() == [], "context free actions"
        t["actions"] = r.actions()
        assert r.var() == 0 and r.p == len(r.b), "extensions or trailing bytes"
        out[name] = (requested, t, r.b[start:])
    assert sorted(out) == ["code342", "wax342"], "propose.json must hold code342 and wax342"
    return out
def params(g, **change):
    f = [("max_block_net_usage", "Q")] + [(n, "I") for n in ("target_block_net_usage_pct", "max_transaction_net_usage", "base_per_transaction_net_usage",
         "net_usage_leeway", "context_free_discount_net_usage_num", "context_free_discount_net_usage_den", "max_block_cpu_usage", "target_block_cpu_usage_pct",
         "max_transaction_cpu_usage", "min_transaction_cpu_usage", "max_transaction_lifetime", "deferred_trx_expiration_window", "max_transaction_delay",
         "max_inline_action_size")] + [("max_inline_action_depth", "H"), ("max_authority_depth", "H")]
    p = {n: int(g[n]) for n, _ in f}; p.update(change)
    return b"".join(struct.pack("<" + t, p[n]) for n, t in f).hex()
bad = []
def need(ok, text):
    print(("  ok    " if ok else "  FAIL  ") + text)
    if not ok: bad.append(text)

proposals = load()
(code_req, code, code_bytes), (wax_req, wax, wax_bytes) = proposals["code342"], proposals["wax342"]
code_hash = hashlib.sha256(code_bytes).hexdigest()
mode = sys.argv[1] if len(sys.argv) > 1 else "files"
g = rows("eosio", "eosio", "global", 1)[0]
live = rpc("/v1/chain/get_code_hash", {"account_name": "eosio"})["code_hash"]

if mode == "files":
    a = code["actions"]; w = wax["actions"]
    need(code_req == [{"actor": "eosio", "permission": "active"}], "code342 can only be approved by eosio@active, which wax342 does")
    need(wax_req == [{"actor": x, "permission": "active"} for x in ("admin1.wax", "admin2.wax", "admin3.wax")], "wax342 asks admin1.wax, admin2.wax, admin3.wax")
    need(code["delay_sec"] == 0 and wax["delay_sec"] == 0, "no delay")
    need([(x["account"], x["name"]) for x in a] == [("eosio", "setcode"), ("eosio", "setabi"), ("eosio", "pausevclaims")], "code342 is setcode, setabi, pausevclaims")
    d = bytes.fromhex(a[0]["data"])
    need(d[:10] == struct.pack("<QBB", s2n("eosio"), 0, 0) and hashlib.sha256(d[13:]).hexdigest() == WASM, "setcode is for eosio, WASM " + WASM[:16] + "...")
    need(a[1]["data"][:16] == struct.pack("<Q", s2n("eosio")).hex(), "setabi is for eosio")
    need(a[2]["data"] == "00", "pausevclaims(false): claims are governed by the contract's own refusals")
    need([(x["account"], x["name"]) for x in w] == [("eosio", "setparams"), ("eosio.msig", "approve"), ("eosio.msig", "exec"), ("eosio", "setparams")], "wax342 is setparams, approve, exec, setparams")
    need(all(x["authorization"] == [{"actor": "eosio", "permission": "active"}] for x in a + w), "every action is authorized by eosio@active only")
    need(w[0]["data"] == params(g, max_inline_action_size=800000), "first setparams: live parameters with max_inline_action_size 800000")
    need(w[3]["data"] == params(g), "last setparams: exactly the parameters live now (max_inline_action_size %s)" % g["max_inline_action_size"])
    ap = bytes.fromhex(w[1]["data"])
    need(ap == struct.pack("<QQQQ", s2n(PROPOSER), s2n("code342"), s2n("eosio"), s2n("active")) + bytes.fromhex(code_hash), "approve: %s/code342 as eosio@active, pinned to hash %s..." % (PROPOSER, code_hash[:16]))
    need(bytes.fromhex(w[2]["data"]) == struct.pack("<QQQ", s2n(PROPOSER), s2n("code342"), s2n("eosio")), "exec: %s/code342, executor eosio" % PROPOSER)
    exp = min(code["expiration"], wax["expiration"])
    need(exp > time.time() + 3600, "proposals expire %s UTC" % time.strftime("%Y-%m-%d %H:%M", time.gmtime(exp)))
    need(live == LIVE, "eosio runs wax-3.4.0 now (%s...)" % live[:16])
    acc = rpc("/v1/chain/get_account", {"account_name": PROPOSER})
    free = acc["ram_quota"] - acc["ram_usage"]
    need(free > len(code_bytes) + len(wax_bytes) + 4000, "%s has %d bytes of RAM free, the proposals need about %d" % (PROPOSER, free, len(code_bytes) + len(wax_bytes) + 2000))
    need(acc["net_limit"]["available"] > 2 * len(code_bytes), "%s has NET for a %d byte transaction" % (PROPOSER, len(code_bytes)))
    have = [r["proposal_name"] for r in rows("eosio.msig", PROPOSER, "proposal")]
    need("code342" not in have and "wax342" not in have, "the names code342 and wax342 are free")
elif mode == "chain":
    props = {r["proposal_name"]: r["packed_transaction"] for r in rows("eosio.msig", PROPOSER, "proposal")}
    appr = {r["proposal_name"]: [x["level"]["actor"] for x in r["provided_approvals"]] for r in rows("eosio.msig", PROPOSER, "approvals2")}
    for name, b in (("code342", code_bytes), ("wax342", wax_bytes)):
        need(name in props, name + " is proposed")
        if name in props: need(props[name] == b.hex(), name + " on chain is byte for byte the one in propose.json (sha256 %s...)" % hashlib.sha256(b).hexdigest()[:16])
    ok = [x for x in appr.get("wax342", []) if x in ("admin1.wax", "admin2.wax", "admin3.wax")]
    print("  wax342 approvals: %d of 2 %s" % (len(ok), " ".join(ok)))
    print("  code342 needs none: wax342 approves it as eosio, pinned to the hash above")
    need(live == LIVE, "eosio still runs wax-3.4.0 (%s...)" % live[:16])
elif mode == "after":
    need(live == WASM, "eosio runs " + live[:16] + "...")
    need(int(g["max_inline_action_size"]) == 300000, "max_inline_action_size is back at %s" % g["max_inline_action_size"])
    d = rows("eosio", "eosio", "global.d", 1)
    need(bool(d) and not d[0]["paused"], "pausevclaims(false) is recorded")
    r = float(g["total_voteshare_change_rate"])
    print("  total voteshare rate %.4e: %s" % (r, "claims are refused until repairvoters has run (./repair.py)" if r < 0 else "positive"))
else:
    sys.exit(__doc__)
print("ALL OK" if not bad else "NOT OK: %d check(s) failed" % len(bad)); sys.exit(1 if bad else 0)
