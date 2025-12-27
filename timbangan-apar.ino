#include <ESP8266WiFi.h>
#include <WiFiClient.h>
#include <ESP8266WebServer.h>
#include <ESP8266HTTPClient.h>
#include <EEPROM.h>
#include <ArduinoJson.h>
#include <HX711.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// Default Configuration
const char* defaultSsid = "APAR_SCALE_CONFIG";
const char* defaultPassword = "config123";
IPAddress localIP(11, 22, 33, 44);
IPAddress gateway(11, 22, 33, 1);
IPAddress subnet(255, 255, 255, 0);

// Server Configuration
const char* serverUrl = "http://192.168.1.3:3000";
const String deviceId = "APAR_SCALE_01";

// HX711 Configuration
#define DT_PIN D5
#define SCK_PIN D6
float calibration_factor = 106600.0;

// OLED Configuration for YELLOW/BLUE display
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define SDA_PIN D2
#define SCL_PIN D1

// Color definitions for YELLOW/BLUE OLED
#define YELLOW_COLOR 1
#define BLUE_COLOR 2
#define WHITE_COLOR SSD1306_WHITE
#define BLACK_COLOR SSD1306_BLACK

// EEPROM Configuration
#define EEPROM_SIZE 512
#define SSID_ADDR 0
#define PASS_ADDR 100

HX711 scale;
WiFiClient client;
HTTPClient http;
ESP8266WebServer webServer(80);
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// WiFi credentials storage
String savedSsid = "";
String savedPassword = "";

// System variables
float currentWeight = 0.0;
bool isConnected = false;
bool isHotspotMode = false;
unsigned long lastHeartbeat = 0;
unsigned long lastWeightSend = 0;
unsigned long lastDisplayUpdate = 0;
unsigned long lastScanTime = 0;
unsigned long wifiReconnectAttempt = 0;
const unsigned long RECONNECT_INTERVAL = 30000; // 30 seconds

void setup() {
    Serial.begin(115200);
    EEPROM.begin(EEPROM_SIZE);
    delay(1000);
    
    Serial.println("\n=== APAR MONITORING SYSTEM ===");
    Serial.println("Starting setup...");
    
    // Initialize OLED
    Wire.begin(SDA_PIN, SCL_PIN);
    if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
        Serial.println(F("SSD1306 allocation failed"));
        for(;;);
    }
    
    // Show startup screen
    showStartupScreen();
    
    // Initialize HX711
    initializeScale();
    
    // Load saved WiFi credentials
    loadWiFiCredentials();
    
    // Try to connect to saved WiFi
    if (savedSsid.length() > 0) {
        Serial.println("Found saved WiFi credentials");
        Serial.print("SSID: ");
        Serial.println(savedSsid);
        
        display.clearDisplay();
        display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
        display.setTextColor(BLACK_COLOR);
        display.setTextSize(1);
        display.setCursor(10, 4);
        display.println("CONNECTING");
        
        display.setTextColor(WHITE_COLOR);
        display.setCursor(0, 25);
        display.print("To: ");
        display.println(savedSsid.substring(0, 15));
        display.display();
        
        connectToWiFi(savedSsid.c_str(), savedPassword.c_str(), 30000);
    }
    
    // If not connected, start hotspot
    if (!isConnected) {
        startHotspot();
    } else {
        // Register device if connected
        registerDevice();
    }
    
    // Initialize web server
    setupWebServer();
    
    // System ready
    showSystemReadyScreen();
    Serial.println("Setup complete!");
}

