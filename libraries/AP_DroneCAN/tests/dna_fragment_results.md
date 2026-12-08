# DroneCAN DNA server: mixed fragment size test results

Target: ArduPilot/ardupilot PR 35582 (commits 8c763c0ec8, 92619a53da).
Test file: `libraries/AP_DroneCAN/tests/test_dna_fragments.cpp`
Run: `./waf --targets tests/test_dna_fragments && DNA_RESULT_FILE=out.md ./build/sitl/tests/test_dna_fragments`

## Scenario

- Node A and node B share the first 6 bytes of their 16 byte UID.
- A sends its first fragment. Both nodes see the echo and both match it.
- B queues a follow-up from that echo offset, but it arrives late.
- A sends 1 or 2 more fragments ("A frags before stale B").
- B's stale follow-up then reaches the server.
- A keeps going only while the echo still matches its own UID (as a real client would).

## Summary

| Code | PR unit tests | Cases | Fake UID stored | A stalled until timeout |
|---|---|---|---|---|
| Before PR (92619a53da~1) | SharedPrefixOverlappingFollowup FAILS | 50 | 14 | 8 |
| With PR (92619a53da) | Both pass | 50 | 14 | 0 |

## Findings

- The PR fixes the stall: a stale fragment that overflows 16 bytes no longer resets A's allocation.
- The PR does not change the fake UID cases. They exist before and after the PR.
- A fake UID is stored when the stale fragment exactly fills the remaining bytes (offset + len == 16).
  Example: A sends 4-6-6, stale B[4..10] lands at offset 10, giving A[0..10] + B[4..10].
- When the stale fragment fits but does not fill 16 bytes, the partial UID is corrupted.
  A sees a non-matching echo and restarts. No database write happens.
- With the standard 6-6-4 sizes on both nodes, no fake UID was seen.
  The only 6-6-4 A case with a fake UID was B using 6-4-6.
- Impact: the fake UID never matches a real node, so no node gets a wrong ID.
  It wastes a persistent database slot. Repeated races could fill the database.

## Results with PR

