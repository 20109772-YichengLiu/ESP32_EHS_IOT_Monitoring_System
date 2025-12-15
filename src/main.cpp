#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_INA219.h>
#include <DHT.h>
#include <ESP32Servo.h>
#include <WiFi.h>
#include <PubSubClient.h>

// ==========================
// 1. 用户配置 (请根据实际情况修改)
// ==========================
const char* ssid     = "Eason的P60";       // WiFi名称
const char* password = "02030307";   // WiFi密码

// OneNet 配置
#define product_id "DsUS1T49Wk"           // 产品ID
#define device_id  "ESP32"                // 设备名称
#define token      "version=2018-10-31&res=products%2FDsUS1T49Wk%2Fdevices%2FESP32&et=15372555233333333&method=md5&sign=THX5Iskpwt18B%2FS8OfzANw%3D%3D" // Token

const char* mqtt_server = "mqtts.heclouds.com";
const int mqtt_port = 1883;

// ==========================
// 2. 引脚定义
// ==========================
#define I2C_SDA 23
#define I2C_SCL 22

#define RGB_R_PIN 15
#define RGB_G_PIN 2
#define RGB_B_PIN 4

#define DHT_PIN 27
#define DHTTYPE DHT11
#define MQ2_ANALOG_PIN 35
#define RELAY_PIN 19   
#define BUZZER_PIN 16  
#define SERVO_PIN 17   

// ==========================
// 3. 阈值设置
// ==========================
#define GAS_THRESHOLD 1000       
#define HUMIDITY_THRESHOLD 80.0  
#define TEMP_THRESHOLD 30.0      
#define CURRENT_THRESHOLD_MA 0.2 

// ==========================
// 4. 全局对象
// ==========================
Adafruit_INA219 ina219;
DHT dht(DHT_PIN, DHTTYPE);
Servo myservo;
WiFiClient espClient;
PubSubClient client(espClient);

// 全局变量
bool isVentOpen = false; 
int postMsgId = 0;       

// ==========================
// 5. 辅助函数
// ==========================

// --- 平滑电流读取 ---
float getSmoothCurrent() {
  float total = 0;
  int samples = 10;
  for (int i = 0; i < samples; i++) {
    total += ina219.getCurrent_mA();
    delay(5);
  }
  float avg = total / samples;
  if (avg < 0.1 && avg > -0.1) avg = 0.0; 
  return avg;
}

// --- RGB 控制 ---
void setRGB(bool r, bool g, bool b) {
  digitalWrite(RGB_R_PIN, r);
  digitalWrite(RGB_G_PIN, g);
  digitalWrite(RGB_B_PIN, b);
}

// --- 蜂鸣器 ---
void beep() {
  tone(BUZZER_PIN, 2000); 
  delay(100);             
  noTone(BUZZER_PIN);
}

// --- 舵机动作 ---
void openVent() {
  if (!isVentOpen) {
    myservo.attach(SERVO_PIN);
    myservo.write(90);        // 打开
    delay(500);
    isVentOpen = true;
  }
}

void closeVent() {
  if (isVentOpen) {
    myservo.attach(SERVO_PIN);
    myservo.write(0);         // 关闭
    delay(500);
    isVentOpen = false;
  }
}

// --- WiFi 连接 ---
void WiFiConnect() {
  Serial.print("Connecting to WiFi: ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    setRGB(1, 1, 0); // 黄色闪烁
    delay(100);
    setRGB(0, 0, 0);
  }
  Serial.println("\nWiFi Connected!");
  Serial.println(WiFi.localIP());
}

// --- OneNet 连接 ---
void OneNet_Connect() {
  if (!client.connected()) {
    Serial.print("Connecting to OneNet MQTT...");
    if (client.connect(device_id, product_id, token)) {
      Serial.println("Connected!");
    } else {
      Serial.print("Failed, rc=");
      Serial.print(client.state());
      Serial.println(" try again in 5 seconds");
      delay(5000);
    }
  }
}

