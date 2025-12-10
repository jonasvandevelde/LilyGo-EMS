#include <TFT_eSPI.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <WiFiClientSecure.h>

// WiFi credentials
const char* ssid = "";
const char* password = "";

// HomeWizard P1 meter IP address
const char* homeWizardIP = "192.168.0.XX";

// Alfen charger settings
const char* alfenIP = "192.168.0.XX";
const uint16_t ALFEN_PORT = 443;
const char* ALFEN_USER = "";
const char* ALFEN_PASS = "";
const char* PROP_IDS = "2221_16,2501_2";

// Power thresholds (in watts)
const float STOP_CHARGING_THRESHOLD = 6000.0;   // Stop charging above this
const float START_CHARGING_THRESHOLD = 1000.0;  // Start charging below this
const float TARGET_MAX_POWER = 5800.0;          // Target maximum total power
const float MIN_CHARGING_POWER = 4200.0;        // Minimum charging power (car requirement)
const float MIN_CHARGING_CURRENT = 6.0;         // Minimum charging current (A)
const float MAX_CHARGING_CURRENT = 16.0;        // Maximum charging current (A)
const float VOLTAGE = 230.0;                    // Voltage per phase
const int PHASES = 3;                           // 3-phase charging

// Display setup
TFT_eSPI tft = TFT_eSPI();

// Update intervals (milliseconds)
const unsigned long updateInterval = 5000;
const unsigned long chargerUpdateInterval = 3000;
unsigned long lastUpdate = 0;
unsigned long lastChargerUpdate = 0;

// Screen timeout settings
const unsigned long screenTimeout = 30000;
unsigned long lastActivityTime = 0;
bool screenOn = true;

// Button pin
const int BUTTON_PIN = 0;
bool lastButtonState = HIGH;

// HomeWizard data variables
float activePower = 0.0;
int activeTariff = 1;
float activePowerL1 = 0.0;
float activePowerL2 = 0.0;
float activePowerL3 = 0.0;
float totalPowerImportT1 = 0.0;
float totalPowerImportT2 = 0.0;
float totalPowerExport = 0.0;

// Charger control variables
float currentChargingCurrent = 0.0;
bool chargingEnabled = false;
bool isCharging = false;
bool isConnected = false;
String chargerStatus = "Init";
String mode3State = "";
float availablePower = 0.0;
float chargingPower = 0.0;

// HTTP client objects
WiFiClientSecure secureClient;
HTTPClient http;
bool loggedIn = false;

void setup() {
  Serial.begin(115200);
  
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(38, OUTPUT); // Backlight control
  digitalWrite(38, HIGH);
  
  // Initialize display
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setSwapBytes(true);
  
  displayStartupMessage();
  connectWiFi();
  
  // Set insecure mode for self-signed certificates
  secureClient.setInsecure();
  
  if (WiFi.status() == WL_CONNECTED) {
    fetchHomeWizardData();
    fetchChargerData();
    updateChargerControl();
    displayData();
  }
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    displayError("WiFi Disconnected!");
    delay(5000);
    return;
  }
  
  unsigned long currentMillis = millis();
  
  checkButton();
  
  // Update HomeWizard data
  if (currentMillis - lastUpdate >= updateInterval) {
    lastUpdate = currentMillis;
    fetchHomeWizardData();
    fetchChargerData();
    
    if (activePower >= STOP_CHARGING_THRESHOLD && !screenOn) {
      wakeScreen();
    }
    
    if (screenOn) {
      displayData();
    }
  }
  
  // Update charger control
  if (currentMillis - lastChargerUpdate >= chargerUpdateInterval) {
    lastChargerUpdate = currentMillis;
    updateChargerControl();
  }
  
  // Check for screen timeout
  if (screenOn && (currentMillis - lastActivityTime >= screenTimeout) && 
      !(activePower >= STOP_CHARGING_THRESHOLD)) {
    sleepScreen();
  }
  
  delay(50);
}

void displayStartupMessage() {
  tft.setTextSize(2);
  tft.setCursor(10, 40);
  tft.println("HomeWizard Monitor");
  tft.setCursor(10, 60);
  tft.println("+ Alfen Charger");
  tft.setCursor(10, 90);
  tft.setTextSize(1);
  tft.println("Connecting to WiFi...");
}

void connectWiFi() {
  WiFi.begin(ssid, password);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected");
    Serial.print("IP address: ");
    Serial.println(WiFi.localIP());
    
    tft.fillScreen(TFT_BLACK);
    tft.setCursor(10, 60);
    tft.println("WiFi Connected!");
    delay(1000);
  } else {
    displayError("WiFi Failed!");
  }
}

void checkButton() {
  bool currentButtonState = digitalRead(BUTTON_PIN);
  if (currentButtonState == LOW && lastButtonState == HIGH) {
    wakeScreen();
    delay(50);
  }
  lastButtonState = currentButtonState;
}

