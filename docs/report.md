# Real-Time IoT Fall Detection and Monitoring

Technical report

- **Course:** IoT and Connected Systems, M1, ECE Paris
- **Team:** Nicolas Cholin, Falguni Wadhwana, Booja Rashmi Raj Kumar Priya, Rafael Rocha Barbosa, Tekem Jules, Samuel Omotomi
- **Date:** December 2026
- **Hardware:** three ESP32 boards, MPU6050, SSD1306 OLED, Python dashboard

> Educational prototype. It is not a certified medical or emergency alert device.

## Summary

We built a system that samples an inertial sensor at 100 Hz, detects possible falls with a four-state machine, and reports them over MQTT to a Python dashboard that stores and displays them.

What works and is evidenced in this report:

- The sensor and the OLED share one I2C bus and are both detected (`0x68` and `0x3C`), and the OLED shows the live state, including the alert.
- The resting acceleration magnitude read 0.94 g before calibration and stays within about 0.99 to 1.01 g after it.
- Three boards and a laptop exchange authenticated MQTT messages through a broker running on an ESP32.
- The sensor node reconnects by itself after a broker outage, with a 1 s to 30 s backoff.
- Controlled drops onto padding produced four alerts with unique, increasing event IDs, each stored once by the dashboard.

What is not yet measured: the labelled trial campaign with a confusion matrix, the latency distribution, and timed fault tests. Section 9 gives the protocol for them and section 9.2 reports the integration results we have. Appendix A lists every open item.

Two deviations from the brief were approved by the instructor because no Raspberry Pi was available: the broker is an ESP32 running the sMQTTBroker library, and detection runs on a second ESP32. Their consequences are stated in sections 2.1 and 11.

## Team and roles

| Member | Responsibility |
|---|---|
| Nicolas Cholin | Sampler node firmware: 100 Hz acquisition, calibration, raw batches and telemetry |
| Rafael Rocha Barbosa | Python dashboard and MQTT connection: collector, storage and Streamlit screen |
| Samuel Omotomi | OLED display, I2C wiring and hardware bring-up |
| Falguni Wadhwana | Broker ESP32: access point, MQTT accounts and authentication checks |
| Booja Rashmi Raj Kumar Priya | Logic node: detection state machine and event publication |
| Tekem Jules | Test protocol, fault tests and report |

## 1. Objective and scope

The system estimates possible fall events from a wearable-style inertial sensor and reports them to a local monitoring station over Wi-Fi and MQTT. A local OLED shows the sensor and alarm state, a broker routes the messages, and a Python dashboard stores them and shows charts, device status, and the event history.

An acceleration spike alone does not prove a fall. The detector combines an impact with a following period of stillness, and it was exercised on a padded surface. We make no clinical performance claim.

## 2. System architecture

![System architecture](img/architecture.svg)

*Figure 1. System architecture and message flow. The collector receives telemetry, status, state and event messages.*

### 2.1 Deviation from the brief

| Brief | This project | Consequence |
|---|---|---|
| Raspberry Pi with Mosquitto | ESP32 running sMQTTBroker, also acting as the Wi-Fi access point | Fewer broker features, listed in section 11 |
| One ESP32: sampling and fall logic | Two ESP32s: a sampler and a logic node | Detection depends on the network link between them |
| Router LAN | Private network created by the broker board | No internet, so no NTP time on the nodes |

The split between sampler and logic node keeps the 100 Hz sampling loop free of detection work, and it let two team members develop and flash in parallel. Its cost is that the OLED cannot show the detector state while the broker is unreachable. It shows `Logic: NO LINK` in that case and keeps showing the live acceleration and the link state.

### 2.2 Responsibilities

| Part | Responsibility |
|---|---|
| Sampler node | Read the IMU at 100 Hz, calibrate at rest, batch and publish raw samples, publish telemetry and status, draw the OLED |
| Broker | Authenticate clients and forward messages |
| Logic node | Run the state machine on the raw stream, publish its state, publish one event per confirmed alert |
| Collector (`coletar.py`) | Single MQTT subscriber: timestamp, validate, de-duplicate, write CSV |
| Dashboard (`painel.py`) | Read the CSV files only and display them |

