# wax-3.4.2

Deployed on mainnet `eosio` on 2026-12-23. This folder is the record of that deployment and the
tools that were used for it. Nothing here holds a key; `check.py` and `repair.py scan` only read.

| When (UTC) | What | Where |
|---|---|---|
| 22:20 | `4tioi.waa` proposed `code342` and `wax342` in one transaction, [`propose.json`](propose.json) | `eosio.msig` |
| 22:24:32 | `wax342` executed with the approvals of two of `admin1.wax`, `admin2.wax`, `admin3.wax` | trx `835ea90a27c17740881cd0275a616654214dd61c889162e4f883fbbd1d3049a2`, block 473153609 |
| 22:29:45 – 22:30:11 | `repairvoters` for all 33,725 damaged voter rows, 14 transactions by `head.oig` | `eosio` |

`wax342` raised `max_inline_action_size` to 800000, approved and executed `code342` (`setcode`,
`setabi`, `pausevclaims(false)`), and set the limit back to 300000, all in one transaction: the
WASM is larger than the 300000 bytes mainnet allows for an inline action.

| | sha256 |
|---|---|
| `eosio.system.wasm`, the code hash of `eosio` since then | `0f6cc4d64ec635833352efe3440817760038d2cfb93aedf14361c1eefff03952` |
| `code342`, pinned in `wax342` | `b7b759408aec4cf47a65eb6b9f6cf5bca4411af7eff80a0a60351de271ba2315` |
| `wax342` | `294dbd2832f7e59547b018d6d6afdba2d3c8e705f22a662128d65280a26bbbcb` |

From the upgrade to the repair the contract refused every voter claim ("voter claims are paused:
the total vote share rate is negative"). The first claim after the upgrade was paid at 22:35:06,
from totals that were again the sums over the voter rows.

## Checking it today

- `./check.py after` — `eosio` runs the WASM above, the inline limit is 300000, claims are not paused.
- `./repair.py scan` — reads every row of the voters table (about two minutes) and must end with
  `CLEAN`: no negative share or rate, both global totals equal to the sums over the rows.
- `deploy/system-contract.sh build wax-3.4.2` builds the tag in the pinned image; the WASM it
  writes has the hash above.

`repairvoters` exists in `wax-3.4.2` only; `wax-3.4.3` removes it. `./repair.py push` therefore
works against a chain that runs `wax-3.4.2` and nowhere else. `./repair.py scan` works against any
version; `API=<url> ./repair.py scan` reads another chain.

`./check.py` (no argument) and `./check.py chain` compared `propose.json` with mainnet before and
after the proposal; they fail now, because the proposals no longer exist. `./repair.py push
<account>` is what a repair would run; a clean scan leaves it nothing to do.

The test `eosio_voteshare_tests/mainnet_proposals_deploy_the_upgrade` runs `propose.json` on a chain
set up like mainnet (wax-3.4.0, the live `eosio.msig`, the live chain parameters, `eosio@active` as
two of three accounts) through propose, approve, exec and repair.
