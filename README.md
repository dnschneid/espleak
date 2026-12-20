# espleak

Whole-home leak detection and mitigation with ESPHome and magnetometers!

Inspired by https://github.com/tronikos/esphome-magnetometer-water-gas-meter/

Features:
 * Uses two QMC5883L sensors attached to your water meter to precisely monitor and report flow, and carries on with
   one if the other fails
 * Configurable to detect multiple thresholds of abnormal flow
 * Configurable to react to abnormal sensor behavior indicative of severely abnormal flow
 * Automatically signals an external valve to shut off water
 * Protection functionality operates entirely standalone
 * Automatic calibration of the sensors
 * Sensor resiliency features for reliable long-term operation


## How do I use this?

See the [example](example) directory for inspiration on installation. espleak uses all three axes of each
magnetometer, so the QMC5883Ls can be mounted in any orientation, as long as they're close enough to the meter's magnet
to see a strong signal. Each sensor works on its own, so their relative placement doesn't matter.

Once configured, the ESP32 operates autonomously. The on-board LED glows brighter for higher flows. If abnormal flow is
detected, the LED will blink and the GPIO output will signal to a connected water controller (or valve actuator) to shut
off water. Pressing the on-board button (or using the API) will reset any error conditions and allow the water to be
turned on again.

Several functional entities are exposed via the API:
 * The current flow rate
 * The accumulated total water
 * Whether a threshold is being approached (leak imminent)
 * Whether a threshold has been exceeded (leak detected)
 * A button to clear detected leaks and allow water to be turned on again

In addition, there are several diagnostic entities:
 * The monitor that triggered the leak mitigation (e.g., which threshold was exceeded)
 * A running count of sensor errors detected and mitigated
 * The current sample rate: new samples per second from the sensor in use
 * A status indicator for sensor failure, which may require recalibration or physical attention to resolve
 * The status of each sensor (e.g. `A: sampling noise, B: ok`; calibration shows `sampling noise`, then `calibrating`)
 * A button to trigger recalibration

There are some useful services too:
 * `disarm`: disarms the leak detectors for the specified number of seconds. Useful if you (or an automation) is about
   to activate something that suddenly pulls a lot of water, such as refilling a tank water heater or turning on a large
   irrigation system. Calling disarm with a duration of 0 will immediately re-arm.
 * `set_total`: resets the total to a chosen value (e.g. to match your water meter)

Finally, there are a few hidden entities that can be enabled as needed:
 * The on-board button status
 * A button to power-cycle the sensors (normally this is done automatically upon sensor error)
 * A number input to simulate additional flow, for testing thresholds