void fetchHomeWizardData() {
  HTTPClient hwHttp;
  String url = String("http://") + homeWizardIP + "/api/v1/data";
  
  hwHttp.begin(url);
  hwHttp.setTimeout(5000);
  
  int httpResponseCode = hwHttp.GET();
  
  if (httpResponseCode == 200) {
    String payload = hwHttp.getString();
    
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);
    
    if (!error) {
      activeTariff = doc["active_tariff"] | 1;
      activePower = doc["active_power_w"] | 0.0;
      activePowerL1 = doc["active_power_l1_w"] | 0.0;
      activePowerL2 = doc["active_power_l2_w"] | 0.0;
      activePowerL3 = doc["active_power_l3_w"] | 0.0;
      totalPowerImportT1 = doc["total_power_import_t1_kwh"] | 0.0;
      totalPowerImportT2 = doc["total_power_import_t2_kwh"] | 0.0;
      totalPowerExport = doc["total_power_export_kwh"] | 0.0;
      
      Serial.print("House Power: ");
      Serial.print(activePower);
      Serial.println(" W");
    }
  } else {
    Serial.print("HomeWizard Error: ");
    Serial.println(httpResponseCode);
  }
  
  hwHttp.end();
}

void fetchChargerData() {
  if (!alfenLogin()) {
    return;
  }
  
  float pTotal_kW = 0.0;
  String mode3 = "";
  
  if (fetchProps(pTotal_kW, mode3)) {
    mode3State = mode3;
    chargingPower = pTotal_kW * 1000; // Convert to watts
    
    // Determine connection and charging state
    isConnected = (mode3 != "A" && mode3 != "E");
    isCharging = (mode3 == "C2" || mode3 == "D2");
    
    Serial.print("Charger Mode3: ");
    Serial.print(mode3);
    Serial.print(" | Power: ");
    Serial.print(chargingPower);
    Serial.println("W");
  }
  
  alfenLogout();
}

void updateChargerControl() {
  // Only control if vehicle is connected
  if (!isConnected) {
    chargerStatus = "Not Connected";
    return;
  }
  
  // Calculate available power for charging
  availablePower = TARGET_MAX_POWER - activePower;
  
  // Logic: Stop if above 6000W and charging, Start if below 1000W and connected
  if (activePower >= STOP_CHARGING_THRESHOLD && isCharging) {
    // STOP charging - power consumption too high
    setChargingCurrent(0.0);
    chargingEnabled = false;
    chargerStatus = "STOPPED";
    Serial.println("Charging STOPPED - power above 6000W");
  } 
  else if (activePower < START_CHARGING_THRESHOLD && isConnected && !isCharging) {
    // Check if we have enough available power to charge at minimum
    if (availablePower >= MIN_CHARGING_POWER) {
      float optimalCurrent = availablePower / (VOLTAGE * PHASES);
      optimalCurrent = constrain(optimalCurrent, MIN_CHARGING_CURRENT, MAX_CHARGING_CURRENT);
      
      setChargingCurrent(optimalCurrent);
      chargingEnabled = true;
      chargerStatus = "STARTING";
      Serial.print("Charging STARTING at ");
      Serial.print(optimalCurrent);
      Serial.println("A");
    } else {
      chargerStatus = "Insufficient Power";
      Serial.println("Cannot start - need 4200W minimum");
    }
  }
  else if (isCharging) {
    // ADJUST charging current based on available power
    // But if available power drops below minimum, stop charging
    if (availablePower < MIN_CHARGING_POWER) {
      setChargingCurrent(0.0);
      chargingEnabled = false;
      chargerStatus = "STOPPED (Min)";
      Serial.println("Charging STOPPED - below 4200W minimum");
    } else {
      float optimalCurrent = availablePower / (VOLTAGE * PHASES);
      optimalCurrent = constrain(optimalCurrent, MIN_CHARGING_CURRENT, MAX_CHARGING_CURRENT);
      setChargingCurrent(optimalCurrent);
      chargerStatus = "ACTIVE";
    }
  } else {
    chargerStatus = "IDLE";
  }
}

void setChargingCurrent(float current) {
  // Skip if change is less than 0.5A
  if (abs(current - currentChargingCurrent) < 0.5) {
    return;
  }
  
  currentChargingCurrent = current;
  
  if (!alfenLogin()) {
    chargerStatus = "Login Error";
    return;
  }
  
  delay(100);
  
  // Set charging current
  String url = String("https://") + alfenIP + "/api/prop";
  http.begin(secureClient, url);
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(5000);
  
  JsonDocument propDoc;
  propDoc["2129_0"] = current; // Max charging current property
  
  String propJson;
  serializeJson(propDoc, propJson);
  
  Serial.print("Setting current to: ");
  Serial.print(current);
  Serial.println(" A");
  
  int httpResponseCode = http.POST(propJson);
  
  if (httpResponseCode == 200) {
    Serial.println("Current updated");
  } else {
    Serial.print("Update failed: ");
    Serial.println(httpResponseCode);
    chargerStatus = "Write Error";
  }
  
  http.end();
  delay(100);
  alfenLogout();
}

