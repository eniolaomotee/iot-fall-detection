# Real-time IoT fall detection and monitoring

ECE Paris M1, IoT and Connected Systems project. A sensor node samples an MPU6050, a second ESP32 runs the fall detector, a third ESP32 is the MQTT broker, and a Python dashboard stores and displays the messages.

Educational prototype. It is not a certified medical or emergency alert device.

## Layout

| Folder | What it is | Runs on |
|---|---|---|
| `sampler_node/` | 100 Hz IMU sampling, OLED, raw batches, telemetry, status | ESP32-S3 with MPU6050 and SSD1306 |
| `logic_node/` | State machine (NORMAL, CANDIDATE, VERIFY, ALERT), events | ESP32-S3 |
| `broker/` | MQTT broker and Wi-Fi access point `fall-broker` | ESP32 |
| `dashboard/` | `coletar.py` (MQTT to CSV) and `painel.py` (Streamlit screen) | Laptop on the `fall-broker` Wi-Fi |
| `docs/` | Report draft and trial sheet template | |

## Secrets

No password lives in the source files. Each part reads a local file that git ignores:

| Part | Copy this | To this |
|---|---|---|
| `broker/`, `sampler_node/`, `logic_node/` | `config.example.h` | `config.h` |
| `dashboard/` | `.env.example` | `.env` |

Fill in the same Wi-Fi password and MQTT accounts on all of them. A sketch stops compiling with a clear message if its `config.h` is missing.

## Firmware setup

1. Arduino IDE with the **esp32 by Espressif Systems** core (tested with 4.0.0).
2. Board: **ESP32S3 Dev Module**, with **USB CDC On Boot: Enabled** on the native USB port.
3. Libraries (Tools > Manage Libraries):
   - `sampler_node`: Adafruit MPU6050, Adafruit SSD1306, Adafruit GFX Library, MQTT (Joel Gaehwiler), ArduinoJson 7
   - `logic_node`: MQTT (Joel Gaehwiler), ArduinoJson 7
   - `broker`: sMQTTBroker
4. Wiring of the sampler node (one shared I2C bus):

   | ESP32-S3 | MPU6050 | SSD1306 OLED |
   |---|---|---|
   | 3V3 | VCC | VCC |
   | GND | GND | GND |
   | GPIO 8 (SDA) | SDA | SDA |
   | GPIO 9 (SCL) | SCL | SCL |

   The ESP32-S3 has no GPIO 22, so the classic 21/22 pins do not apply. Expected I2C addresses: `0x68` and `0x3C`.

## First run

1. Flash and power the **broker**. Its serial monitor prints the access point IP (`192.168.4.1`).
2. Flash the **sampler**. Keep it still for two seconds while it calibrates. The OLED should show `MQTT: OK` and about `100 Hz`.
3. Flash the **logic node**. The sampler's OLED changes from `Logic: NO LINK` to `Logic: NORMAL`.
4. On the laptop, join the `fall-broker` Wi-Fi, then:

   ```bash
   cd dashboard
   python3 -m venv .venv
   source .venv/bin/activate
   pip install -r requirements.txt
   cp .env.example .env        # then set MQTT_PASSWORD
   python coletar.py           # terminal 1: collector
   streamlit run painel.py     # terminal 2: screen
   ```

5. Drop the sensor a short way onto padding and leave it still. After about 2.5 s the OLED shows `POSSIBLE FALL` and one event row appears in the dashboard.

## Data files

The collector writes to `dashboard/dados/`:

- `mensagens.csv`: every telemetry, status, state, and event message with a millisecond receive time
- `eventos.csv`: one row per unique `event_id`
- `bruto.csv`: raw 100 Hz batches, only when `SAVE_RAW=1` in `.env` (about 20 MB per hour)

## Known limits

- The broker is an ESP32 running sMQTTBroker in place of Mosquitto on a Raspberry Pi (approved by the instructor because no Pi was available). It has a login check but no per-topic permissions, no TLS, no persistence, and it ignores last-will messages.
- The broker's Wi-Fi has no internet, so the boards have no UTC clock. `timestamp_utc` is `null` in events and the dashboard's receive time is used.
- The detector is a threshold baseline tuned on a padded fixture. It makes no clinical claim.

See `docs/report.md` for the full description, topic and JSON specification, and test protocol.