espleak will self-calibrate when first installed, and whenever the recalibrate button is pressed. Ensure no water is
flowing when calibration is triggered. After a minute you can run a small stream of water on a sink or flush a toilet
to complete calibration (or don't; calibration will advance whenever water next flows). The direction the water flows
while calibrating is taken as forward. Flow isn't counted until
calibration completes. If a sensor doesn't complete calibration, or is flagged with a weak signal, move it closer to
the magnet and recalibrate.


## How does it work?

The sensors watch the spinning magnet connected to the water meter's nutator. This nutator spins rapidly, signalling a
tiny fraction of a gallon each time it spins. As the magnet spins, the field it produces at each sensor sweeps around an
ellipse.

The ESP32 polls the sensors as quickly as possible. At calibration time, the detected sensor noise levels are used to
set the hysteresis level, and samples spread around the ellipse are used to find its center and its two axes. Projected
onto those axes, the field forms two signals 90 degrees apart, which are quadrature decoded to detect forward and
backwards spinning of the magnet. The center is tracked as it slowly drifts.

The spins are counted over time to interpret the flow rate. This, along with the accumulated rotations, are exposed via
API as metrics.

Each sensor is calibrated and decoded independently. Sensor A's counts are used while it's healthy, and sensor B's
otherwise. While both are healthy, their counts are compared: if they drift apart by more than `sensor_diverge_thresh`
quarter rotations, the sensor whose samples fit its calibration worse is flagged. A sensor is also flagged if it fails
calibration, or stops producing new samples for 30 seconds (a sensor that only repeats its last sample counts as
stopped, and is restarted). A flagged sensor is ignored until the sensors are recalibrated or the ESP32 restarts (or,
for one that stopped, until it produces samples again). The sensor failure indicator stays set until recalibration or a
restart, and the sensor status shows each sensor's current state. The comparison assumes the field at
both sensors cycles once per rotation of the magnet, as it does for the usual two-pole magnet. To take a sensor out of use (e.g., while
repairing it), set `sensor_a_enabled` or `sensor_b_enabled` to `'false'`; the other carries on alone.

On the ESP32, the flows are also compared against a set of thresholds. Exceeding the thresholds will advance a counter,
and once the allowed excursion time has elapsed, the ESP32 will assert a GPIO that signals an external water controller
(probably a valve actuator) to shut water off. The event is logged to the API and must be cleared either via a physical
button or via the API before the water controller is allowed to re-enable water.

In addition, if flow rate is so high that the rotations exceed the sample rate of the sensors, heuristics detect the
abnormal sensor data and will trigger the same mitigation mechanism.

See the yaml comments for more details on configuring the monitors.

To help with resiliency, the ESP32 power cycles the sensors if one stops responding (holding its I2C bus low while the
sensors are off, so they can't be back-powered through the pull-ups), and keeps trying every few seconds. If that
doesn't recover it within 30 seconds, it's flagged and espleak carries on with the other one. If the other one is
flagged too, the ESP32 reboots as a last resort (at most every 10 minutes). A detected leak stays latched across reboots and power
loss.

Leaks too slow to move the meter every `flow_interval_s` are still caught by monitors with a zero threshold, as long as
the meter moves at least every `flowmon_gap_s`.


## Upgrading

* espleak needs ESPHome 2026.5.0 or later, and no longer needs a modified copy of ESPHome.
* ESPHome 2026.1.0 removed API passwords. The example now uses API encryption with an `api_key` secret: generate one
  with `openssl rand -base64 32`, and re-add the device in Home Assistant with that key.
* If your config has its own `on_boot`, it must be in list form, or it will replace espleak's.
* The sensors recalibrate after upgrading to this version, and flow isn't counted until they finish, so disarm or keep
  an eye on things until then. The flow direction is now learned while calibrating, so `reverse_flow` is gone.
* `volume_per_quarter_rotation` for the Badger 25 used to be half of what it should be. If your config sets it to
  `0.25/198.334`, change it to `0.5/198.34`. The reported flow and total double, so also double any `flowmon_config`
  thresholds you chose from the old readings, and call `set_total` with your meter's reading.


## How do I test it?

Test the flow reporting by filling up a bucket in a fixture and timing how long it takes to fill up. The reported flow
during the fill should equal the volume of the bucket divided by the time it took to fill.

Test the flow-based leak response by enabling the flow simulator entity and increasing the flow until it is just below
the threshold of one of your entries. Then, turn on a fixture to push the flow over the limit and confirm the system
reacts after time has elapsed. You can shut off the fixture before time has elapsed to confirm that the timing resets.
Hitting the "clear leak" button will automatically zero out the flow simulator.

Testing the burst heuristics is more involved. The easiest way is to target a burst flow rate that can be quickly
achieved by something you control -- be it a garden hose nozzle, a washing machine, or even an irrigation system. Then,
increase the `sensor_update_interval_ms` setting until the flow rate is outside the measurable range of the sensors (see
the `flow_max` calculation). Once you've installed the updated image, you should be able to trigger the burst heuristics
by suddenly activating your flow source. You can try different update intervals to push the sensing into different
regions of operation. Remember to revert the update interval when you're done testing, otherwise your next shower will
be extremely short.


## Caveats?

Due to the 200Hz maximum sample rate, espleak may not suffice for larger homes. The exact thresholds are dependent on
what meter you have. For the Badger 25, for example, if you anticipate having >15 gallons/minute of normal water usage,
some of the detection features are diminished. Extreme flow mitigation won't be nearly as reliable if you expect >30
gallons/minute, and the system can't even correctly report flows above 60 gallons/minute, although it can still react to
abnormal flows beyond that. For a Badger 25, 2~3 baths is a reasonable limit. Larger homes may have larger meters,
though, so you should do the math.

You should understand how the system works and convince yourself that you have installed and configured all of the
requisite hardware and software correctly before relying on it to protect your property. You should test its behavior
regularly to confirm that the system is active and working, adjusting the sensor positions or recalibrating as
necessary. You should regularly check that the water controller is functional and able to shut off water.

This software is provided as-is, without warranty of any kind. The author is not liable for any damages or inconveniences caused by the function or non-function of this software. See
LICENSE for more disclaimers.
