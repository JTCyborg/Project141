# Security policy and destructive-operation safeguards

Project141 can eventually write boot sectors, partition tables and operating-system images. These operations can irreversibly destroy user data.

## Non-negotiable safeguards

1. No disk write during hardware discovery or network enrollment.
2. No implicit target selection by disk number, enumeration order or drive letter.
3. Present target model/identity, capacity and proposed layout before installation.
4. Require explicit user approval for the exact target and exact plan.
5. Bind approval to a one-time nonce, target fingerprint, plan digest and expiry.
6. Re-check target identity immediately before writing.
7. Verify downloaded artifacts before use and verify written data after installation.
8. Keep a recovery path and report partial progress after interruption.
9. Never store server credentials or signing private keys on the target.
10. Never expose an unrestricted shell through the agent protocol.

The remote AI server may propose a plan but cannot provide the user's approval. Safe defaults are non-destructive.
