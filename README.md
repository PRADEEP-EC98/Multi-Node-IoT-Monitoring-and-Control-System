# Multi-Node IoT Monitoring and Control System

ESP32 edge nodes read sensors, control actuators locally, send readings to ThingSpeak over Wi-Fi and accept remote commands through ThingSpeak TalkBack.

## How it works

1. Each node reads its sensors every 2 seconds.
2. It compares the readings with thresholds and drives its actuators.
3. It uploads data to its own ThingSpeak channel every 20 seconds.
4. It checks TalkBack for a command every 15 seconds.

Local control continues to work if Wi-Fi drops.

```
Sensors -> ESP32 node -> Actuators
              |  ^
     readings |  | commands
              v  |
            ThingSpeak
```

## Nodes

| Node | Sensors | Actuators |
|---|---|---|
| 1: Environment and safety | DHT22, MQ-2, PIR | Fan (relay), buzzer |
| 2: Access and lighting | Ultrasonic (HC-SR04), LDR | Light (relay), servo |

## Wiring

| Node | Component | ESP32 pin |
|---|---|---|
| 1 | DHT22 data | GPIO 4 |
| 1 | MQ-2 analog out | GPIO 34 |
| 1 | PIR out | GPIO 27 |
| 1 | Fan relay | GPIO 26 |
| 1 | Buzzer | GPIO 25 |
| 2 | Ultrasonic TRIG | GPIO 5 |
| 2 | Ultrasonic ECHO | GPIO 18 |
| 2 | LDR (voltage divider) | GPIO 35 |
| 2 | Light relay | GPIO 23 |
| 2 | Servo signal | GPIO 13 |

**Precautions**

- MQ-2 analog out and ultrasonic ECHO can reach 5 V. Use a voltage divider.
- Power the fan and servo from a suitable external supply, not from an ESP32 pin. Connect the grounds together.
- Do not switch mains voltage on a breadboard.

## Automatic control

| Condition | Action |
|---|---|
| Temperature above 32 °C | Fan ON |
| MQ-2 reading above 2000 | Fan and buzzer ON |
| LDR reading below 1500 | Light ON |
| Object closer than 15 cm | Servo opens to 90° |

The MQ-2 and LDR values are raw ADC readings, so calibrate them for your setup. The code assumes a lower LDR reading means darker, and an active-LOW relay module.

## ThingSpeak fields

| Field | Node 1 | Node 2 |
|---|---|---|
| 1 | Temperature (°C) | Distance (cm) |
| 2 | Humidity (%) | Light level |
| 3 | Gas reading | Light state |
| 4 | Motion detected | Servo state |
| 5 | Fan state | - |
| 6 | Buzzer state | - |

## TalkBack commands

| Node | Commands |
|---|---|
| 1 | `FAN_ON`, `FAN_OFF`, `FAN_AUTO`, `BUZZER_MUTE`, `BUZZER_AUTO` |
| 2 | `LIGHT_ON`, `LIGHT_OFF`, `LIGHT_AUTO`, `SERVO_OPEN`, `SERVO_CLOSE`, `SERVO_AUTO` |

A gas alert turns the fan on even after `FAN_OFF`.

## Setup

1. Install the Arduino IDE and the ESP32 board package.
2. Install these libraries: ThingSpeak, DHT sensor library, Adafruit Unified Sensor, ESP32Servo.
3. Create one ThingSpeak channel and one TalkBack app for each node.
4. Open `multi_node_iot_monitoring.ino` and set `NODE_ID` to 1 or 2.
5. Enter your Wi-Fi details, channel ID and API keys.
6. Upload to the board and open the Serial Monitor at 115200 baud.

Never commit real passwords or API keys.

## Limitations

- Nodes do not communicate directly with each other.
- The TalkBack connection skips certificate verification, so it suits a prototype only.
- This is an educational project, not a certified gas safety system.

## Author

Pradeep Kumar K