// --- 数据上传核心逻辑 (已修复类型转换) ---
void OneNet_Prop_Post(float temp, float hum, int gas, float current) {
  if (client.connected()) {
    char params[512];
    char jsonBuf[512];

    // [核心修正] 注意 gas 是 int，这里强制转为 float 以匹配 %.2f，确保输出 10.00 这样的格式
    sprintf(params, 
      "{\"temperature\": {\"value\": %.2f}, \"Humidity\": {\"value\": %.2f}, \"air\": {\"value\": %.2f}, \"Current\": {\"value\": %.2f}}", 
      temp, hum, (float)gas, current);

    // 构建完整 MQTT 载荷
    sprintf(jsonBuf, "{\"id\":\"%d\", \"version\":\"1.0\", \"params\":%s}", postMsgId++, params);
    
    Serial.print("Uploading: ");
    Serial.println(jsonBuf);

    // Topic: $sys/{product_id}/{device_id}/thing/property/post
    char topic[128];
    sprintf(topic, "$sys/%s/%s/thing/property/post", product_id, device_id);

    if (client.publish(topic, jsonBuf)) {
      Serial.println("Post success!");
    } else {
      Serial.println("Post failed!");
    }
  }
}

// ==========================
// 6. Setup 初始化
// ==========================
void setup() {
  Serial.begin(115200);
  delay(1000);

  // 初始化引脚
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(RGB_R_PIN, OUTPUT);
  pinMode(RGB_G_PIN, OUTPUT);
  pinMode(RGB_B_PIN, OUTPUT);
  
  digitalWrite(RELAY_PIN, LOW); // 默认连接
  setRGB(0, 1, 0);              // 默认绿灯

  // 初始化 I2C & INA219
  Wire.begin(I2C_SDA, I2C_SCL);
  if (!ina219.begin()) {
    Serial.println("INA219 not found!");
    setRGB(1, 0, 1); 
    while (1);
  }
  ina219.setCalibration_32V_2A();

  // 初始化 DHT
  dht.begin();

  // 初始化舵机
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  ESP32PWM::allocateTimer(2);
  ESP32PWM::allocateTimer(3);
  myservo.setPeriodHertz(50);
  myservo.attach(SERVO_PIN, 500, 2400);
  myservo.write(0);

  // 初始化网络
  WiFiConnect();
  client.setServer(mqtt_server, mqtt_port);
}

// ==========================
// 7. Loop 主循环
// ==========================
void loop() {
  // 1. 网络维护
  if (WiFi.status() != WL_CONNECTED) {
    WiFiConnect();
  }
  if (!client.connected()) {
    OneNet_Connect();
  }
  client.loop();

  // 2. 读取数据
  int gasValue = analogRead(MQ2_ANALOG_PIN);
  float humidity = dht.readHumidity();
  float temperature = dht.readTemperature();
  float current_mA = getSmoothCurrent(); 

  if (isnan(humidity) || isnan(temperature)) {
    humidity = 0; temperature = 0;
  }

  // 3. 本地安全逻辑
  bool envFault = (gasValue >= GAS_THRESHOLD) || 
                  (humidity > HUMIDITY_THRESHOLD) || 
                  (temperature > TEMP_THRESHOLD);
  bool electricFault = (current_mA > CURRENT_THRESHOLD_MA);

  if (envFault || electricFault) {
    // 报警状态
    digitalWrite(RELAY_PIN, HIGH); // 断电
    beep();

    if (electricFault) {
      setRGB(1, 0, 0); // 红
    } else {
      setRGB(0, 0, 1); // 蓝
      openVent();      // 开舵机
    }
  } else {
    // 正常状态
    digitalWrite(RELAY_PIN, LOW); // 供电
    setRGB(0, 1, 0);              // 绿
    closeVent();                  // 关舵机
  }

  // 4. 定时上传 (每3秒)
  static unsigned long lastUploadTime = 0;
  if (millis() - lastUploadTime > 2000) {
    lastUploadTime = millis();
    
    Serial.printf("Gas: %d | Temp: %.1f | Hum: %.1f | Cur: %.2f mA\n", 
                  gasValue, temperature, humidity, current_mA);
                  
    // 上传到云平台
    OneNet_Prop_Post(temperature, humidity, gasValue, current_mA);
  }
}