void displayData() {
  tft.fillScreen(TFT_BLACK);
  
  // Header
  tft.setTextSize(2);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.setCursor(10, 5);
  tft.println("Energy Monitor");
  
  tft.drawLine(0, 30, tft.width(), 30, TFT_DARKGREY);
  
  // House Power
  tft.setTextSize(1);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setCursor(10, 38);
  tft.println("House Power:");
  
  tft.setTextSize(3);
  if (activePower < 2500) {
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
  } else if (activePower < 4000) {
    tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  } else if (activePower < 5000) {
    tft.setTextColor(TFT_ORANGE, TFT_BLACK);
  } else {
    tft.setTextColor(TFT_RED, TFT_BLACK);
  }
  
  tft.setCursor(10, 58);
  tft.printf("%.0fW", activePower);
  
  // Charger Status
  tft.setTextSize(1);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setCursor(170, 38);
  tft.println("Charger:");
  
  tft.setTextSize(3);
  if (isCharging) {
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
  } else if (isConnected) {
    tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  } else {
    tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  }
  tft.setCursor(170, 52);
  if (chargingPower > 0) {
    tft.printf("%.0fW", chargingPower);
  } else {
    tft.print("0W");
  }
  
  tft.setTextSize(1);
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setCursor(170, 78);
  tft.println(chargerStatus);
  
  // Total Energy
  tft.setTextSize(1);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setCursor(10, 95);
  tft.println("Import:");
  
  tft.setTextSize(2);
  tft.setTextColor(TFT_ORANGE, TFT_BLACK);
  tft.setCursor(10, 108);
  float totalImport = totalPowerImportT1 + totalPowerImportT2;
  tft.printf("%.1f kWh", totalImport);
  
  // Export
  if (totalPowerExport > 0) {
    tft.setTextSize(1);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setCursor(170, 95);
    tft.println("Export:");
    
    tft.setTextSize(2);
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.setCursor(170, 108);
    tft.printf("%.1f kWh", totalPowerExport);
  }
  
  // Bottom info
  tft.drawLine(0, 135, tft.width(), 135, TFT_DARKGREY);
  tft.setTextSize(1);
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setCursor(10, 142);
  tft.printf("Avail: %.0fW", availablePower);
  
  tft.setCursor(10, 155);
  tft.printf("Target: %.0fW", TARGET_MAX_POWER);
  
  // Tariff
  tft.setTextSize(2);
  tft.setCursor(180, 142);
  if (activeTariff == 2) {
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.print("Night");
  } else {
    tft.setTextColor(TFT_ORANGE, TFT_BLACK);
    tft.print("Day");
  }
}

void displayError(String message) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_RED, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(10, 60);
  tft.println(message);
}

void sleepScreen() {
  Serial.println("Screen sleeping...");
  screenOn = false;
  tft.fillScreen(TFT_BLACK);
  digitalWrite(38, LOW);
}

void wakeScreen() {
  Serial.println("Screen waking...");
  screenOn = true;
  lastActivityTime = millis();
  digitalWrite(38, HIGH);
  displayData();
}

String baseUrl() {
  return String("https://") + alfenIP;
}

bool httpPostJson(const String& path, const String& jsonBody, String& payloadOut) {
  String url = baseUrl() + path;
  http.begin(secureClient, url);
  http.addHeader("Content-Type", "application/json; charset=utf-8");
  int code = http.POST(jsonBody);
  if (code > 0) {
    payloadOut = http.getString();
  }
  http.end();
  return code >= 200 && code < 300;
}

bool httpGet(const String& path, String& payloadOut) {
  String url = baseUrl() + path;
  http.begin(secureClient, url);
  int code = http.GET();
  if (code > 0) {
    payloadOut = http.getString();
  }
  http.end();
  return code >= 200 && code < 300;
}

bool alfenLogin() {
  String body = String("{\"username\":\"") + ALFEN_USER + "\",\"password\":\"" + ALFEN_PASS + "\"}";
  String resp;
  bool ok = httpPostJson("/api/login", body, resp);
  loggedIn = ok;
  return ok;
}

void alfenLogout() {
  String resp;
  if (loggedIn) {
    httpPostJson("/api/logout", "{}", resp);
    loggedIn = false;
  }
}

bool fetchProps(float& pTotal_kW, String& mode3) {
  String resp;
  if (!httpGet(String("/api/prop?ids=") + PROP_IDS, resp)) {
    return false;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, resp);
  if (err) return false;

  JsonArray props = doc["properties"].as<JsonArray>();
  for (JsonObject p : props) {
    const char* id = p["id"] | "";
    if (!strcmp(id, "2221_16")) {
      pTotal_kW = (float)p["value"];
    } else if (!strcmp(id, "2501_2")) {
      mode3 = String(p["value"].as<const char*>());
    }
  }
  return true;
}