## 3. Bill of materials

| Item | Qty | Purpose |
|---|---|---|
| ECE NeuroBoard S3 (ESP32-S3-WROOM-1) | 2 | Sampler node, logic node |
| ESP32 board | 1 | Broker and access point |
| MPU6050 breakout (GY-521) | 1 | 3-axis accelerometer and gyroscope, I2C |
| SSD1306 OLED, 128x64, I2C | 1 | Local display |
| Breadboard, jumper wires, USB cables | | Assembly |
| Laptop with Python 3.12 | 1 | Collector and dashboard |
| Padded surface | 1 | Safe impact trials |

## 4. Hardware integration

### 4.1 Pin map (sampler node)

| Signal | ESP32-S3 | MPU6050 | SSD1306 |
|---|---|---|---|
| 3.3 V | 3V3 | VCC | VCC |
| Ground | GND | GND | GND |
| SDA | GPIO 8 | SDA | SDA |
| SCL | GPIO 9 | SCL | SCL |

The brief's example uses GPIO 21 and 22. The ESP32-S3 module has no GPIO 22, and the Arduino default I2C pins for this board are 8 and 9. The bus runs at 400 kHz.

![Sampler node wiring](img/hw_wiring.jpg)

*Figure 2. Sampler node on the breadboard: MPU6050 wired to 3V3, GND, GPIO 8 and GPIO 9. The sensor's power LED is lit.*

![Complete sampler node with the OLED](img/hw_assembly.jpg)

*Figure 3. Complete sampler node: the OLED shares the four lines of the sensor. Its pin order is GND, VCC, SDA, SCL, which differs from the MPU6050, so each wire was checked against the printed labels.*

### 4.2 I2C scan

We ran the address scanner before writing any detection code, first with the sensor alone and then with the OLED added.

![I2C scan with the MPU6050 alone](img/i2c_scan_mpu.png)

*Figure 4. I2C scan with the MPU6050 alone: one device at 0x68.*

![I2C scan with both devices](img/i2c_scan_both.png)

*Figure 5. I2C scan with both devices: OLED at 0x3C and MPU6050 at 0x68.*

### 4.3 Troubleshooting record

| Symptom | Cause | Fix |
|---|---|---|
| No device found on GPIO 21/22 | The board is an ESP32-S3, not a classic ESP32 | Moved SDA and SCL to GPIO 8 and 9, selected "ESP32S3 Dev Module" |
| Upload failed, port not found | The native USB port appears as `usbmodem`, not `usbserial` | Selected the new port, enabled USB CDC On Boot |
| `Error 5` (bus timeout) at every address | Solder bridge across VCC, GND and SCL on the MPU6050 header held the clock line low | Reworked the joints so each pin is separate |
| "No I2C devices found" after the rework, power LED on | Poor contact on the data lines | Re-seated the sensor and jumpers until 0x68 answered |

A missing device gives a silent "not found", while a bus held low gives a timeout at every address. That difference is what pointed to a short and not to a wrong address.

![MPU6050 header with bridged solder joints](img/hw_solder_bridge.jpg)

*Figure 6. The MPU6050 before the rework. The solder on VCC, GND and SCL forms one blob, which produced the bus timeout.*

## 5. Data acquisition and calibration

### 5.1 Settings

| Setting | Value | Where |
|---|---|---|
| Sample rate | 100 Hz (10 ms period), in a dedicated FreeRTOS task | `SAMPLE_PERIOD_MS` |
| Accelerometer range | ±8 g | `setAccelerometerRange` |
| Gyroscope range | ±1000 °/s | `setGyroRange` |
| Sensor low-pass filter | 44 Hz | `setFilterBandwidth` |
| Units on the wire | milli-g and tenths of °/s, as integers | raw batch |
| Timestamp | `millis()` of the sampler at each read | raw batch |

The acceleration magnitude is `sqrt(ax² + ay² + az²)` in g. At rest it should read about 1 g in any orientation.

