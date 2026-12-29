# Changelog

## Pending

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:

BUG FIXES:

## wax-3.4.3

Follow-up to `wax-3.4.2` for the voter rewards of `eosio.system`. ABI change: action `repairvoters`
removed; no table and no other action changes.

Before deploying, `deploy/wax-3.4.2/repair.py scan` must end with `CLEAN` on the chain concerned.
On a chain that has the `global.d` row (mainnet: `paused = 0`) the deploying transaction needs no
extra action. On a chain without it, voter claims stay paused, as under `wax-3.4.2`, until
`pausevclaims(false)` is called.

BREAKING CHANGES:

- `repairvoters` is removed. It settled the voter rows damaged before `wax-3.4.2`, and mainnet has
  none left (scan of all 2,781,834 voter rows on 2026-12-29). A row with a negative share or rate is
  still settled when its owner votes or changes its stake, but nobody else can settle it any more.
  A chain that has such rows must run `wax-3.4.2` and its repair first, and must not resume claims
  before that: a claim paid while damaged rows remain is paid too much.

IMPROVEMENTS:

- `init` writes the `global.d` row, not paused: a chain started on this code pays voter claims
  without a `pausevclaims(false)` call. An absent row still means paused, so the upgrade of an
  existing chain never resumes claims by itself. The two refusals a claim makes on its own
  (negative total rate, share above the total) are unchanged.
- Runbook for the claim pause: `docs/04_guides/15_runbook-voter-claim-pause.md`.
- Tests for the cases the `wax-3.4.2` review named: a damaged row that claims before it is settled,
  `delegatebw` and `undelegatebw` on a damaged row, `min_bps_voting_reward` above 1, a refused claim
  inside another contract's transaction, and the upgrade from `wax-3.4.2` with claims open and
  with claims paused.

## wax-3.4.2

Security fix for the voter rewards of `eosio.system`. ABI change: new actions `repairvoters` and
`pausevclaims`, new table `global.d`; no existing table or action changes.

BREAKING CHANGES:

- Voter claims (`voterclaim`, `claimgbmvote`) are refused until `pausevclaims(false)` has been
  called once. Call it in the transaction that deploys the code to keep claims open.
- Voter claims are also refused, whatever `pausevclaims` says, while `total_voteshare_change_rate`
  is negative ("voter claims are paused: the total vote share rate is negative") and when the
  claimer's share is larger than `total_unpaid_voteshare` ("vote share exceeds the total vote
  share"). Both mean damaged rows still wait for `repairvoters`; neither state exists once the
  repair is complete.

FEATURES:

- `repairvoters(voters)` settles voter rows whose recorded share or rate is negative and returns
  what they drained to `total_unpaid_voteshare`. No authority required.
- `pausevclaims(paused)` pauses or resumes voter claims (`eosio` authority). Rewards keep accruing.

IMPROVEMENTS:

BUG FIXES:

- An account that unregistered as a proxy while weight was still delegated to it, and then voted,
  got a negative `unpaid_voteshare_change_rate`. The rate outlived the delegation, so one stake
  could be cycled through many accounts until the global rate was negative and
  `total_unpaid_voteshare` fell to zero, at which point a single `voterclaim` took the whole
  voters bucket. The rate is now the weight of the voter's own stake.

## wax-3.4.1

Security fix for `eosio.msig` (WBP-2086). No ABI change. `eosio.system` is unchanged: this tag
builds the same `eosio.system` WASM as wax-3.4.0 (`7bb732e8…`), so nothing is redeployed to
`eosio`. The fix itself has been live on mainnet `eosio.msig` since 2026-11-11.

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:

BUG FIXES:

- `eosio.msig` accepts only canonically serialized proposed transactions (WBP-2086). The node
  authorises a proposal from its packed bytes and the contract then decodes the same bytes to
  send the actions; for some byte sequences the two did not read the same transaction, and
  `eosio.msig` is privileged, so the node does not check authority on what it sends. `propose`
  and `exec` now decode the transaction, encode it again and require the result to be byte for
  byte the input ("transaction is not canonically serialized"). `exec` runs the check too, so
  a non-canonical proposal stored before the upgrade is covered: it can be cancelled, not
  executed. Canonical proposals stored before the upgrade execute as before. No ABI,
  table or action change. Proposals with bytes after the transaction, which were silently
  ignored before, are now rejected; `cleos` and the standard SDKs do not produce them. Live on
  mainnet `eosio.msig` since 2026-11-11 (`239b0940…`, provenance in `.audit/README.md`); the
  tests run against that build as well as the build of this source.

## wax-3.4.0

