# Recording Noise Research Log

Use this table when comparing `codex-pre-refactor-stable` against the current
working tree. Keep one row per experiment run.

| Branch / build | Boot type | Recordings | Noisy recordings | Character of noise | Key warnings / notes |
| --- | --- | --- | --- | --- | --- |
| codex-pre-refactor-stable | cold power cycle | 10 | 0 | clean baseline | |
| codex-main-split | cold power cycle | 10 | | | |
| codex-main-split | warm reboot | 10 | | | |
| codex-main-split | repeated record/stop cycles | 10 | | | |

## Suggested workflow

1. `idf.py fullclean`
2. Flash the target branch or working tree
3. Power cycle the board for the `cold` run
4. Save the serial log for each scenario
5. Mark whether each clip is `clean` or `noisy`
6. Compare ES8388 register dumps between the good and bad runs