### 5.2 Resting magnitude before calibration

![Library example readings at rest](img/imu_basic_readings.png)

*Figure 7. Library example at rest: X 0.80, Y 0.11, Z -9.24 m/s². The magnitude is 9.28 m/s², which is 0.946 g.*

![Magnitude from our first sketch](img/magnitude_uncalibrated.png)

*Figure 8. Our first combined sketch, timestamp in ms and magnitude in g, sensor at rest and uncalibrated.*

Across three captures of this sketch the uncalibrated magnitude at rest ranged from 0.931 to 0.953 g. The sensor reads about 6% low.

### 5.3 Calibration

At startup the sampler averages 300 samples while still. It subtracts the mean gyro reading as bias, and it scales the accelerometer so the resting magnitude is 1 g.

![Calibration line on the serial monitor](img/calibration_connect.png)

*Figure 9. Startup of the sampler: resting magnitude 0.9436 g, scale factor 1.0598, gyro bias -6.15, 0.26, -0.38 °/s, then the MQTT connection.*

| Stage | Resting magnitude | Source |
|---|---|---|
| Library example, uncalibrated | 0.946 g | Figure 7 |
| First sketch, uncalibrated | 0.931 to 0.953 g | Figure 8 and two more captures |
| Calibration routine measurement | 0.9436 g | Figure 9 |
| After calibration, as received by the dashboard | about 0.99 to 1.01 g | Figure 15 |

The three uncalibrated measurements agree with each other, and the corrected stream sits on 1 g. The gyro bias of about 6 °/s on one axis is large enough to matter, because the detector treats rotation below 30 °/s as still.

A single resting orientation cannot separate the offset of each axis, so this is a magnitude correction only.

> **Pending.** Resting magnitude in two more orientations after calibration, and a plot of a drop from the raw 100 Hz stream.

### 5.4 Sampling regularity

The raw batches carry the time offset of each sample, which lets us check the real sampling interval.

![Collector terminal showing raw batches](img/collector_terminal.jpg)

*Figure 10. Collector output with raw batches. The `t_ms` arrays show the time offset of each of the 10 samples in a batch.*

Most batches show the expected `[0, 10, 20, ... 90]`. About every 250 ms a batch shows a gap of 37 to 38 ms followed by samples 3 to 4 ms apart, for example `[0, 11, 21, 58, 62, 65, 68, 71, 80, 90]`. The period matches the OLED refresh (`OLED_REFRESH_MS` = 250): a full redraw holds the shared I2C bus, the sensor read waits, and the sampling task then catches up.

Consequences:

- The average rate stays at 100 Hz and no sample is lost, because each sample carries its own timestamp.
- A very short impact peak that falls inside a gap could be under-measured.
- The firmware already pauses the redraw while the detector is in CANDIDATE or VERIFY, so the windows that decide an alert are not affected. The first impact sample, in NORMAL, is.

Moving the OLED to a second I2C bus or redrawing only the changed text would remove the gaps. This is listed as future work.

### 5.5 OLED

The normal screen shows the title with the node ID, `Accel` in g, the `Logic` state, the `MQTT` link (`OK`, `OFFLINE`, `NO WIFI`), the measured rate, and the backlog size. The alert screen shows `Peak` in g and `POSSIBLE FALL`. The display never calls a candidate a confirmed medical event.

![OLED screens](img/oled_states.jpg)

*Figure 11. The four OLED screens on the running node. In (b) the node is connected to the broker and sampling at 100 Hz while the logic node is not running, so the display stays informative without the detector. In (d) the alert shows the measured peak, 7.48 g.*

## 6. Event detection

### 6.1 Why not a single threshold

A lone threshold on magnitude fires on bumps, shakes, and jumps, and it misses soft landings. The detector therefore asks for two pieces of evidence in sequence: an impact, then stillness.

### 6.2 State machine

![Detector state machine](img/state_machine.svg)

*Figure 12. Detector state machine with the starting parameter values.*