Adds the configurable inflation policy (WBP-2035). ABI change: new action `setinflation` and new
table `global.c`; no action removed, and an upgrade with no configuration call issues exactly
what wax-3.3.3 did.

BREAKING CHANGES:

FEATURES:

- Configurable inflation (WBP-2035): the annual issuance rate and the producer : voter : savings
  split move from compile-time constants into a new `global.c` singleton and are set with
  `setinflation(annual_rate_bps, producers_bps, voters_bps, savings_bps)` (msig only, settles
  the buckets first). The row defaults to the pre-existing values (500 bps, 3000/4000/3000) and
  the continuous rate is derived as ln(1 + r) truncated to five decimals, so an upgrade changes
  no issuance and needs no configuration call. One `validate_inflation_policy()` now owns every
  bound the split depends on - the policy row (annual rate 0..1000 bps, shares summing to
  10000), the RNG rate (< 10000) and the standby split (weight <= 10000, slots <= 21) - and runs
  from `setinflation`, `setrngrate`, `setsbratio`, `setsbslot` and `setprodcnt`. `setrngrate`
  settles the buckets before storing, as `setsbratio` already did. A zero share or a zero rate
  is legal: `fill_buckets` skips the empty transfers instead of tripping eosio.token's
  positive-quantity check, so claims keep working. The dead upstream pay constants
  (`inflation_pay_factor`, `votepay_factor`, `default_*`, `min_pervote_daily_pay`,
  `inflation_precision`, `pay_factor_precision`) are removed. The static ratchet's C6-setter rule
  follows a `validate_*` helper that checks the stored field, with self-tests.

IMPROVEMENTS:

BUG FIXES:

## wax-3.3.3

Carries the two findings filed after wax-3.3.2 shipped (WCAP-SYS-2026-018 and -019) and the
post-review test-coverage and ratchet work; no mainnet-safety change, no ABI change.

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:

- Guard-branch test coverage (WBP-2027): every WPS field and state validator, the RAM action
  input guards, `init`, the privileged resource setters, `setparams`, `updtrevision`, name
  bidding and the WPS vote guards now have a test asserting their `check()` message.
  `test-coverage.py` also recognises the table-driven form the WBP-1998 tests use (a message
  bound to a variable and passed to `wasm_assert_msg`), and reports how many guards it
  counted that way. Tests and tooling only; no contract change.

- WCAP static ratchet (WBP-2030): the A1 rule classifies nodeos-native actions and
  empty receipt emitters itself instead of carrying them in `baseline.txt`; the baseline
  shrinks from 34 lines to 6 (`reqactivated` ×2, `bidrefund`, `weighted_votes`, and the two
  WBP-1998 dismissals), each of which is a real, reasoned acceptance. Rule precision only;
  no contract change and no score effect.

BUG FIXES:

- `eosio_global_state6::min_producer_vote_threshold` has a default (0.0), and the empty
  user-provided constructor is removed from `global5`, `global.a` and `global.b` (pinned by a
  `static_assert` that they stay aggregates), so a chain that starts without a global row elects
  on a defined vote floor instead of an indeterminate one (WBP-2031; closes WCAP-SYS-2026-018,
  Info). `global2`/`3`/`4` keep their constructors - `time_point` members have explicit
  constructors - and every scalar in them already carries an initializer. No effect on mainnet,
  which has the rows; no ABI change.
- `setminvote` and `setwpsstate` refuse a non-finite input with the same check: `+inf`
  passed the old `>= 0` / `> 0` checks and would have excluded every producer from the election,
  or trapped every WPS vote tally on the double-to-int64 conversion in `stake2vote`, until a
  second msig (WBP-2032; closes WCAP-SYS-2026-019, Low). Messages: "<field> must be a finite,
  non-negative number" (setminvote's was "cannot be negative"); `setwpsstate` also refuses a
  value beyond the 64-bit stake range.

## wax-3.3.2

Supersedes wax-3.3.1 before it reached mainnet: the same remediation set plus the one finding filed
after the tag, so the deployed contract carries every code fix of the 2026-09 review.

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:

- `deploy/system-contract.sh` replaces `deploy-system-contract.bash` (WBP-2025): reproducible
  tag build, unsigned `eosio.msig` proposals and a runbook generated from live chain state; no
  keys. Tooling only.

BUG FIXES:

- `setramrate` refuses more than `max_new_ram_per_block` (8,192 bytes per block, about 1.4 GB
  per day; mainnet runs 0) with a message that names the bound (WBP-2022; closes
  WCAP-SYS-2026-017). Previously
  any `uint16_t` was stored, and the maximum, 65,535, would have grown RAM supply by about 11 GB
  per day - 3.6% of today's pool - irreversibly, since `setram` only ever increases.
  `update_ram_supply` also computes `slots * rate` in 64 bits: the 32-bit product wrapped once
  a gap with no RAM-market action exceeded 2^32 / rate slots (9 hours at the old maximum),
  under-crediting the supply.

