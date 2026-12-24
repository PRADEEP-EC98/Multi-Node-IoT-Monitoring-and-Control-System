/*
 * Multi-Node IoT Monitoring and Control System (ESP32 + ThingSpeak)
 *
 * Set NODE_ID before uploading to each board.
 *   Node 1: DHT22, MQ-2, PIR  -> fan relay, buzzer
 *   Node 2: ultrasonic, LDR   -> light relay, servo
 *
 * Libraries (Arduino Library Manager):
 *   ThingSpeak, DHT sensor library, Adafruit Unified Sensor, ESP32Servo
 *
 * Wiring notes:
 *   MQ-2 AO and HC-SR04 ECHO can output 5 V. Use a voltage divider
 *   before connecting them to the ESP32.
 *
 * TalkBack commands:
 *   Node 1: FAN_ON, FAN_OFF, FAN_AUTO, BUZZER_MUTE, BUZZER_AUTO
 *   Node 2: LIGHT_ON, LIGHT_OFF, LIGHT_AUTO, SERVO_OPEN, SERVO_CLOSE, SERVO_AUTO
 */

#define NODE_ID 1   // 1 or 2

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ThingSpeak.h>

#if NODE_ID == 1
  #include <DHT.h>
#elif NODE_ID == 2
  #include <ESP32Servo.h>
#else
  #error "NODE_ID must be 1 or 2"
#endif

// ---------- Credentials (do not commit real values) ----------
const char* WIFI_SSID     = "YOUR_WIFI_NAME";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

// Each node uses its own channel and TalkBack app
const unsigned long CHANNEL_ID = 0;
const char* WRITE_API_KEY      = "YOUR_WRITE_API_KEY";
const char* TALKBACK_ID        = "YOUR_TALKBACK_ID";
const char* TALKBACK_API_KEY   = "YOUR_TALKBACK_API_KEY";

// ---------- Timing ----------
const unsigned long CONTROL_INTERVAL = 2000;
const unsigned long UPLOAD_INTERVAL  = 20000;  // free plan minimum is 15 s
const unsigned long COMMAND_INTERVAL = 15000;
const unsigned long WIFI_RETRY       = 10000;

// Many relay modules switch ON with LOW. Change if yours differs.
const int RELAY_ON  = LOW;
const int RELAY_OFF = HIGH;

enum Mode { AUTO, FORCE_ON, FORCE_OFF };

#if NODE_ID == 1
  const int DHT_PIN = 4, MQ2_PIN = 34, PIR_PIN = 27;
  const int FAN_PIN = 26, BUZZER_PIN = 25;

  const float TEMP_LIMIT = 32.0;  // deg C
  const int GAS_LIMIT = 2000;     // raw ADC (0-4095), calibrate in clean air

  DHT dht(DHT_PIN, DHT22);
  float temperature = NAN, humidity = NAN;
  int gasValue = 0;
  bool motion = false, motionSinceUpload = false, fanOn = false, buzzerOn = false;
  bool buzzerMuted = false;
  Mode fanMode = AUTO;
#else
  const int TRIG_PIN = 5, ECHO_PIN = 18, LDR_PIN = 35;
  const int LIGHT_PIN = 23, SERVO_PIN = 13;

  const float DISTANCE_LIMIT = 15.0;  // cm
  const int DARK_LIMIT = 1500;        // raw ADC, depends on your LDR circuit
  const int SERVO_CLOSED = 0, SERVO_OPEN = 90;

  Servo gate;
  float distanceCm = -1;
  int lightValue = 0;
  bool lightOn = false, gateOpen = false;
  Mode lightMode = AUTO, servoMode = AUTO;
#endif

WiFiClient tsClient;
unsigned long lastControl = 0, lastUpload = 0, lastCommand = 0, lastWifiTry = 0;

bool resolve(Mode mode, bool autoState) {
  if (mode == FORCE_ON) return true;
  if (mode == FORCE_OFF) return false;
  return autoState;
}

void maintainWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (millis() - lastWifiTry < WIFI_RETRY) return;
  lastWifiTry = millis();
  Serial.println("Connecting to Wi-Fi...");
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