void loop() {
    // Handle web server requests
    webServer.handleClient();
    
    // If in hotspot mode, skip weight functions
    if (isHotspotMode) {
        updateHotspotDisplay();
        delay(100);
        return;
    }
    
    // Maintain WiFi connection
    if (WiFi.status() != WL_CONNECTED) {
        isConnected = false;
        
        // Try to reconnect every 30 seconds
        if (millis() - wifiReconnectAttempt > RECONNECT_INTERVAL) {
            wifiReconnectAttempt = millis();
            
            display.clearDisplay();
            display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
            display.setTextColor(BLACK_COLOR);
            display.setTextSize(1);
            display.setCursor(15, 4);
            display.println("RECONNECTING");
            
            display.setTextColor(WHITE_COLOR);
            display.setCursor(0, 30);
            display.println("Trying to reconnect...");
            display.display();
            
            if (savedSsid.length() > 0) {
                connectToWiFi(savedSsid.c_str(), savedPassword.c_str(), 10000);
            }
            
            if (!isConnected) {
                startHotspot();
                return;
            }
        }
    } else {
        isConnected = true;
    }
    
    // Read weight
    currentWeight = readWeight();
    
    // Update display every 500ms
    if (millis() - lastDisplayUpdate > 500) {
        updateDisplay();
        lastDisplayUpdate = millis();
    }
    
    // Send heartbeat every 30 seconds
    if (millis() - lastHeartbeat > 30000 && isConnected) {
        sendHeartbeat();
        lastHeartbeat = millis();
    }
    
    // Send weight data every 2 seconds if connected
    if (millis() - lastWeightSend > 2000 && isConnected) {
        sendWeightData();
        lastWeightSend = millis();
    }
    
    // Handle serial commands
    handleSerialCommands();
    
    delay(100);
}

// ==================== DISPLAY FUNCTIONS ====================
void showStartupScreen() {
    display.clearDisplay();
    display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
    display.setTextColor(BLACK_COLOR);
    display.setTextSize(1);
    display.setCursor(30, 4);
    display.println("APAR SYSTEM");
    
    display.setTextColor(WHITE_COLOR);
    display.setCursor(0, 25);
    display.println("Weight Monitoring");
    display.setCursor(0, 40);
    display.println("Initializing...");
    display.display();
    delay(2000);
}

void initializeScale() {
    display.clearDisplay();
    display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
    display.setTextColor(BLACK_COLOR);
    display.setTextSize(1);
    display.setCursor(20, 4);
    display.println("SCALE INIT");
    
    display.setTextColor(WHITE_COLOR);
    display.setCursor(0, 25);
    display.println("Initializing HX711...");
    display.display();
    
    scale.begin(DT_PIN, SCK_PIN);
    scale.set_scale(calibration_factor);
    
    if (scale.wait_ready_timeout(1000)) {
        scale.tare();
        display.setCursor(0, 40);
        display.println("HX711 Ready");
        Serial.println("HX711 siap");
    } else {
        display.setCursor(0, 40);
        display.println("HX711 Error!");
        display.display();
        Serial.println("ERROR: HX711 gagal");
        while(true);
    }
    display.display();
    delay(1000);
}

void showSystemReadyScreen() {
    display.clearDisplay();
    display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
    display.setTextColor(BLACK_COLOR);
    display.setTextSize(1);
    display.setCursor(20, 4);
    
    if (isHotspotMode) {
        display.println("HOTSPOT MODE");
    } else {
        display.println("SYSTEM READY");
    }
    
    display.setTextColor(WHITE_COLOR);
    display.setCursor(25, 30);
    display.setTextSize(2);
    
    if (isHotspotMode) {
        display.println("CONFIG");
        display.setTextSize(1);
        display.setCursor(0, 50);
        display.print("IP: 11.22.33.44");
    } else {
        display.println("READY!");
        display.setTextSize(1);
        display.setCursor(0, 50);
        display.print("WiFi: ");
        display.print(WiFi.SSID());
    }
    
    display.display();
    delay(1000);
}

void updateDisplay() {
    display.clearDisplay();
    
    // Yellow header
    display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
    display.setTextColor(BLACK_COLOR);
    display.setTextSize(1);
    display.setCursor(5, 4);
    display.print("APAR Scale");
    
    // WiFi status
    display.setCursor(80, 4);
    if (isConnected) {
        display.print("[WiFi ON]");
    } else {
        display.print("[WiFi OFF]");
    }
    
    // Blue section for weight
    display.setTextColor(WHITE_COLOR);
    display.setTextSize(3);
    
    String weightStr = String(currentWeight, 1);
    int textWidth = weightStr.length() * 18;
    int xPos = (128 - textWidth - 25) / 2;
    
    display.setCursor(xPos, 20);
    display.print(currentWeight, 1);
    display.setTextSize(2);
    display.print(" kg");
    
    // Divider line
    display.drawLine(0, 50, 128, 50, WHITE_COLOR);
    
    // Footer info
    display.setTextSize(1);
    display.setCursor(0, 54);
    display.print("ID:");
    display.print(deviceId);
    
    display.setCursor(70, 54);
    if (isConnected) {
        display.print("Tare: SER");
    } else {
        display.print("CONFIG NEEDED");
    }
    
    display.display();
}

