# wax-3.4.2

Confidential until executed. Please execute before 2026-12-24 12:00 UTC.

Needs `python3` and `cleos`. `check.py` and `repair.py scan` only read; nothing here holds a key.

1. `./check.py` must end with `ALL OK`: it decodes `propose.json` and compares it with mainnet.
2. `4tioi.waa` signs `propose.json`: one transaction that proposes `code342` and `wax342`.
   `cleos -u https://wax.greymass.com push transaction propose.json`
   Then `./check.py chain` must end with `ALL OK`: what is on chain is `propose.json`, byte for byte.
3. Two of `admin1.wax`, `admin2.wax`, `admin3.wax` approve **`wax342`**. `code342` needs no approval.
   `cleos -u https://wax.greymass.com multisig approve 4tioi.waa wax342 '{"actor":"admin2.wax","permission":"active"}' 294dbd2832f7e59547b018d6d6afdba2d3c8e705f22a662128d65280a26bbbcb -p admin2.wax@active`
4. Execute **`wax342`**. Everything happens in that one transaction, or nothing does.
   `cleos -u https://wax.greymass.com multisig exec 4tioi.waa wax342 -p admin2.wax@active`
   Then `./check.py after` must end with `ALL OK`.
5. Repair the damaged voter rows at once, from any account with about 3 s of CPU:
   `./repair.py push <account>` until it prints `CLEAN`. It can be run again at any point.

`wax342` raises `max_inline_action_size` to 800000, approves and executes `code342` (`setcode`, `setabi`, `pausevclaims(false)`), and sets the limit back to 300000.

From step 4 the contract refuses every voter claim while the total rate is negative, which is until
about 91% of the damaged rows are repaired, and after that any claim larger than the total. A claim
made between that point and the last repaired row is still paid from a total that is up to 10% short
(2.5% on 2026-12-23 22:00 UTC, growing with the time to the upgrade), so step 5 has to run to its end
without a pause. Rewards keep accruing while claims are refused.

| | sha256 |
|---|---|
| `eosio.system.wasm` | `0f6cc4d64ec635833352efe3440817760038d2cfb93aedf14361c1eefff03952` |
| `code342`, pinned in `wax342` | `b7b759408aec4cf47a65eb6b9f6cf5bca4411af7eff80a0a60351de271ba2315` |
| `wax342` | `294dbd2832f7e59547b018d6d6afdba2d3c8e705f22a662128d65280a26bbbcb` |

The test `eosio_voteshare_tests/mainnet_proposals_deploy_the_upgrade` runs `propose.json` on a chain
set up like mainnet (wax-3.4.0, the live `eosio.msig`, the live chain parameters, `eosio@active` as
two of three accounts) through propose, approve, exec and repair.