## wax-3.3.1

Security review performed internally using Claude (Anthropic) — Opus 5 for audit phases 0–5,
Fable 5.1 for remediation and reporting. Every entry below names its WCAP finding or ticket.

BREAKING CHANGES:

- The msig-only `removerefund` action is removed (WBP-2010; closes WCAP-SYS-2026-004 and
  -012). It has had no in-contract caller since GBM was removed in 2023 (`a1461f7`), no
  ricardian clause and no test. ABI change: after `setcode`, a transaction still naming it
  executes as a silent no-op (the dispatcher ignores an unimplemented action name), so any
  `eosio.msig` proposal carrying it must be cancelled before deploy and, if needed,
  re-proposed as a new reviewed action; decoding historical traces of the action needs the
  pre-removal ABI.

FEATURES:

IMPROVEMENTS:

- New test suite `eosio_guilds_tests` (WBP-2002): authorisation matrix and behaviour tests for
  the `guilds.oig` contract at `718903f`, run against its checked-in, sha256-pinned wasm/abi
  in `tests/test_contracts/guilds/`. Tests only; no contract change.

- The three remaining WPS reg/edit pairs (`regproposer`/`editproposer`, `regreviewer`/
  `editreviewer`, `regcommittee`/`edcommittee`) validate their inputs through one shared
  helper each instead of two inline copies (WBP-1998; the WCAP-SYS-2026-003 shape). No
  bound changed. Four messages did: the bio limit no longer says "description", the
  linkedin limit no longer says "linked URL", the empty-image-URL message says what is
  checked ("image URL should be more than 0 characters long", not "not a valid image
  URL"), and `edcommittee` and `rmvreviewer` use their pair's wording for a missing
  account ("committeeman account doesn't exist", "The reviewer account does not exist").

BUG FIXES:

- `editproposal` now enforces the same 30-day minimum `duration` as `regproposal`
  (WCAP-SYS-2026-003). Previously a PENDING proposal could be edited down to 1 day and
  its entire funding goal claimed within 24 hours of approval. Both actions now validate
  through one helper. Along the way: the `total_iterations` floor is 1 on both actions
  (edit had kept the pre-2020 value of 3); `editproposal`'s maximum-duration message is
  now "this proposal is over the maximum duration"; four length-limit messages now state
  the limit the check actually enforces; and `setwpsenv` rejects a
  `max_duration_of_funding` below 30.

- BP guild scores are capped at 100,000,000 (WCAP-SYS-2026-005): `setbpdefscore` rejects a
  larger default, and `get_bp_weight_multiplier` clamps any score read from the guilds table
  before computing the vote multiplier. The ceiling is 38x the largest live score, so no
  current multiplier changes. It bounds the magnitude of a bad value, not the ranking - a
  score near the ceiling still outweighs every live score - so the control over who writes
  the guilds table is unchanged by this. Zero remains valid.

- Three privileged setters compared an unsigned parameter with `>= 0`, which is always true
  (WCAP-SYS-2026-002). `setsbratio` and `setrngrate` now enforce only their real upper
  bounds, with messages that name the constant compared against; `setsbslot` accepts zero
  (disables standbys, as before) and gains a ceiling of 21, the same as the active schedule.
- `claimstandby` computes the payout in integers and clamps it to the standby bucket, as
  `collect_voter_reward` already did for the voters bucket (WCAP-SYS-2026-006). Filed as a
  missing safety net, not a demonstrated exploit: the old double arithmetic would have
  trapped rather than over-paid. A reward that rounds to zero is now refused before the
  bucket is touched instead of failing inside the token transfer.

- `global.total_producer_vote_weight` is clamped at zero alongside each producer's
  `total_votes` (WCAP-SYS-2026-007). Previously the per-producer value was clamped when
  floating-point residue drove it negative but the global accumulator was not, so after
  every vote was withdrawn the global read a large negative number (-2^56 on a test chain).
  The published value is unchanged until the first time the accumulator would have gone
  negative, which a chain with continuous voting never reaches; the field remains a running
  accumulator, not a recomputed sum. The proxy-weight path now clamps the per-producer
  value too, and the disabled `total_votes >= 0` assertion is restored.

- `cleanvotes` may not be run on a proposal that is taking votes, and only a reviewer of the
  proposal's committee may run it while the row exists (WCAP-SYS-2026-016). It edits voters'
  lists without touching the proposal's tally, so on a live proposal it let a re-vote count
  twice and left the voter unable to withdraw. Its range is now bounded by the voter table.
  `voteproposal` stores only the votes that were actually tallied, so a vote cast for a
  proposal that was not yet (or no longer) taking votes can no longer be subtracted later
  from a proposal that never received it.

- `regproposal` and `editproposal` now refuse a `funding_goal` that is not denominated in
  the core symbol at the core precision (WCAP-SYS-2026-011). Previously only `is_valid()`
  and `amount > 0` were checked, so a proposal in a foreign token, or in the core token at
  the wrong precision, could be registered, reviewed, voted on and approved, and failed only
  at `claimfunds` - leaving it APPROVED and unclaimable, removable only by the committee
  (`rejectfund`, then `rmvreject`) and never by the proposer. Both actions also require at
  least one minimum unit per instalment: `claimfunds` pays `funding_goal / total_iterations`
  with truncating division and `eosio.token` refuses a zero transfer, so a smaller goal
  reached the same approved-but-unclaimable state through arithmetic.

- `fill_buckets` computes its two scaled products in 128 bits (WCAP-SYS-2026-014). The
  producer/standby split `total_block_pay * active_producers * PAY_SPLIT_SCALE` wrapped
  `uint64` once a single fill covered about 4.7 days at mainnet supply - buckets fill only
  inside claims, so a chain halt of that length followed by the first claim credited the
  standby bucket with a wrong remainder, and `distribute_tokens * rng_rate` wrapped
  after about 30 days at the maximum permitted rate. No behaviour change for gaps that fit.

- The producer election reconciles the standby table on every run, including when the
  elected standby set is empty (WCAP-SYS-2026-013). Previously `setsbslot(0)` left the
  rows elected under the old setting active: they kept accruing standby share while
  standbys were disabled, could claim it, and took the refilled bucket ahead of the newly
  elected standbys when slots were re-enabled. A deactivated row still claims what it
  earned while active. `setsbslot` and `setsbratio` now settle the pay buckets under the
  split in force before changing it, so a new value applies from that point rather than
  to the whole unfilled interval.

- `claimfunds` computes the instalment cadence in 64 bits and applies it to a 64-bit time
  point (WCAP-SYS-2026-010). Previously `duration * seconds_per_day` was narrowed into a
  `uint32` and the instalment offset was added to a 32-bit `time_point_sec`, so a permitted
  but very long duration wrapped and made instalments claimable early. The voting-window
  check had the same 32-bit product and is computed in 64 bits too. Both `wpsenv` durations
  are capped at 36,500 days, and a proposal's duration is checked against that ceiling when
  it is registered or edited and again when funds are claimed.

## wax-2.10.12-3.0.0

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:
- voters reward bumped to 2%
- producers sorted by location
- genesis tokens no longer submitted on claimgbmprod nor claimgbmvote. GBM is over and these actions are equivament to claimrewards and voterclaim, respectively

BUG FIXES:

## wax-1.7.0-2.1.1

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:

BUG FIXES:
- fix more WPS checks

## wax-1.7.0-2.1.0

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:
- Deployment script

BUG FIXES:

## wax-1.7.0-2.0.2

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:

BUG FIXES:
- wps global stake tracking fix

BREAKING CHANGES:

## wax-1.7.0-2.0.1

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:
-relax wps checks

BUG FIXES:

BREAKING CHANGES:

FEATURES:
- Worker proposal system

IMPROVEMENTS:

BUG FIXES:

## (wax-1.7.0-1.3.0)

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:

BUG FIXES:

## wax-1.7.0-1.2.0

BREAKING CHANGES:
- [KEW-1650] Updated GBM rewards dispensing.

FEATURES:
- [KEW-1394] Token burn for unstaking

IMPROVEMENTS:

BUG FIXES:

## wax-1.7.0-1.1.0

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:
- [KEW-1468] Removed REX referencies.
- [KEW-1463] Clean up recommendations

BUG FIXES:

## wax-1.7.0-1.0.0

BREAKING CHANGES:
- [KEW-1396] Upgrade to 1.7.0-1.0.0.

FEATURES:

IMPROVEMENTS:

BUG FIXES:

## wax-1.5.2-1.1.2

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:

BUG FIXES:
- [KEW-1405] Fix for prod per block pay

## wax-1.5.2-1.1.1

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:
- [KEW-1348] README updated

BUG FIXES:

## wax-1.5.2-1.1.0

BREAKING CHANGES:

FEATURES:

IMPROVEMENTS:
- [KEW-1302] Retroactively award missing genesis awards

BUG FIXES:
