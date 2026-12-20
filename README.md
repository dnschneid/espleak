# espleak simulation harness

Runs espleak's real `sensor_update` lambda against a simulated water meter: a rotating magnetic dipole seen by a 3-axis
magnetometer in an arbitrary orientation, with a static field offset, Gaussian noise, quantisation, a +/-2% sensor clock
and poll jitter. `gen.py` extracts the lambda from `espleak.yaml` and resolves its substitutions; `sim.cpp` stubs the
ESPHome entities and globals it touches and drives it.

    ./run.sh /path/to/espleak.yaml /tmp/out
    python3 summ.py /tmp/out/fin_rate_30_0.5.txt

`run.sh` runs every test over 5 seeds x 6 orientations. Single runs: `./sim <test> <seed> <orientation> [amplitude_uT]
[noise_sigma_uT]` after building, with `T=1` in the environment for debug logs.

| Test | What it does |
|---|---|
| `rate` | cold calibration, then counting error over 1000 cycles at a range of rates (`fin_rate_<amp>_<sigma>.txt`) |
| `backfwd` | 100 cycles forward, 50.5 back |
| `osc` | back-and-forth oscillation of +/-5 to 90 degrees |
| `still` | stopped for 10 minutes at 72 rotor angles |
| `leak` | time to the first count at 0.01 cycles/s |
| `drift` | field offset drifts by 0.5-4x the amplitude while flowing |
| `stilldrift` | offset jumps 0.5x the amplitude while stopped |
| `recal` | rotation direction is the same after a recalibration |
| `disabled` (run2.sh) | a sensor disabled with `sensor_x_enabled`, then 120 s of flow |
| `burst` | whether burstmon alarms during ramps to high rates |

Each run first calibrates from cold (15 s still, then 1 cycle/s of flow), and prints `CAL_FAIL` if calibration doesn't
complete. `results/` holds the output for the `single-sensor` branch at df25ddd; rerunning that version reproduces it
byte for byte.

## Two sensors

`run2.sh` does the same for the dual-sensor version: `sim2.cpp` runs the real `sensor_update`, `sensor_fault` and flow
(`sensor_flow`) lambdas, with two magnetometers at different positions and orientations watching one magnet, each with
its own offset, clock and poll timing.

    ./run2.sh /path/to/espleak.yaml /tmp/out2
    python3 summ2.py /tmp/out2

It runs the healthy suite (as above, plus an hour of slow leak) and then injects faults on sensor A and on sensor B
after calibration, with 300 s of flow at 2 cycles/s: `stuck` (frozen readings), `noise10` (10x noise), `collapse`
(amplitude drops to 10%, as if the sensor slipped away), `dead` (no samples), `drop` (20% of polls missed) and `weak`
(15% amplitude from the start). Finally, `deadrec` silences A, B or both (`which` 0, 1 or 2) for 60 s of flow, then
checks counting and status over 120 s after they recover. Single runs: `./sim2 <test> <seed> <orientation> [fault]
[0|1|2]`, with `V=1` for warnings. `results/dual-sensor/` holds the output for the `dual-sensor` branch at
42d8878.

The model is idealised: no iron distortion, rotor wobble or true multipole geometry, no I2C faults, and the noise and
amplitude figures are assumptions rather than measurements of a real meter.

Two environment variables change the dual-sensor model (both default to the reference settings): `POLL_MS` sets the
poll interval (default 5), and `LOCK_MS` makes a conversion that finishes during a read get lost, as the QMC5883L's
data register lock does (default 0, off). `POLL_MS=4 LOCK_MS=0.55` reproduces a real device's ~180 new samples per
250 polls; set the same `sensor_update_interval_ms` in the yaml you pass in.