#if NODE_ID == 1
void setupNode() {
  digitalWrite(FAN_PIN, RELAY_OFF);
  pinMode(FAN_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(PIR_PIN, INPUT);
  dht.begin();
}

void controlNode() {
  temperature = dht.readTemperature();
  humidity = dht.readHumidity();
  gasValue = analogRead(MQ2_PIN);
  motion = digitalRead(PIR_PIN);
  if (motion) motionSinceUpload = true;

  bool gasAlert = gasValue > GAS_LIMIT;
  bool hot = !isnan(temperature) && temperature > TEMP_LIMIT;

  fanOn = resolve(fanMode, hot || gasAlert);
  if (gasAlert) fanOn = true;  // safety: gas overrides FAN_OFF
  buzzerOn = gasAlert && !buzzerMuted;
  if (!gasAlert) buzzerMuted = false;  // re-arm for the next leak

  digitalWrite(FAN_PIN, fanOn ? RELAY_ON : RELAY_OFF);
  digitalWrite(BUZZER_PIN, buzzerOn ? HIGH : LOW);

  Serial.printf("T=%.1f H=%.1f Gas=%d Motion=%d Fan=%d Buzzer=%d\n",
                temperature, humidity, gasValue, motion, fanOn, buzzerOn);
}

void setFields() {
  if (!isnan(temperature)) ThingSpeak.setField(1, temperature);
  if (!isnan(humidity)) ThingSpeak.setField(2, humidity);
  ThingSpeak.setField(3, gasValue);
  ThingSpeak.setField(4, (int)motionSinceUpload);
  ThingSpeak.setField(5, (int)fanOn);
  ThingSpeak.setField(6, (int)buzzerOn);
}

void handleCommand(const String& cmd) {
  if (cmd == "FAN_ON") fanMode = FORCE_ON;
  else if (cmd == "FAN_OFF") fanMode = FORCE_OFF;
  else if (cmd == "FAN_AUTO") fanMode = AUTO;
  else if (cmd == "BUZZER_MUTE") buzzerMuted = true;
  else if (cmd == "BUZZER_AUTO") buzzerMuted = false;
  else Serial.println("Unknown command");
}
#else
void setupNode() {
  digitalWrite(LIGHT_PIN, RELAY_OFF);
  pinMode(LIGHT_PIN, OUTPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  gate.setPeriodHertz(50);
  gate.attach(SERVO_PIN, 500, 2400);
  gate.write(SERVO_CLOSED);
}

float readDistance() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  unsigned long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  return duration == 0 ? -1 : duration * 0.0343 / 2.0;
}

void controlNode() {
  distanceCm = readDistance();
  lightValue = analogRead(LDR_PIN);

  lightOn = resolve(lightMode, lightValue < DARK_LIMIT);
  gateOpen = resolve(servoMode, distanceCm > 0 && distanceCm < DISTANCE_LIMIT);

  digitalWrite(LIGHT_PIN, lightOn ? RELAY_ON : RELAY_OFF);
  gate.write(gateOpen ? SERVO_OPEN : SERVO_CLOSED);

  Serial.printf("Distance=%.1f LDR=%d Light=%d Gate=%d\n",
                distanceCm, lightValue, lightOn, gateOpen);
}

void setFields() {
  if (distanceCm > 0) ThingSpeak.setField(1, distanceCm);
  ThingSpeak.setField(2, lightValue);
  ThingSpeak.setField(3, (int)lightOn);
  ThingSpeak.setField(4, (int)gateOpen);
}

void handleCommand(const String& cmd) {
  if (cmd == "LIGHT_ON") lightMode = FORCE_ON;
  else if (cmd == "LIGHT_OFF") lightMode = FORCE_OFF;
  else if (cmd == "LIGHT_AUTO") lightMode = AUTO;
  else if (cmd == "SERVO_OPEN") servoMode = FORCE_ON;
  else if (cmd == "SERVO_CLOSE") servoMode = FORCE_OFF;
  else if (cmd == "SERVO_AUTO") servoMode = AUTO;
  else Serial.println("Unknown command");
}
#endif

void uploadData() {
  setFields();
  int code = ThingSpeak.writeFields(CHANNEL_ID, WRITE_API_KEY);
  if (code == 200) {
    Serial.println("Upload OK");
#if NODE_ID == 1
    motionSinceUpload = false;
#endif
  } else {
    Serial.printf("Upload failed: %d\n", code);
  }
}

void checkTalkBack() {
  WiFiClientSecure client;
  client.setInsecure();  // skips certificate check; fine for a prototype only
  HTTPClient http;

  String url = String("https://api.thingspeak.com/talkbacks/") + TALKBACK_ID +
               "/commands/execute?api_key=" + TALKBACK_API_KEY;
  if (!http.begin(client, url)) return;

  if (http.GET() == 200) {
    String cmd = http.getString();
    cmd.trim();
    if (cmd.length() > 0) {
      Serial.println("Command: " + cmd);
      handleCommand(cmd);
    }
  }
  http.end();
}

void setup() {
  Serial.begin(115200);
  setupNode();
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastWifiTry = millis();
  ThingSpeak.begin(tsClient);
}

void loop() {
  maintainWifi();
  unsigned long now = millis();

  // Local control keeps working without Wi-Fi
  if (now - lastControl >= CONTROL_INTERVAL) {
    lastControl = now;
    controlNode();
  }

  if (WiFi.status() != WL_CONNECTED) return;

  if (now - lastCommand >= COMMAND_INTERVAL) {
    lastCommand = now;
    checkTalkBack();
  }

  if (now - lastUpload >= UPLOAD_INTERVAL) {
    lastUpload = now;
    uploadData();
  }
}