void updateHotspotDisplay() {
    display.clearDisplay();
    
    // Yellow header
    display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
    display.setTextColor(BLACK_COLOR);
    display.setTextSize(1);
    display.setCursor(10, 4);
    display.println("HOTSPOT MODE");
    
    // Blue content
    display.setTextColor(WHITE_COLOR);
    display.setCursor(0, 25);
    display.println("SSID: APAR_SCALE");
    display.setCursor(0, 35);
    display.println("Pass: config123");
    display.setCursor(0, 45);
    display.println("IP: 11.22.33.44");
    
    // Client count
    display.setCursor(0, 55);
    display.print("Clients: ");
    display.print(WiFi.softAPgetStationNum());
    
    display.display();
}

// ==================== WIFI FUNCTIONS ====================
void loadWiFiCredentials() {
    char ssidBuffer[100];
    char passBuffer[100];
    
    // Read SSID
    for (int i = 0; i < 100; i++) {
        ssidBuffer[i] = EEPROM.read(SSID_ADDR + i);
        if (ssidBuffer[i] == 0) break;
    }
    
    // Read Password
    for (int i = 0; i < 100; i++) {
        passBuffer[i] = EEPROM.read(PASS_ADDR + i);
        if (passBuffer[i] == 0) break;
    }
    
    savedSsid = String(ssidBuffer);
    savedPassword = String(passBuffer);
    
    Serial.println("Loaded credentials from EEPROM:");
    Serial.print("SSID: ");
    Serial.println(savedSsid);
    Serial.print("Password: ");
    Serial.println(savedPassword);
}

void saveWiFiCredentials(const char* ssid, const char* password) {
    // Clear EEPROM first
    for (int i = 0; i < 200; i++) {
        EEPROM.write(SSID_ADDR + i, 0);
    }
    
    // Save SSID
    for (int i = 0; i < strlen(ssid); i++) {
        EEPROM.write(SSID_ADDR + i, ssid[i]);
    }
    EEPROM.write(SSID_ADDR + strlen(ssid), 0);
    
    // Save Password
    for (int i = 0; i < strlen(password); i++) {
        EEPROM.write(PASS_ADDR + i, password[i]);
    }
    EEPROM.write(PASS_ADDR + strlen(password), 0);
    
    EEPROM.commit();
    
    savedSsid = String(ssid);
    savedPassword = String(password);
    
    Serial.println("Credentials saved to EEPROM");
}

void connectToWiFi(const char* ssid, const char* password, int timeout) {
    Serial.print("Connecting to WiFi: ");
    Serial.println(ssid);
    
    WiFi.begin(ssid, password);
    
    unsigned long startTime = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startTime < timeout) {
        delay(500);
        Serial.print(".");
        
        // Update display dots
        static int dotCount = 0;
        dotCount = (dotCount + 1) % 4;
        
        display.fillRect(0, 45, 128, 20, BLACK_COLOR);
        display.setCursor(0, 45);
        display.print("Connecting");
        for (int i = 0; i < dotCount; i++) {
            display.print(".");
        }
        display.display();
    }
    
    if (WiFi.status() == WL_CONNECTED) {
        isConnected = true;
        isHotspotMode = false;
        
        Serial.println("\nWiFi connected!");
        Serial.print("IP address: ");
        Serial.println(WiFi.localIP());
        
        display.fillRect(0, 0, 128, 64, BLACK_COLOR);
        display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
        display.setTextColor(BLACK_COLOR);
        display.setTextSize(1);
        display.setCursor(15, 4);
        display.println("WIFI CONNECTED");
        
        display.setTextColor(WHITE_COLOR);
        display.setCursor(0, 25);
        display.print("SSID: ");
        display.println(WiFi.SSID());
        display.setCursor(0, 40);
        display.print("IP: ");
        display.println(WiFi.localIP().toString());
        display.display();
        
        delay(2000);
    } else {
        isConnected = false;
        Serial.println("\nWiFi connection failed");
    }
}

