---
content_title: About System Contracts
---

The EOSIO blockchain platform is unique in that the features and characteristics of the blockchain built on it are flexible, that is, they can be changed, or modified completely to suit each business case requirement. Core blockchain features such as consensus, fee schedules, account creation and modification, token economics, block producer registration, voting, multi-sig, etc., are implemented inside smart contracts which are deployed on the blockchain built on the EOSIO platform.

## System contracts defined in eosio.contracts

Block.one implements and maintains EOSIO open source platform which contains, as an example, the system contracts encapsulating the base functionality for an EOSIO based blockchain.

1. [eosio.bios](action-reference/eosio.bios)
2. [eosio.system](action-reference/eosio.system)
3. [eosio.msig](action-reference/eosio.msig)
4. [eosio.token](action-reference/eosio.token)
5. [eosio.wrap](action-reference/eosio.wrap)

## Key Concepts Implemented by eosio.system

1. [System](01_key-concepts/01_system.md)
2. [RAM](01_key-concepts/02_ram.md)
3. [CPU](01_key-concepts/03_cpu.md)
4. [NET](01_key-concepts/04_net.md)
5. [Stake](01_key-concepts/05_stake.md)
6. [Vote](01_key-concepts/06_vote.md)

## WAX extensions

1. [Architecture overview — election weighting, standby pay, the inflation split, WPS, RAM growth, vote weight](02_wax-extensions/01_architecture-overview.md)

## Operator runbooks (parameter changes by msig, no upgrade)

1. [Overview — formula, live values, interaction matrix, msig procedure](04_guides/09_runbook-tokenomics-parameters.md)
2. [Inflation rate and split — `setinflation`](04_guides/10_runbook-inflation.md)
3. [RNG payouts — `setrngrate`, ORNG hash allow-list](04_guides/11_runbook-rng-payouts.md)
4. [Standby producers — `setsbslot`, `setsbratio`](04_guides/12_runbook-standbys.md)
5. [Active producer count — `setprodcnt`, `setminbpvote`](04_guides/13_runbook-producer-count.md)
6. [Upgrading an allow-listed contract — `guilds.oig`, `orng.wax`](04_guides/14_runbook-allowlisted-contract-upgrade.md)
7. [Pausing voter reward claims — `pausevclaims`](04_guides/15_runbook-voter-claim-pause.md)

## Build and deploy
To build and deploy the system contract follow the instruction from [Build and deploy](03_build-and-deploy.md) section.