| A sizes | B sizes | A frags before stale B | Outcome | Server trace |
|---|---|---|---|---|
| 6-6-4 | 6-6-4 | 1 | OK, A allocated, stale B harmless | A[0+6] echo=6; A[6+6] echo=12; staleB[6+6] -> ignored; A[12+4] echo=16; ALLOCATED node 125 |
| 6-6-4 | 6-6-4 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+6] echo=12; A[12+4] echo=16; (A done before B)  |
| 6-6-4 | 4-6-6 | 1 | OK, A allocated, stale B harmless | A[0+6] echo=6; A[6+6] echo=12; staleB[6+6] -> ignored; A[12+4] echo=16; ALLOCATED node 123 |
| 6-6-4 | 4-6-6 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+6] echo=12; A[12+4] echo=16; (A done before B)  |
| 6-6-4 | 6-4-6 | 1 | **FAKE UID stored in database** | A[0+6] echo=6; A[6+6] echo=12; staleB[6+4] -> ACCEPTED; echo=16 ALLOCATED node 121 to UID 055152535455 A6A7A8A9AAAB B6B7B8B9;  |
| 6-6-4 | 6-4-6 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+6] echo=12; A[12+4] echo=16; (A done before B)  |
| 6-6-4 | 4-4-4-4 | 1 | OK, A allocated, stale B harmless | A[0+6] echo=6; A[6+6] echo=12; staleB[6+6] -> ignored; A[12+4] echo=16; ALLOCATED node 119 |
| 6-6-4 | 4-4-4-4 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+6] echo=12; A[12+4] echo=16; (A done before B)  |
| 6-6-4 | 5-5-6 | 1 | OK, A allocated, stale B harmless | A[0+6] echo=6; A[6+6] echo=12; staleB[6+6] -> ignored; A[12+4] echo=16; ALLOCATED node 117 |
| 6-6-4 | 5-5-6 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+6] echo=12; A[12+4] echo=16; (A done before B)  |
| 4-6-6 | 6-6-4 | 1 | **FAKE UID stored in database** | A[0+4] echo=4; A[4+6] echo=10; staleB[4+6] -> ACCEPTED; echo=16 ALLOCATED node 115 to UID 0B5152535455 A6A7A8A95455 B6B7B8B9;  |
| 4-6-6 | 6-6-4 | 2 | A allocated before stale B arrived | A[0+4] echo=4; A[4+6] echo=10; A[10+6] echo=16; (A done before B)  |
| 4-6-6 | 4-6-6 | 1 | **FAKE UID stored in database** | A[0+4] echo=4; A[4+6] echo=10; staleB[4+6] -> ACCEPTED; echo=16 ALLOCATED node 113 to UID 0D5152535455 A6A7A8A95455 B6B7B8B9;  |
| 4-6-6 | 4-6-6 | 2 | A allocated before stale B arrived | A[0+4] echo=4; A[4+6] echo=10; A[10+6] echo=16; (A done before B)  |
| 4-6-6 | 6-4-6 | 1 | **FAKE UID stored in database** | A[0+4] echo=4; A[4+6] echo=10; staleB[4+6] -> ACCEPTED; echo=16 ALLOCATED node 111 to UID 0F5152535455 A6A7A8A95455 B6B7B8B9;  |
| 4-6-6 | 6-4-6 | 2 | A allocated before stale B arrived | A[0+4] echo=4; A[4+6] echo=10; A[10+6] echo=16; (A done before B)  |
| 4-6-6 | 4-4-4-4 | 1 | partial UID corrupted, A must restart (no DB write) | A[0+4] echo=4; A[4+6] echo=10; staleB[4+4] -> ACCEPTED; echo=14 echo no longer matches A -> A restarts |
| 4-6-6 | 4-4-4-4 | 2 | A allocated before stale B arrived | A[0+4] echo=4; A[4+6] echo=10; A[10+6] echo=16; (A done before B)  |
| 4-6-6 | 5-5-6 | 1 | **FAKE UID stored in database** | A[0+4] echo=4; A[4+6] echo=10; staleB[4+6] -> ACCEPTED; echo=16 ALLOCATED node 108 to UID 135152535455 A6A7A8A95455 B6B7B8B9;  |
| 4-6-6 | 5-5-6 | 2 | A allocated before stale B arrived | A[0+4] echo=4; A[4+6] echo=10; A[10+6] echo=16; (A done before B)  |
| 6-4-6 | 6-6-4 | 1 | **FAKE UID stored in database** | A[0+6] echo=6; A[6+4] echo=10; staleB[6+6] -> ACCEPTED; echo=16 ALLOCATED node 106 to UID 155152535455 A6A7A8A9B6B7 B8B9BABB;  |
| 6-4-6 | 6-6-4 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+4] echo=10; A[10+6] echo=16; (A done before B)  |
| 6-4-6 | 4-6-6 | 1 | **FAKE UID stored in database** | A[0+6] echo=6; A[6+4] echo=10; staleB[6+6] -> ACCEPTED; echo=16 ALLOCATED node 104 to UID 175152535455 A6A7A8A9B6B7 B8B9BABB;  |
| 6-4-6 | 4-6-6 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+4] echo=10; A[10+6] echo=16; (A done before B)  |
| 6-4-6 | 6-4-6 | 1 | partial UID corrupted, A must restart (no DB write) | A[0+6] echo=6; A[6+4] echo=10; staleB[6+4] -> ACCEPTED; echo=14 echo no longer matches A -> A restarts |
| 6-4-6 | 6-4-6 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+4] echo=10; A[10+6] echo=16; (A done before B)  |
| 6-4-6 | 4-4-4-4 | 1 | **FAKE UID stored in database** | A[0+6] echo=6; A[6+4] echo=10; staleB[6+6] -> ACCEPTED; echo=16 ALLOCATED node 101 to UID 1B5152535455 A6A7A8A9B6B7 B8B9BABB;  |
| 6-4-6 | 4-4-4-4 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+4] echo=10; A[10+6] echo=16; (A done before B)  |
| 6-4-6 | 5-5-6 | 1 | **FAKE UID stored in database** | A[0+6] echo=6; A[6+4] echo=10; staleB[6+6] -> ACCEPTED; echo=16 ALLOCATED node 99 to UID 1D5152535455 A6A7A8A9B6B7 B8B9BABB;  |
| 6-4-6 | 5-5-6 | 2 | A allocated before stale B arrived | A[0+6] echo=6; A[6+4] echo=10; A[10+6] echo=16; (A done before B)  |
| 4-4-4-4 | 6-6-4 | 1 | partial UID corrupted, A must restart (no DB write) | A[0+4] echo=4; A[4+4] echo=8; staleB[4+6] -> ACCEPTED; echo=14 echo no longer matches A -> A restarts |
| 4-4-4-4 | 6-6-4 | 2 | OK, A allocated, stale B harmless | A[0+4] echo=4; A[4+4] echo=8; A[8+4] echo=12; staleB[4+6] -> ignored; A[12+4] echo=16; ALLOCATED node 97 |
| 4-4-4-4 | 4-6-6 | 1 | partial UID corrupted, A must restart (no DB write) | A[0+4] echo=4; A[4+4] echo=8; staleB[4+6] -> ACCEPTED; echo=14 echo no longer matches A -> A restarts |
| 4-4-4-4 | 4-6-6 | 2 | OK, A allocated, stale B harmless | A[0+4] echo=4; A[4+4] echo=8; A[8+4] echo=12; staleB[4+6] -> ignored; A[12+4] echo=16; ALLOCATED node 96 |
| 4-4-4-4 | 6-4-6 | 1 | partial UID corrupted, A must restart (no DB write) | A[0+4] echo=4; A[4+4] echo=8; staleB[4+6] -> ACCEPTED; echo=14 echo no longer matches A -> A restarts |
| 4-4-4-4 | 6-4-6 | 2 | OK, A allocated, stale B harmless | A[0+4] echo=4; A[4+4] echo=8; A[8+4] echo=12; staleB[4+6] -> ignored; A[12+4] echo=16; ALLOCATED node 95 |
| 4-4-4-4 | 4-4-4-4 | 1 | partial UID corrupted, A must restart (no DB write) | A[0+4] echo=4; A[4+4] echo=8; staleB[4+4] -> ACCEPTED; echo=12 echo no longer matches A -> A restarts |
| 4-4-4-4 | 4-4-4-4 | 2 | **FAKE UID stored in database** | A[0+4] echo=4; A[4+4] echo=8; A[8+4] echo=12; staleB[4+4] -> ACCEPTED; echo=16 ALLOCATED node 94 to UID 265152535455 A6A7A8A9AAAB 5455B6B7;  |
| 4-4-4-4 | 5-5-6 | 1 | partial UID corrupted, A must restart (no DB write) | A[0+4] echo=4; A[4+4] echo=8; staleB[4+6] -> ACCEPTED; echo=14 echo no longer matches A -> A restarts |
| 4-4-4-4 | 5-5-6 | 2 | OK, A allocated, stale B harmless | A[0+4] echo=4; A[4+4] echo=8; A[8+4] echo=12; staleB[4+6] -> ignored; A[12+4] echo=16; ALLOCATED node 93 |
| 5-5-6 | 6-6-4 | 1 | **FAKE UID stored in database** | A[0+5] echo=5; A[5+5] echo=10; staleB[5+6] -> ACCEPTED; echo=16 ALLOCATED node 92 to UID 295152535455 A6A7A8A955B6 B7B8B9BA;  |
| 5-5-6 | 6-6-4 | 2 | A allocated before stale B arrived | A[0+5] echo=5; A[5+5] echo=10; A[10+6] echo=16; (A done before B)  |
| 5-5-6 | 4-6-6 | 1 | **FAKE UID stored in database** | A[0+5] echo=5; A[5+5] echo=10; staleB[5+6] -> ACCEPTED; echo=16 ALLOCATED node 90 to UID 2B5152535455 A6A7A8A955B6 B7B8B9BA;  |
| 5-5-6 | 4-6-6 | 2 | A allocated before stale B arrived | A[0+5] echo=5; A[5+5] echo=10; A[10+6] echo=16; (A done before B)  |
| 5-5-6 | 6-4-6 | 1 | **FAKE UID stored in database** | A[0+5] echo=5; A[5+5] echo=10; staleB[5+6] -> ACCEPTED; echo=16 ALLOCATED node 88 to UID 2D5152535455 A6A7A8A955B6 B7B8B9BA;  |
| 5-5-6 | 6-4-6 | 2 | A allocated before stale B arrived | A[0+5] echo=5; A[5+5] echo=10; A[10+6] echo=16; (A done before B)  |
| 5-5-6 | 4-4-4-4 | 1 | **FAKE UID stored in database** | A[0+5] echo=5; A[5+5] echo=10; staleB[5+6] -> ACCEPTED; echo=16 ALLOCATED node 86 to UID 2F5152535455 A6A7A8A955B6 B7B8B9BA;  |
| 5-5-6 | 4-4-4-4 | 2 | A allocated before stale B arrived | A[0+5] echo=5; A[5+5] echo=10; A[10+6] echo=16; (A done before B)  |
| 5-5-6 | 5-5-6 | 1 | partial UID corrupted, A must restart (no DB write) | A[0+5] echo=5; A[5+5] echo=10; staleB[5+5] -> ACCEPTED; echo=15 echo no longer matches A -> A restarts |
| 5-5-6 | 5-5-6 | 2 | A allocated before stale B arrived | A[0+5] echo=5; A[5+5] echo=10; A[10+6] echo=16; (A done before B)  |

Total cases: 50, fake UID allocations: 14

## Rows that differ before the PR

| A sizes | B sizes | A frags before stale B | Outcome before PR |
|---|---|---|---|
| 6-6-4 | 6-6-4 | 1 | A stalled, retries after timeout |
| 6-6-4 | 4-6-6 | 1 | A stalled, retries after timeout |
| 6-6-4 | 4-4-4-4 | 1 | A stalled, retries after timeout |
| 6-6-4 | 5-5-6 | 1 | A stalled, retries after timeout |
| 4-4-4-4 | 6-6-4 | 2 | A stalled, retries after timeout |
| 4-4-4-4 | 4-6-6 | 2 | A stalled, retries after timeout |
| 4-4-4-4 | 6-4-6 | 2 | A stalled, retries after timeout |
| 4-4-4-4 | 5-5-6 | 2 | A stalled, retries after timeout |
