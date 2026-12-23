# wax-3.4.2

Confidential until executed. Please execute before 2026-12-24 12:00 UTC.

1. `4tioi.waa` signs `propose.json`: one transaction that proposes `code342` and `wax342`.
   `cleos -u https://wax.greymass.com push transaction propose.json`
2. Two of `admin1.wax`, `admin2.wax`, `admin3.wax` approve **`wax342`**. `code342` needs no approval.
3. Execute **`wax342`**. Everything happens in that one transaction, or nothing does.

`wax342` raises `max_inline_action_size` to 800000, approves and executes `code342` (`setcode`, `setabi`, `pausevclaims(false)`), and sets the limit back to 300000.

| | sha256 |
|---|---|
| `eosio.system.wasm` | `ee0db88da0ea268f068c7798bf3fbcb4716b9f97a455dd0c2d258f0b8666a245` |
| `code342`, pinned in `wax342` | `72977d720b62fe0c3a249d528aa8f987adc4ffc3f03dce1798b8b79f4fae06a1` |