| State | Behaviour |
|---|---|
| NORMAL | Waits for a magnitude above the impact threshold |
| CANDIDATE | Lets the impact and bounces finish, keeping the highest acceleration and rotation peaks |
| VERIFY | Counts samples that are "still": magnitude within `STILL_G` of 1 g and rotation below `STILL_DPS` |
| ALERT | Publishes one event, holds the alert and ignores new impacts during the cooldown |

### 6.3 Parameters

| Constant | Value | Meaning |
|---|---|---|
| `IMPACT_G` | 2.5 g | Magnitude that starts a candidate |
| `SETTLE_MS` | 500 ms | Wait after the impact before judging |
| `VERIFY_MS` | 2000 ms | Observation window |
| `STILL_G` | 0.15 g | Allowed deviation from 1 g |
| `STILL_DPS` | 30 °/s | Allowed rotation rate |
| `STILL_RATIO` | 0.8 | Fraction of the window that must be still |
| `COOLDOWN_MS` | 5000 ms | Alert hold time |

These are the starting values, used for every result in this report. The algorithm version string is `baseline-1`.

Two implementation choices matter for correctness:

- All timing uses the timestamp carried by each sample, not the logic node's own clock. After an outage the sampler sends its backlog late, and the sample timestamps keep the windows correct.
- The event counter is stored in flash and only increases, so event IDs stay unique across reboots.

By design an alert is raised no sooner than `SETTLE_MS + VERIFY_MS` = 2.5 s after the impact. This matters for the latency discussion in section 9.4.

## 7. MQTT design

### 7.1 Broker

- Library: sMQTTBroker 0.1.9 on an ESP32, MQTT 3.1.1, TCP port 1883.
- Network: the broker board is a Wi-Fi access point (`fall-broker`), address `192.168.4.1`.
- Authentication: every connection must present one of two accounts. Other logins are refused.

| Account | Used by |
|---|---|
| `esp32_node` | Sampler node and logic node |
| `dashboard` | Python collector |

Passwords are kept out of the repository. Each sketch reads a local `config.h` and the collector reads a local `.env`. Both are in `.gitignore`, and the repository holds `config.example.h` and `.env.example` templates.

### 7.2 Broker verification

We repeated the brief's smoke test with an independent MQTT client (MQTTX) on a laptop, connected to the broker at `192.168.4.1:1883`.

![MQTTX client publishing the test event](img/mqttx_smoke_test.jpg)

*Figure 13. Independent client publishing `{"event_id":"test-001","state":"TEST"}` on `iot/fall/node01/event`.*

The collector, a separate client on a separate account, received and stored the message (first row of Figure 16). The test message was then published several more times with the same ID, and the dashboard kept a single `test-001` row. This verifies both the broker path between independent clients and the duplicate filter.

> **Pending.** Broker serial log showing an accepted login and a refused one, and the refusal of an anonymous connection.

### 7.3 Topics

| Topic | Publisher | QoS | Retained | Rate | Content |
|---|---|---|---|---|---|
| `iot/fall/node01/raw` | Sampler | 0 | No | 10 msg/s | 10 samples per message |
| `iot/fall/node01/telemetry` | Sampler | 0 | No | 2 Hz | Summary of the last 0.5 s |
| `iot/fall/node01/status` | Sampler | 0 | Yes | Every 5 s | Online flag, firmware, link and health counters |
| `iot/fall/node01/state` | Logic node | 0 | Yes | 1 Hz and on change | Detector state for the OLED |
| `iot/fall/node01/event` | Logic node | 1 | No | Per alert | Possible fall with ID and evidence |

Differences from the brief's table: `raw` and `state` exist because detection runs on a second board. `status` is QoS 0 where the brief suggests QoS 1. The optional `config` topic is not implemented. Fall events are not retained, so an old alarm cannot be mistaken for a new one.

### 7.4 Message schemas (schema_version 1)

**Event**, `iot/fall/node01/event`. The peak, motion and gyro values are those of our first recorded event. `device_uptime_ms` and `still_ratio` are illustrative:

