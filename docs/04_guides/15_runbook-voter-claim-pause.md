---
content_title: Runbook — pausing voter reward claims
link_text: Runbook — pausing voter reward claims
---

# Runbook: pausing and resuming voter reward claims

Action: `pausevclaims(paused)` — `eosio` msig. Table: `global.d` (one row, one field `paused`).
Read the [overview](09_runbook-tokenomics-parameters.md) for the msig mechanics (`$API`, `$REQ`,
`$AUTH`, `$PROPOSER`).

This is an emergency switch, not a parameter. It exists because a voter reward is the voter's
share of a chain-wide total, so it is only correct while that total is the sum over all voter rows.
When that is in doubt, pausing claims stops money leaving `eosio.voters` while the cause is found.
It was added in `wax-3.4.2` for the incident of 2026-12-23 (see
[`deploy/wax-3.4.2/`](../../deploy/wax-3.4.2/README.md)).

## What the switch does

| State | `voterclaim`, `claimgbmvote` | Everything else |
|---|---|---|
| `paused = 0` | paid as usual | — |
| `paused = 1`, or no `global.d` row | refused: `voter claims are paused` | unchanged |

- **Nothing is lost while paused.** Shares keep accruing on every voter row and `eosio.voters`
  keeps filling. The first claim after the resume pays for the paused time as well.
- **Only voter claims are affected.** Producer pay (`claimrewards`), standby pay (`claimstandby`),
  voting, staking and the inflation split run as before.
- **A refused claim fails the whole transaction that carries it.** A contract that calls
  `voterclaim` inline (a staking pool, an auto-claim service, an `eosio.msig` proposal) fails as a
  whole with the same message until claims are resumed. Say so when you announce a pause.
- **An absent row means paused.** That is the state of a chain upgraded from code older than
  `wax-3.4.2`, which may hold damaged voter rows: someone has to decide to resume, after the scan
  below. A chain started on `wax-3.4.3` or later gets the row from `init`, not paused, and needs
  no call. Mainnet has had the row since the `wax-3.4.2` deployment: `paused = 0`.

Live: `paused = 0`, written 2026-12-23 22:24:32 UTC.

## Two refusals the contract makes on its own

They are independent of the switch and cannot be turned off:

| Refusal | Meaning |
|---|---|
| `voter claims are paused: the total vote share rate is negative` | `global.total_voteshare_change_rate < 0`. No voter row has a negative rate by the rules of the contract, so the total is not the sum over the rows. |
| `vote share exceeds the total vote share` | The claimer's share is larger than `global.total_unpaid_voteshare`. Paying it would take the whole bucket. |

Either one on mainnet is an incident: pause claims with this runbook and investigate. They are a
backstop: a share just below a total that is too small is still paid, and paid too much. Keeping
claims closed while the totals are wrong is what the switch is for.

## When to pause

- A scan of the voters table does not end with `CLEAN` (below).
- One of the two refusals above appears on mainnet.
- A defect in the reward accounting is reported and not yet understood.

Pausing needs one small action, so it is one proposal and two approvals. A contract fix needs a
build, a review and three proposals (the WASM is larger than `max_inline_action_size`). Pause
first, then fix.

## Checking the invariant

```bash
deploy/wax-3.4.2/repair.py scan      # reads every voter row, about four minutes on mainnet, no key needed
```

It must print `damaged rows (negative share or rate): 0`, a total rate and a total share equal to
the sums over the rows, and `CLEAN`. The script takes `API=<url>` for another chain.

**If the scan lists damaged rows**, the chain was upgraded from code older than `wax-3.4.2` and
never repaired. Since `wax-3.4.3` only the owner of such a row can settle it (by voting or by
changing its stake), and the owner is whoever damaged it. Keep claims paused, deploy `wax-3.4.2`,
run its repair (`deploy/wax-3.4.2/repair.py push`), scan until `CLEAN`, then deploy the current
release and resume.

## Procedure

1. Read the state:

   ```bash
   cleos -u $API get table eosio eosio global.d
   cleos -u $API get table eosio eosio global | jq '.rows[0] | {total_unpaid_voteshare, total_voteshare_change_rate, voters_bucket}'
   ```

2. Propose, approve (two of three), execute:

   ```bash
   cleos -u $API multisig propose pausevclaims "$REQ" "$AUTH" eosio pausevclaims '{"paused":true}' $PROPOSER 168 -p $PROPOSER@active
   cleos -u $API multisig review $PROPOSER pausevclaims
   cleos -u $API multisig approve $PROPOSER pausevclaims '{"actor":"admin1.wax","permission":"active"}' -p admin1.wax@active
   cleos -u $API multisig approve $PROPOSER pausevclaims '{"actor":"admin2.wax","permission":"active"}' -p admin2.wax@active
   cleos -u $API multisig exec $PROPOSER pausevclaims -p $PROPOSER@active
   ```

3. Verify: `global.d` shows `paused = 1`; a `voterclaim` is refused with `voter claims are paused`.
4. Announce: claims are paused, rewards keep accruing, nothing is lost, services that claim
   automatically will fail until the resume.

## Resuming

Resume only after the scan ends with `CLEAN` and the cause is fixed. The same proposal with
`'{"paused":false}'`. Verify with the first claim that follows: it pays, and the scan is still
`CLEAN` afterwards.

Refusals you can hit: `missing authority of eosio`.
