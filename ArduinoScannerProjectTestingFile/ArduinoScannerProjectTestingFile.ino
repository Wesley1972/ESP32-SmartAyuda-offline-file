#include <SPI.h>
#include <MFRC522.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// --- ESP32 PIN DEFINITIONS (Right-Side 'S' Column) ---
#define SS_PIN 5       // D5  (was Uno Pin 10)
#define RST_PIN 4      // D4  (was Uno Pin 7)
#define BUZZER_PIN 15  // D15 (was Uno Pin 8)
#define RED_LED 16     // D16 (was Uno Pin 6)
#define GREEN_LED 17   // D17 (was Uno Pin 5)
#define YELLOW_LED 13  // D13 (Unused in USB mode, kept LOW)

// Create the RFID object
MFRC522 rfid(SS_PIN, RST_PIN);
LiquidCrystal_I2C lcd(0x27, 16, 2);  // Change 0x27 to 0x3F if blank

unsigned long lastRfidCheck = 0;
unsigned long lastBlinkTime = 0;
int counter = 0;
bool isRfidReady = false;
bool redLedState = LOW;

void showLcd(String line1, String line2) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(line1.substring(0, 16));
  lcd.setCursor(0, 1);
  lcd.print(line2.substring(0, 16));
}

void setup() {
  Serial.begin(115200);

  Wire.begin(21, 22);
  lcd.init();
  lcd.backlight();
  showLcd("SmartAyuda", "Starting...");
  delay(5000);

  // Configure LED and Buzzer pins as Outputs
  pinMode(RST_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(RED_LED, OUTPUT);
  pinMode(GREEN_LED, OUTPUT);
  pinMode(YELLOW_LED, OUTPUT);

  digitalWrite(GREEN_LED, LOW);
  digitalWrite(YELLOW_LED, LOW);

  SPI.begin();
  hardResetRC522();

  isRfidReady = checkRfidActive();
  if (isRfidReady) {
    digitalWrite(RED_LED, HIGH);  // Solid Red = Ready to scan
    tone(BUZZER_PIN, 1500, 150);  // Ready chirp
    Serial.println("Ready to scan");
    showLcd("System Ready", "Tap RFID Card...");
  } else {
    Serial.println("RFID scan unresponsive");
    showLcd("RFID Error!", "Check Wiring");
    errorBeep();
  }
}

void loop() {
  // Check if RC522 is active and auto-recover if unresponsive
  if (millis() - lastRfidCheck >= 2000) {
    lastRfidCheck = millis();
    bool currentlyActive = checkRfidActive();

    if (!currentlyActive) {
      counter++;
      isRfidReady = false;
      Serial.print("RFID scan unresponsive - reinitializing... Count: ");
      Serial.println(counter);
      showLcd("RFID Lost! #" + String(counter), "Reinitializing..");
      hardResetRC522();

      if (checkRfidActive()) {
        isRfidReady = true;
        counter = 0;
        Serial.println("Ready to scan");
        digitalWrite(RED_LED, HIGH);
        showLcd("System Ready", "Tap RFID Card...");
      }
    } else {
      if (!isRfidReady || counter > 0) {
        isRfidReady = true;
        counter = 0;
        Serial.println("Ready to scan");
        digitalWrite(RED_LED, HIGH);
        showLcd("System Ready", "Tap RFID Card...");
      }
    }
  }

  // Blink Red LED continuously if RC522 is disconnected
  if (!isRfidReady) {
    if (millis() - lastBlinkTime >= 500) {
      lastBlinkTime = millis();
      redLedState = !redLedState;
      digitalWrite(RED_LED, redLedState);
    }
    return;
  }

  // Wait for a card
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) {
    return;
  }

  // Extract the UID
  String uidString = "";
  for (byte i = 0; i < rfid.uid.size; i++) {
    uidString += String(rfid.uid.uidByte[i] < 0x10 ? "0" : "");
    uidString += String(rfid.uid.uidByte[i], HEX);
  }
  uidString.toUpperCase();

  // Clear any old bytes before sending a new scan
  while (Serial.available()) Serial.read();

  // Send ONLY the raw UID over USB Serial for app.py to read
  Serial.println(uidString);
  showLcd("Checking DB...", uidString);

  // Wait up to 3 seconds for app.py to reply with the user's name
  String userName = "";
  unsigned long startWait = millis();
  while (millis() - startWait < 3000) {
    if (Serial.available() > 0) {
      userName = Serial.readStringUntil('\n');
      userName.trim();
      break;
    }
  }

  if (userName.length() == 0) {
    userName = "No DB Reply";  // Fallback if app.py is not running
  }
  // ------------------------------------------------------------------------------
  // if (userName == "DUPLICATE") {
  //   showLcd("Duplicate Claim", "Detected!");
  //   duplicateAlert();
  //   delay(3000);  // Hold message on LCD (~5s total including the 2s alert)
  // } else if (userName == "Unregistered" || userName == "No DB Reply" || userName == "Server Error") {

  if (userName == "DUPLICATE") {
    showLcd("Duplicate Claim", "Detected!");
    duplicateAlert();
    delay(5000);
  } else if (userName == "ADMIN_BLOCKED") {
    showLcd("Admin Card", "Blocked!");
    // errorBeep();
    duplicateAlert();
    delay(5000);
  } else if (userName == "Unregistered" || userName == "No DB Reply" || userName == "Server Error") {
    // ------------------------------------------------------------------------------

    showLcd(userName, uidString);
    errorBeep();
    delay(5000);
  } else {
    showLcd("Scanned User:", userName);
    digitalWrite(RED_LED, LOW);
    digitalWrite(GREEN_LED, HIGH);
    tone(BUZZER_PIN, 2700, 200);
    delay(5000);
    digitalWrite(GREEN_LED, LOW);
    digitalWrite(RED_LED, HIGH);
  }

  showLcd("System Ready", "Tap RFID Card...");

  // Halt the module so it only reads the card once per tap
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}