```json
{
  "schema_version": 1,
  "device_id": "node01",
  "event_id": "node01-000001",
  "device_uptime_ms": 1920000,
  "timestamp_utc": null,
  "state": "POSSIBLE_FALL",
  "accel_peak_g": 5.8,
  "post_impact_motion_g": 0.006,
  "gyro_peak_dps": 300.8,
  "still_ratio": 0.97,
  "algorithm_version": "baseline-1"
}
```

| Field | Type | Meaning |
|---|---|---|
| `event_id` | string | `<device>-<6 digit counter>`, unique and increasing |
| `device_uptime_ms` | integer | Sampler clock at the impact sample |
| `timestamp_utc` | null | No synchronized clock on this network. The collector adds its receive time |
| `accel_peak_g` | number | Highest magnitude during the impact |
| `post_impact_motion_g` | number | Mean absolute deviation from 1 g during the verify window |
| `gyro_peak_dps` | number | Highest rotation rate during the impact |
| `still_ratio` | number | Fraction of verify samples judged still (our extension to the brief's schema) |

**Telemetry**: `schema_version`, `device_id`, `seq`, `device_uptime_ms`, `timestamp_utc`, `accel_mag_g`, `accel_mag_mean_g`, `accel_mag_max_g`, `gyro_max_dps`, `samples`, `state`, `rssi_dbm`.

**Status**: `schema_version`, `device_id`, `online`, `role`, `firmware_version`, `ip`, `rssi_dbm`, `device_uptime_ms`, `timestamp_utc`, `time_synced`, `sample_rate_hz`, `i2c_errors`, `queue_overflows`, `raw_batches_sent`, `raw_backlog`, `raw_batches_dropped`, `mqtt_reconnects`.

**State**: `state` (`NORMAL`, `CANDIDATE`, `VERIFY`, `ALERT`), `alert` (boolean), `last_peak_g`.

**Raw**: `schema_version`, `device_id`, `seq`, `t0_ms`, `epoch_ms`, `t_ms[10]` (offsets from `t0_ms`), `a_mg[30]`, `g_ddps[30]`. About 550 bytes, so every MQTT client uses a 1024-byte buffer. Figure 10 shows real raw and telemetry messages.

### 7.5 Reconnection and buffering

- Sampling is not blocked by reconnection: the IMU task keeps running on its own core while the main loop retries.
- MQTT retries back off from 1 s, doubling to a 30 s ceiling.
- While the broker is unreachable the sampler keeps the last 50 raw batches (5 s). They are sent on reconnection and analysed late by the logic node, which counts any gap in the sequence numbers.
- An alert raised while the logic node is offline is held and published once the link returns.
- The collector re-subscribes on every connection and retries with a 1 to 30 s backoff.

![Sampler reconnecting after a broker outage](img/reconnect_backoff.png)

*Figure 14. Sampler serial log during a broker outage: retries at 1, 2, 4, 8, 16 and 30 s, then reconnection without any manual action.*

Error `-3` is "network connection failed" in the MQTT library: the broker was off the network. Figure 9 shows a different failure, `err -9 rc 6` ("missing or wrong packet"), seen while the node's account was being changed to `esp32_node`. We attribute it to the broker closing the connection without a valid acknowledgement when the login did not match. In both cases the node kept retrying and connected by itself.

## 8. Dashboard and storage

Two separate processes, so a page refresh can never open a second MQTT subscription:

1. `coletar.py` is the only MQTT client. It stamps each message with a UTC receive time, checks that events are valid JSON with an `event_id`, drops IDs it has already stored (including after a restart), and appends to CSV.
2. `painel.py` is a Streamlit page that only reads the CSV files and redraws every 2 s.

| File | Content |
|---|---|
| `dados/mensagens.csv` | Every telemetry, status, state and event message: receive time, topic, type, device, payload |
| `dados/eventos.csv` | One row per unique event: receive time, ID, state, device uptime, peaks, still ratio, algorithm version, full payload |
| `dados/bruto.csv` | Raw batches, written only when `SAVE_RAW=1` |

![Dashboard overview](img/dashboard_overview.jpg)

*Figure 15. Dashboard during a session of about 12 minutes at rest: device state, message count, and the received magnitude, which stays close to 1 g. The break near 11:39 is an interruption of the link, after which the stream resumes.*

![Dashboard events table](img/dashboard_events.jpg)

*Figure 16. Event history: the smoke-test message and four possible-fall events with increasing IDs.*

![Dashboard latest messages](img/dashboard_messages.jpg)

*Figure 17. Latest messages: raw batches, telemetry, and the detector state published by the logic node (`"state":"NORMAL"`, `"last_peak_g":5.802794`).*

The same event can be traced end to end. Event `node01-000001` has a peak of 5.8 g in the events table (Figure 16), and the logic node's state message one minute later still carries `last_peak_g` 5.802794 (Figure 17).

**Changes after these captures.** The screenshots were taken with the first version of the collector. Reviewing them led to four changes that are in the repository:

| Observation | Change |
|---|---|
| Raw batches fill the message table (Figure 17) at 10 per second | Raw data is no longer written to `mensagens.csv`. It goes to a separate file on request |
| Receive times have one-second resolution | Receive times now have millisecond resolution |
| The collector stopped when the broker dropped | It now retries with a backoff and re-subscribes |
| The device could never appear offline | It is shown offline when no status has arrived for 15 s |

CSV is the baseline storage named in the brief. SQLite would be the better choice for concurrent access and queries.

## 9. Experimental protocol and results

### 9.1 Protocol for the labelled campaign

- **Fixture.** The sensor board is dropped onto a padded surface. No person falls in any trial.
- **Unit of analysis.** One labelled trial: a 10 s window that starts when the operator begins the action.
- **Counting rule.** A fall-like trial with one or more alerts is a true positive, with none a false negative. A non-fall trial with one or more alerts is a false positive, with none a true negative. Extra alerts in the same trial are recorded but counted once.
- **Recording.** One row per trial in `docs/trials_template.csv`: trial ID, session, set, condition, label, operator, alert raised, event ID, notes. The collector runs with `SAVE_RAW=1` so the sensor stream of each trial is kept.
- **Split.** Thresholds are tuned on the tuning sessions only. The evaluation sessions are recorded afterwards with frozen thresholds.

| Condition | Label |
|---|---|
| Drop onto padding, then left still | fall |
| Drop onto padding from a second height or orientation | fall |
| Bump against the desk | non-fall |
| Shaking in the hand | non-fall |
| Picking up and putting down | non-fall |
| Walking with the sensor | non-fall |
| Drop onto padding, then picked up at once | non-fall |

The last condition tests the verification window directly: an impact followed by movement must be rejected.

### 9.2 Integration results

During integration on 9 December 2026 we dropped the sensor onto padding and left it still. The dashboard recorded four events:

| Event ID | Received (UTC) | Peak accel (g) | Post-impact motion (g) | Peak gyro (°/s) |
|---|---|---|---|---|
| node01-000001 | 12:12:54 | 5.80 | 0.006 | 300.8 |
| node01-000002 | 12:15:48 | 4.99 | 0.039 | 274.1 |
| node01-000003 | 12:16:44 | 2.57 | 0.004 | 230.8 |
| node01-000004 | 12:19:49 | 3.17 | 0.019 | 213.2 |

What these four events show:

- The IDs are unique and increase by one, as the de-duplication scheme requires.
- Peaks range from 2.57 to 5.80 g. Event 3 passed the 2.5 g threshold by only 0.07 g, so a slightly softer landing would not have started a candidate. The threshold is the first parameter to examine in tuning.
- Post-impact motion was between 0.004 and 0.039 g, far below the 0.15 g stillness limit. The stillness test has a wide margin for an object left lying on padding.
- All four peaks are inside the ±8 g range, so the accelerometer did not clip.

A further alert, photographed on the OLED (Figure 11d), had a peak of 7.48 g. That is close to the ±8 g limit: a harder drop would clip, and the reported peak would then understate the impact. The ±16 g range is the safer setting for drop trials.

![Received magnitude during handling and impacts](img/dashboard_impacts.jpg)

*Figure 18. Received magnitude over 37 minutes: at rest near 1 g, then handling and test impacts after 12:04.*

What they do not show: we did not log the number of drops attempted or run non-fall conditions with labels, so these events give no recall, precision, or false-alarm rate.

### 9.3 Detection metrics

> **Pending.** Confusion matrix on the evaluation set, with precision, recall, specificity and F1, raw counts, and confidence intervals. The protocol is in section 9.1.

| | Fall-like trial | Non-fall trial |
|---|---|---|
| Alert | TP | FP |
| No alert | FN | TN |

### 9.4 Latency

The nodes have no UTC clock, so latency will be measured with a documented alternative:

1. Each telemetry message carries the sampler's `device_uptime_ms` at publication, and the collector records its receive time. The smallest difference between the two over a session estimates the offset between the sampler clock and the laptop clock, with an error of about one network transit.
2. Each event carries the sampler time of the impact. Impact-to-dashboard latency is the event receive time minus (impact time plus offset).
3. Both the offset and the impact time come from the sampler clock, so the logic node's clock does not enter the calculation.

This latency includes the 2.5 s that the detector waits by design (section 6.3). The brief's suggested target of 2 s for event notification is therefore not reachable from the moment of impact. We will report two numbers: impact to dashboard, and the same value minus 2.5 s as the transport and processing share.

> **Pending.** Latency distribution (median, 95th percentile, maximum, histogram). The captures in this report have one-second receive times, which is too coarse. The collector now records milliseconds.

### 9.5 Fault tests

Observed so far: recovery of the sampler from a broker outage (Figure 14) and recovery of the data stream after a link interruption (Figure 15).

> **Pending.** Timed tests: broker power cycle of 10 s and of 60 s, sampler Wi-Fi loss, a drop during an outage, and the collector across a broker restart, each with recovery time and the number of lost batches from the logic node's gap counter.

### 9.6 Security checks

| Check | Expected | Status |
|---|---|---|
| Valid `esp32_node` login | Accepted | Observed (Figure 9) |
| Valid `dashboard` login | Accepted | Observed (Figures 15 to 17) |
| Independent client can publish and be received | Accepted | Observed (Figure 13) |
| Wrong password | Refused | Pending capture |
| Anonymous connection | Refused | Pending capture |
| Publication by the `dashboard` account on an event topic | Accepted, because there are no topic permissions (limitation) | Pending capture |

### 9.7 Message delivery

Events are published at QoS 1. In our tests with the ESP32 broker the events arrived and the logic node stayed connected. The duplicate filter was verified with the repeated smoke-test message (section 7.2).

## 10. Discussion

**The sensor needed calibration.** Three independent measurements put the uncalibrated resting magnitude near 0.94 g. Without the scale correction, a "still" sensor would sit 0.06 g from 1 g and use up 40% of the 0.15 g stillness tolerance before any movement.

**The impact threshold is the fragile parameter.** One of four drops exceeded 2.5 g by 0.07 g. The stillness test, in contrast, passed with a margin of at least 0.11 g. A lower impact threshold would catch softer landings and would rely on the stillness window to reject the extra candidates. That trade can only be settled with labelled non-fall trials.

**Sampling is regular on average, not sample by sample.** The 37 ms gaps caused by the display are visible in our own data (section 5.4). They do not affect the decision windows, but they can hide the true height of a short peak.

**The dashboard chart under-reports impacts.** It plots one instantaneous sample every 0.5 s, so a peak lasting tens of milliseconds is usually missed. The telemetry message already contains `accel_mag_max_g` for each window, which is the better series to plot.

**Splitting sampling and detection has a real cost.** It made parallel work possible, but a fall during a link outage longer than 5 s is not detected. The brief's single-board design does not have this failure mode.

**Detection delay is a design choice.** Waiting 2.5 s to confirm stillness is what rejects bumps and shakes. It also fixes a floor under the notification time.

## 11. Limitations

**Broker.**

- An ESP32 running sMQTTBroker replaces Mosquitto on a Raspberry Pi. The library documents QoS 0 support only. QoS 1 publications completed in our tests, but we did not verify redelivery after a lost acknowledgement.
- No per-topic permissions: any authenticated account can publish and subscribe anywhere.
- No TLS. Traffic on port 1883 is unencrypted, acceptable only on this isolated lab network.
- No persistence. Retained messages are lost when the broker restarts.
- Last-will messages are ignored by the library, so there is no immediate offline notice. The dashboard infers offline from a missing status heartbeat, with a delay of up to 15 s.
- Both ESP32 nodes share one account, where unique credentials per device would be better.
- The broker is also the access point, so it is a single point of failure for both Wi-Fi and MQTT.

**Time.**

- No internet on the broker's network, so no NTP. `timestamp_utc` is null and the dashboard's receive time is used.

**Detection.**

- The detector runs on a separate board. If the link is down for more than 5 s, samples are lost and a fall in that interval is missed.
- The alert is raised at least 2.5 s after the impact by design.
- Calibration corrects the magnitude only, from one resting orientation.
- A threshold baseline will miss slow collapses and soft landings, and it depends on how the sensor is attached.
- Results so far come from four drops of a bare board onto padding. They do not transfer to real falls.

**Dashboard.**

- CSV storage with a full re-read every 2 s is fine for sessions of a few hours, not for long deployments.

## 12. Reproducibility checklist

| Item | Value |
|---|---|
| Arduino core | esp32 by Espressif 4.0.0, board "ESP32S3 Dev Module" |
| Libraries | Adafruit MPU6050 2.2.9, Adafruit SSD1306 2.5.18, Adafruit GFX 2.0.0, MQTT (256dpi) 2.6.0, ArduinoJson 7.4.3, sMQTTBroker 0.1.9 |
| Sampler firmware | 1.0.0 |
| Algorithm version | `baseline-1` |
| Sample rate, ranges, filter | 100 Hz, ±8 g, ±1000 °/s, 44 Hz |
| Detector thresholds | Table in section 6.3 |
| Python | 3.12, packages in `dashboard/requirements.txt` |
| Network | Broker access point `fall-broker`, broker at 192.168.4.1:1883 |
| Source code | Folders `sampler_node`, `logic_node`, `broker`, `dashboard` |
| Trial sheet | `docs/trials_template.csv` |

Installation and first-run steps are in the repository `README.md`.

## 13. Demonstration plan (10 minutes)

1. Broker: serial monitor showing the access point address, the open port, and accepted logins. This replaces the Mosquitto service status of the brief.
2. Sampler: OLED with live acceleration, 100 Hz rate, and link state.
3. Independent subscriber (MQTTX) next to the live dashboard.
4. Controlled drop onto padding: OLED alert, event ID and receive time in the dashboard, same ID in the logic node's serial log.
5. Power-cycle the broker: show the backoff, the recovery, and the gap counter.
6. Wrong-password login refused.
7. Results and limitations.

## 14. Future work

Mosquitto on a Raspberry Pi with topic permissions and TLS, a last-will offline message, a separate account per device, SQLite storage, NTP through a router, detection on the sampler itself as a fallback when the link is down, a display path that does not delay sampling, plotting the per-window maximum, and a comparison of the baseline with a small supervised classifier.

## References

- Project brief: Real-Time IoT Fall Detection and Monitoring, IoT and Connected Systems, ECE Paris.
- Eclipse Paho Python client documentation.
- sMQTTBroker library, https://github.com/terrorsl/sMQTTBroker
- MPU-6000/MPU-6050 product specification, InvenSense.
- MQTT Version 3.1.1, OASIS Standard.

## Appendix A. Open items before submission

| Item | Section |
|---|---|
| Resting magnitude in two more orientations, raw plot of a drop | 5.3 |
| Broker log with accepted and refused logins | 7.2, 9.6 |
| Labelled trials, tuning and evaluation sets, confusion matrix and metrics | 9.3 |
| Latency distribution with millisecond receive times | 9.4 |
| Timed fault tests | 9.5 |
