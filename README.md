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
| `burst` | whether burstmon alarms during ramps to high rates |

Each run first calibrates from cold (15 s still, then 1 cycle/s of flow), and prints `CAL_FAIL` if calibration doesn't
complete. `results/` holds the output for the `single-sensor` branch at df25ddd; rerunning that version reproduces it
byte for byte.

The model is idealised: no iron distortion, rotor wobble or true multipole geometry, no I2C faults, and the noise and
amplitude figures are assumptions rather than measurements of a real meter.