bool checkRfidActive() {
  byte version = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  byte txControl = rfid.PCD_ReadRegister(MFRC522::TxControlReg);
  byte command = rfid.PCD_ReadRegister(MFRC522::CommandReg);

  bool spiAlive = (version != 0x00 && version != 0xFF);
  bool rfFieldOn = ((txControl & 0x03) == 0x03);
  bool chipAwake = ((command & 0x10) == 0x00);

  return (spiAlive && rfFieldOn && chipAwake);
}

void errorBeep() {
  tone(BUZZER_PIN, 400, 150);
  delay(200);
  tone(BUZZER_PIN, 400, 150);
  delay(200);
}

void duplicateAlert() {
  digitalWrite(GREEN_LED, LOW);
  for (int i = 0; i < 5; i++) {
    digitalWrite(RED_LED, HIGH);
    tone(BUZZER_PIN, 600, 200);
    delay(200);
    digitalWrite(RED_LED, LOW);
    delay(200);
  }
  digitalWrite(RED_LED, HIGH);  // Return to solid Red standby light
}

void hardResetRC522() {
  digitalWrite(RST_PIN, LOW);
  delay(50);
  digitalWrite(RST_PIN, HIGH);
  delay(50);
  rfid.PCD_Init();
}

// --- ESP32 EXPANSION BOARD WIRING REFERENCE ---
// Component,    Component Leg / Pin,      ESP32 Expansion Board Destination
// Black wire -  Power,                    Shared Ground Rail,       Any 'G' or 'GND' pin
// Red wire ---  RFID Module,  3.3V,       Bottom-left '3.3V'        pin (or 'V'/'VCC' with JUMP on V-3V)
// Black wire -- GND,                      Shared Ground Rail / any 'G' pin
// ,             IRQ,                      Not Connected
// Green wire -- RST,                      D4  (Right-side 'S' column)
// Blue wire --- SDA (SS),                 D5  (Right-side 'S' column)
// Yellow wire - SCK,                      D18 (Right-side 'S' column)
// Orange wire - MISO,                     D19 (Right-side 'S' column)
// Purple wire - MOSI,                     D23 (Right-side 'S' column)
// Purple wire - Green LED,                Longer Leg (Anode),       D17 (Right-side 'S' column)
// ,                                       Shorter Leg (Cathode),    220Ω Resistor ➔ Shared Ground Rail
// Gray wire --- Red LED,                  Longer Leg (Anode),       D16 (Right-side 'S' column)
// ,             Shorter Leg (Cathode),    220Ω Resistor ➔           Shared Ground Rail
// Brown wire -- Piezo Buzzer, Longer Leg (+), D15                   (Right-side 'S' column)
// Black ------- Shorter Leg (-),          Shared Ground Rail
// Green wire -- Yellow LED                Longer Leg (+),           D21 (Right-side 'S' column)
// ,             Shorter Leg (Cathode),    220Ω Resistor ➔ Shared Ground Rail