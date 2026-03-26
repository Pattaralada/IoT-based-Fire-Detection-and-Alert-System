#include <Arduino.h>
#include <DHT.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <time.h>

#define FLAME_PIN 34
#define MQ2_PIN 35
#define BUZZER_PIN 27
#define LED_PIN 18

#define DHTPIN 4
#define DHTTYPE DHT11
#define BUZZER_CHANNEL 0

DHT dht(DHTPIN, DHTTYPE);

bool buzzerMuted = false;
bool alarmActive = false;
bool systemRunning = false; // เริ่มต้นระบบเป็น OFF

unsigned long previousMillis = 0;
const long interval = 2000;

const char *ssid = "myWifi";
const char *password = "myPassword";

WiFiClient wifiClient;

const char *mqttServer = "mqtt.netpie.io";
const int mqttPort = 1883;

const char *mqttClientId = "MyESP32Client";
const char *mqttUser = "MyMQTTUser";
const char *mqttPassword = "MyMQTTPassword";

const char *topic_control = "@msg/lab_ict_kps/dashboard_control";
const char *topic_pub = "@msg/lab_ict_kps/sensor_data";
const char *data_pub = "@shadow/data/update";

PubSubClient mqttClient(wifiClient);

String publishMessage;

void setup_wifi()
{
  Serial.print("Connecting WiFi ");
  WiFi.begin(ssid, password);

  while (WiFi.status() != WL_CONNECTED)
  {
    delay(500);
    Serial.print(".");
  }

  Serial.println();
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());
}

void reconnectMQTT()
{
  while (!mqttClient.connected())
  {
    Serial.println("Connecting MQTT...");

    if (mqttClient.connect(mqttClientId, mqttUser, mqttPassword))
    {
      Serial.println("MQTT connected");

      mqttClient.subscribe(topic_control);
      Serial.println("Subscribed dashboard_control");
    }
    else
    {
      Serial.print("MQTT failed: ");
      Serial.println(mqttClient.state());
      delay(5000);
    }
  }
}

void mqttCallback(char *topic, byte *payload, unsigned int length)
{
  String message = "";

  for (int i = 0; i < length; i++)
  {
    message += (char)payload[i];
  }

  message.trim();

  Serial.println("MQTT message: " + message);

  if (message == "SYSTEM_OFF")
  {
    systemRunning = false;

    alarmActive = false;
    buzzerMuted = true;

    digitalWrite(LED_PIN, LOW);
    ledcWriteTone(BUZZER_CHANNEL, 0);

    Serial.println("System Stopped");
  }

  if (message == "SYSTEM_ON")
  {
    systemRunning = true;
    buzzerMuted = false;

    Serial.println("System Running");
  }
}

void siren()
{
  for (int f = 800; f < 2000; f += 100)
  {
    if (buzzerMuted)
      return;

    ledcWriteTone(BUZZER_CHANNEL, f);
    digitalWrite(LED_PIN, !digitalRead(LED_PIN));
    mqttClient.loop();
    delay(5);
  }

  for (int f = 2000; f > 800; f -= 100)
  {
    if (buzzerMuted)
      return;

    ledcWriteTone(BUZZER_CHANNEL, f);
    digitalWrite(LED_PIN, !digitalRead(LED_PIN));
    mqttClient.loop();
    delay(5);
  }
}

void setup()
{
  Serial.begin(115200);

  pinMode(LED_PIN, OUTPUT);

  ledcSetup(BUZZER_CHANNEL, 1000, 8);
  ledcAttachPin(BUZZER_PIN, BUZZER_CHANNEL);

  // ค่าเริ่มต้นระบบปิด
  digitalWrite(LED_PIN, LOW);
  ledcWriteTone(BUZZER_CHANNEL, 0);

  setup_wifi();

  configTime(7 * 3600, 0, "pool.ntp.org");

  while (time(nullptr) < 100000)
  {
    delay(100);
  }

  dht.begin();

  mqttClient.setServer(mqttServer, mqttPort);
  mqttClient.setCallback(mqttCallback);
}

void loop()
{
  if (!mqttClient.connected())
  {
    reconnectMQTT();
  }

  mqttClient.loop();

  // ถ้าระบบปิดจะไม่ทำงาน
  if (!systemRunning)
  {
    return;
  }

  unsigned long currentMillis = millis();

  if (currentMillis - previousMillis >= interval)
  {
    previousMillis = currentMillis;

    bool fireDetected = false;

    int flameValue = analogRead(FLAME_PIN);
    int gasValue = analogRead(MQ2_PIN);

    float humidity = dht.readHumidity();
    float temperature = dht.readTemperature();

    if (flameValue < 1000 || gasValue > 350)
    {
      fireDetected = true;
      alarmActive = true;
    }

    if (!isnan(temperature) && !isnan(humidity))
    {
      if (temperature > 45 && humidity < 40)
      {
        fireDetected = true;
        alarmActive = true;
      }
    }

    if (!fireDetected)
    {
      alarmActive = false;
      buzzerMuted = false;
    }

    digitalWrite(LED_PIN, alarmActive);

    if (alarmActive && !buzzerMuted)
      siren();
    else
      ledcWriteTone(BUZZER_CHANNEL, 0);

    publishMessage = "{";

    publishMessage += "\"temperature\":";
    publishMessage += isnan(temperature) ? "null" : String(temperature);

    publishMessage += ",\"humidity\":";
    publishMessage += isnan(humidity) ? "null" : String(humidity);

    publishMessage += ",\"gas\":";
    publishMessage += String(gasValue);

    publishMessage += ",\"flame\":";
    publishMessage += flameValue;

    publishMessage += ",\"fire\":";
    publishMessage += fireDetected ? "true" : "false";

    publishMessage += ",\"alarm\":";
    publishMessage += alarmActive ? "true" : "false";

    publishMessage += "}";

    mqttClient.publish(topic_pub, publishMessage.c_str());

    String shadowMessage = "{\"data\":";
    shadowMessage += publishMessage;
    shadowMessage += "}";

    mqttClient.publish(data_pub, shadowMessage.c_str());

    Serial.println(publishMessage);
  }
}