void startHotspot() {
    Serial.println("Starting Hotspot mode...");
    
    WiFi.mode(WIFI_AP);
    WiFi.softAPConfig(localIP, gateway, subnet);
    WiFi.softAP(defaultSsid, defaultPassword);
    
    isHotspotMode = true;
    isConnected = false;
    
    Serial.print("Hotspot SSID: ");
    Serial.println(defaultSsid);
    Serial.print("Hotspot IP: ");
    Serial.println(localIP);
    
    display.clearDisplay();
    display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
    display.setTextColor(BLACK_COLOR);
    display.setTextSize(1);
    display.setCursor(10, 4);
    display.println("HOTSPOT ACTIVE");
    
    display.setTextColor(WHITE_COLOR);
    display.setCursor(0, 25);
    display.print("SSID: ");
    display.println(defaultSsid);
    display.setCursor(0, 40);
    display.print("Pass: ");
    display.println(defaultPassword);
    display.setCursor(0, 50);
    display.print("IP: ");
    display.println("11.22.33.44");
    display.display();
}

// ==================== WEB SERVER FUNCTIONS ====================
void setupWebServer() {
    // Root page - WiFi Configuration
    webServer.on("/", HTTP_GET, []() {
        String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>APAR Scale WiFi Config</title>
    <style>
        body { font-family: Arial, sans-serif; margin: 20px; background: #f0f0f0; }
        .container { max-width: 500px; margin: 0 auto; background: white; padding: 20px; border-radius: 10px; box-shadow: 0 2px 10px rgba(0,0,0,0.1); }
        h1 { color: #333; text-align: center; }
        .status { padding: 10px; margin: 10px 0; border-radius: 5px; }
        .connected { background: #d4edda; color: #155724; }
        .hotspot { background: #fff3cd; color: #856404; }
        .form-group { margin: 15px 0; }
        label { display: block; margin-bottom: 5px; font-weight: bold; }
        input[type="text"], input[type="password"], select { width: 100%; padding: 10px; border: 1px solid #ddd; border-radius: 5px; box-sizing: border-box; }
        button { background: #007bff; color: white; border: none; padding: 12px 20px; border-radius: 5px; cursor: pointer; width: 100%; font-size: 16px; }
        button:hover { background: #0056b3; }
        .hidden { display: none; }
        .scan-btn { background: #28a745; margin-bottom: 15px; }
        .scan-btn:hover { background: #218838; }
        .network-list { max-height: 200px; overflow-y: auto; border: 1px solid #ddd; border-radius: 5px; padding: 10px; }
        .network-item { padding: 8px; border-bottom: 1px solid #eee; cursor: pointer; }
        .network-item:hover { background: #f8f9fa; }
        .network-item:last-child { border-bottom: none; }
        .current-wifi { background: #e7f3ff; }
    </style>
</head>
<body>
    <div class="container">
        <h1>APAR Scale WiFi Configuration</h1>
        
        <div class="status hotspot">
            <strong>Mode:</strong> Hotspot<br>
            <strong>Device ID:</strong> )rawliteral" + deviceId + R"rawliteral(<br>
            <strong>Hotspot IP:</strong> 11.22.33.44
        </div>
        
        <div class="form-group">
            <button class="scan-btn" onclick="scanNetworks()">Scan WiFi Networks</button>
        </div>
        
        <div id="scanResults" class="network-list hidden"></div>
        
        <form id="wifiForm" onsubmit="saveWiFi(event)">
            <div class="form-group">
                <label for="ssid">WiFi Network (SSID):</label>
                <select id="ssid" name="ssid" required>
                    <option value="">Select Network</option>
                </select>
            </div>
            
            <div class="form-group">
                <label for="password">Password:</label>
                <input type="password" id="password" name="password" placeholder="Enter WiFi password">
            </div>
            
            <div class="form-group">
                <button type="submit">Save & Connect</button>
            </div>
        </form>
        
        <div id="message" class="hidden"></div>
        
        <div class="form-group">
            <button onclick="resetToHotspot()" style="background: #dc3545;">Reset to Hotspot</button>
        </div>
    </div>
    
    <script>
        function scanNetworks() {
            document.getElementById('scanResults').innerHTML = '<div style="text-align:center;padding:20px;">Scanning... Please wait.</div>';
            document.getElementById('scanResults').classList.remove('hidden');
            
            fetch('/scan')
                .then(response => response.json())
                .then(data => {
                    let resultsDiv = document.getElementById('scanResults');
                    let select = document.getElementById('ssid');
                    
                    // Clear previous options except the first one
                    while(select.options.length > 1) {
                        select.remove(1);
                    }
                    
                    if (data.networks && data.networks.length > 0) {
                        let html = '<h3>Available Networks:</h3>';
                        data.networks.forEach(network => {
                            html += `<div class="network-item" onclick="selectNetwork('${network.ssid}', ${network.encryption})">
                                <strong>${network.ssid}</strong><br>
                                Signal: ${network.rssi}dBm | ${network.encryption ? 'Secured' : 'Open'}
                            </div>`;
                            
                            // Add to dropdown
                            let option = document.createElement('option');
                            option.value = network.ssid;
                            option.text = `${network.ssid} (${network.rssi}dBm)`;
                            select.add(option);
                        });
                        resultsDiv.innerHTML = html;
                    } else {
                        resultsDiv.innerHTML = '<div style="text-align:center;padding:20px;">No networks found.</div>';
                    }
                })
                .catch(error => {
                    document.getElementById('scanResults').innerHTML = 
                        '<div style="text-align:center;padding:20px;color:red;">Error scanning networks.</div>';
                });
        }
        
        function selectNetwork(ssid, encrypted) {
            document.getElementById('ssid').value = ssid;
            document.getElementById('scanResults').classList.add('hidden');
            
            if (encrypted) {
                document.getElementById('password').focus();
            } else {
                document.getElementById('password').value = '';
            }
        }
        
        function saveWiFi(event) {
            event.preventDefault();
            
            const ssid = document.getElementById('ssid').value;
            const password = document.getElementById('password').value;
            
            if (!ssid) {
                showMessage('Please select a WiFi network', 'error');
                return;
            }
            
            showMessage('Connecting... Please wait.', 'info');
            
            fetch('/configure', {
                method: 'POST',
                headers: {
                    'Content-Type': 'application/json',
                },
                body: JSON.stringify({
                    ssid: ssid,
                    password: password
                })
            })
            .then(response => response.json())
            .then(data => {
                if (data.success) {
                    showMessage('WiFi configured successfully! Device will restart and try to connect.', 'success');
                    setTimeout(() => {
                        showMessage('Restarting device...', 'info');
                        setTimeout(() => {
                            fetch('/restart')
                                .then(() => {
                                    showMessage('Device restarting... Please wait 30 seconds then check if connected.', 'info');
                                });
                        }, 2000);
                    }, 2000);
                } else {
                    showMessage('Error: ' + data.message, 'error');
                }
            })
            .catch(error => {
                showMessage('Connection error: ' + error, 'error');
            });
        }
        
        function resetToHotspot() {
            if (confirm('Are you sure? This will clear saved WiFi credentials.')) {
                fetch('/reset')
                    .then(response => response.json())
                    .then(data => {
                        if (data.success) {
                            showMessage('Reset successful! Device will restart in hotspot mode.', 'success');
                            setTimeout(() => {
                                location.reload();
                            }, 2000);
                        }
                    });
            }
        }
        
        function showMessage(text, type) {
            const messageDiv = document.getElementById('message');
            messageDiv.innerHTML = text;
            messageDiv.className = '';
            messageDiv.classList.add('status');
            
            if (type === 'success') {
                messageDiv.classList.add('connected');
            } else if (type === 'error') {
                messageDiv.style.background = '#f8d7da';
                messageDiv.style.color = '#721c24';
            } else {
                messageDiv.style.background = '#d1ecf1';
                messageDiv.style.color = '#0c5460';
            }
            
            messageDiv.classList.remove('hidden');
        }
        
        // Initial scan on page load
        window.onload = function() {
            setTimeout(scanNetworks, 1000);
        };
    </script>
</body>
</html>
        )rawliteral";
        
        webServer.send(200, "text/html", html);
    });
    
    // WiFi scan endpoint
    webServer.on("/scan", HTTP_GET, []() {
        Serial.println("Scanning WiFi networks...");
        
        display.fillRect(0, 0, 128, 64, BLACK_COLOR);
        display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
        display.setTextColor(BLACK_COLOR);
        display.setTextSize(1);
        display.setCursor(20, 4);
        display.println("SCANNING WiFi");
        
        display.setTextColor(WHITE_COLOR);
        display.setCursor(0, 30);
        display.println("Please wait...");
        display.display();
        
        int n = WiFi.scanNetworks();
        Serial.print("Found ");
        Serial.print(n);
        Serial.println(" networks");
        
        DynamicJsonDocument doc(4096);
        JsonArray networks = doc.createNestedArray("networks");
        
        for (int i = 0; i < n; i++) {
            JsonObject network = networks.createNestedObject();
            network["ssid"] = WiFi.SSID(i);
            network["rssi"] = WiFi.RSSI(i);
            network["encryption"] = (WiFi.encryptionType(i) != ENC_TYPE_NONE);
        }
        
        String response;
        serializeJson(doc, response);
        webServer.send(200, "application/json", response);
        
        delay(100);
    });
    
    // WiFi configuration endpoint
    webServer.on("/configure", HTTP_POST, []() {
        if (!webServer.hasArg("plain")) {
            webServer.send(400, "application/json", "{\"success\": false, \"message\": \"No data received\"}");
            return;
        }
        
        String body = webServer.arg("plain");
        DynamicJsonDocument doc(256);
        DeserializationError error = deserializeJson(doc, body);
        
        if (error) {
            webServer.send(400, "application/json", "{\"success\": false, \"message\": \"Invalid JSON\"}");
            return;
        }
        
        String ssid = doc["ssid"];
        String password = doc["password"];
        
        if (ssid.length() == 0) {
            webServer.send(400, "application/json", "{\"success\": false, \"message\": \"SSID is required\"}");
            return;
        }
        
        // Save credentials to EEPROM
        saveWiFiCredentials(ssid.c_str(), password.c_str());
        
        // Update display
        display.fillRect(0, 0, 128, 64, BLACK_COLOR);
        display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
        display.setTextColor(BLACK_COLOR);
        display.setTextSize(1);
        display.setCursor(20, 4);
        display.println("SAVING WiFi");
        
        display.setTextColor(WHITE_COLOR);
        display.setCursor(0, 25);
        display.print("SSID: ");
        display.println(ssid.substring(0, 15));
        display.setCursor(0, 40);
        display.println("Credentials saved!");
        display.display();
        
        webServer.send(200, "application/json", "{\"success\": true, \"message\": \"WiFi credentials saved\"}");
        
        delay(2000);
        
        // Restart to apply new settings
        ESP.restart();
    });
    
    // Reset to hotspot endpoint
    webServer.on("/reset", HTTP_POST, []() {
        // Clear EEPROM
        for (int i = 0; i < 200; i++) {
            EEPROM.write(SSID_ADDR + i, 0);
        }
        EEPROM.commit();
        
        savedSsid = "";
        savedPassword = "";
        
        webServer.send(200, "application/json", "{\"success\": true, \"message\": \"Reset successful\"}");
        
        delay(1000);
        ESP.restart();
    });
    
    // Restart endpoint
    webServer.on("/restart", HTTP_POST, []() {
        webServer.send(200, "application/json", "{\"success\": true, \"message\": \"Restarting\"}");
        delay(1000);
        ESP.restart();
    });
    
    // Start web server
    webServer.begin();
    Serial.println("Web server started");
    Serial.print("Hotspot IP: ");
    Serial.println(localIP);
}

// ==================== DEVICE FUNCTIONS ====================
void registerDevice() {
    if (!isConnected) return;
    
    display.clearDisplay();
    display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
    display.setTextColor(BLACK_COLOR);
    display.setTextSize(1);
    display.setCursor(10, 4);
    display.println("REGISTERING");
    
    display.setTextColor(WHITE_COLOR);
    display.setCursor(0, 25);
    display.println("Registering device...");
    display.display();
    
    String url = String(serverUrl) + "/api/register";
    http.begin(client, url);
    http.addHeader("Content-Type", "application/json");
    
    DynamicJsonDocument doc(200);
    doc["deviceId"] = deviceId;
    doc["deviceName"] = "Timbangan APAR 01";
    doc["location"] = "Gudang APAR";
    
    String payload;
    serializeJson(doc, payload);
    
    int httpCode = http.POST(payload);
    
    display.fillRect(0, 40, 128, 24, BLACK_COLOR);
    display.setCursor(0, 40);
    
    if (httpCode > 0) {
        display.print("Success: ");
        display.println(httpCode);
        Serial.print("Device registered. Response: ");
        Serial.println(httpCode);
    } else {
        display.print("Failed: ");
        display.println(httpCode);
        Serial.print("Device registration failed: ");
        Serial.println(http.errorToString(httpCode).c_str());
    }
    
    display.display();
    delay(1000);
    http.end();
}

void sendHeartbeat() {
    if (!isConnected) return;
    
    String url = String(serverUrl) + "/api/register";
    http.begin(client, url);
    http.addHeader("Content-Type", "application/json");
    
    DynamicJsonDocument doc(200);
    doc["deviceId"] = deviceId;
    
    String payload;
    serializeJson(doc, payload);
    
    http.POST(payload);
    http.end();
}

void sendWeightData() {
    if (!isConnected) return;
    
    String url = String(serverUrl) + "/api/sensor-data";
    http.begin(client, url);
    http.addHeader("Content-Type", "application/json");
    
    DynamicJsonDocument doc(200);
    doc["deviceId"] = deviceId;
    doc["weight"] = currentWeight;
    doc["timestamp"] = millis();
    
    String payload;
    serializeJson(doc, payload);
    
    http.POST(payload);
    http.end();
}

void sendTareCommand() {
    if (!isConnected) return;
    
    String url = String(serverUrl) + "/api/scale/tare";
    http.begin(client, url);
    http.addHeader("Content-Type", "application/json");
    
    DynamicJsonDocument doc(200);
    doc["deviceId"] = deviceId;
    
    String payload;
    serializeJson(doc, payload);
    
    http.POST(payload);
    http.end();
}

float readWeight() {
    if (scale.is_ready()) {
        float weight = scale.get_units(3);
        if (weight < 0) weight = 0;
        return weight;
    }
    return 0.0;
}

void handleSerialCommands() {
    if (Serial.available()) {
        String cmd = Serial.readStringUntil('\n');
        cmd.trim();
        
        if (cmd == "tare") {
            scale.tare();
            Serial.println("Tare OK");
            sendTareCommand();
            
            display.clearDisplay();
            display.fillRect(0, 0, 128, 16, YELLOW_COLOR);
            display.setTextColor(BLACK_COLOR);
            display.setTextSize(1);
            display.setCursor(40, 4);
            display.println("TARE");
            
            display.setTextColor(WHITE_COLOR);
            display.setTextSize(2);
            display.setCursor(20, 30);
            display.println("COMPLETED");
            display.display();
            delay(1000);
        } else if (cmd == "weight") {
            Serial.print("Weight: ");
            Serial.print(currentWeight, 3);
            Serial.println(" kg");
        } else if (cmd == "status") {
            Serial.print("WiFi Status: ");
            Serial.println(isConnected ? "Connected" : "Disconnected");
            Serial.print("Mode: ");
            Serial.println(isHotspotMode ? "Hotspot" : "Normal");
            if (isConnected) {
                Serial.print("SSID: ");
                Serial.println(WiFi.SSID());
                Serial.print("IP: ");
                Serial.println(WiFi.localIP());
            }
            if (isHotspotMode) {
                Serial.print("Hotspot IP: ");
                Serial.println(localIP);
                Serial.print("Connected clients: ");
                Serial.println(WiFi.softAPgetStationNum());
            }
            Serial.print("Saved SSID: ");
            Serial.println(savedSsid);
        } else if (cmd == "hotspot") {
            Serial.println("Switching to hotspot mode...");
            startHotspot();
        } else if (cmd == "scan") {
            Serial.println("Scanning WiFi networks...");
            int n = WiFi.scanNetworks();
            Serial.print("Found ");
            Serial.print(n);
            Serial.println(" networks:");
            for (int i = 0; i < n; i++) {
                Serial.print(i + 1);
                Serial.print(": ");
                Serial.print(WiFi.SSID(i));
                Serial.print(" (");
                Serial.print(WiFi.RSSI(i));
                Serial.print("dBm) ");
                Serial.println((WiFi.encryptionType(i) == ENC_TYPE_NONE) ? "Open" : "Secured");
            }
        } else if (cmd == "reset") {
            Serial.println("Resetting WiFi credentials...");
            saveWiFiCredentials("", "");
            Serial.println("Restarting...");
            ESP.restart();
        } else if (cmd == "restart") {
            Serial.println("Restarting device...");
            ESP.restart();
        }
    }
}