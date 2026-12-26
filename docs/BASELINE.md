# Baseline: the original game

Measured with `tools/legacy_probe.cpp`, which exists only in the commit that added this file, together
with the original sources. 40 games per scenario, 60 s cap.
Mode 0: idle target. Mode 1: AI against AI. Mode 2: target flying under thrust with regular turns.

```
mode 0: games 40, ended<60s 40, mean len 12.0s, AI missiles fired 40, bullets fired 1640 hits 468 hits-with-nonzero-dmg 0, max lock 1.00, max speed 38, state chase/engage/evade 16080/12720/0
mode 1: games 40, ended<60s 40, mean len 7.6s, AI missiles fired 40, bullets fired 1400 hits 498 hits-with-nonzero-dmg 0, max lock 1.00, max speed 33, state chase/engage/evade 11360/3640/3280
mode 2: games 40, ended<60s 0, mean len 60.0s, AI missiles fired 0, bullets fired 0 hits 0 hits-with-nonzero-dmg 0, max lock 0.00, max speed 42, state chase/engage/evade 125040/18960/0
thrust accel 4.29 u/s^2, AB accel 104.3
bullet dmg at rest int(0.77)
```
