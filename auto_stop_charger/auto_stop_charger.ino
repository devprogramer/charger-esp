#include <Wire.h> 
#include <LiquidCrystal_I2C.h>

#include "lib/GyverEncoder.h"

const int PIN_BAT1 = A0;      
const int PIN_BAT2 = A2;      
const int PIN_CONTROL = 4;    

// Коефіцієнти дільників
//const float RATIO_A0 = (18.0 + 47.0) / 18.0; 
const float RATIO_A0 = 3.5820;
const float RATIO_A1 = (5.1 + 51.0) / 5.1; 

// const float RATIO_A1 = 6.0718;

// Точна опорна напруга вашої Arduino
const float V_REF = 5.12; 

// --- ПОРОГИ НАПРУГИ ДЛЯ LiFePO4 ---
const float CHARGE_DONE_VOLTAGE = 14.6; 
const float MIN_VOLTAGE = 13.1;         

// --- НАЛАШТУВАННЯ ТАЙМЕРА БАЛАНСУВАННЯ ---
const unsigned long BALANCE_TIME = 10UL * 60UL * 1000UL; // 10 хвилин

// Змінні стану програми
bool charging = true;             
bool timerStarted = false;        
unsigned long balanceStartTime = 0; 

// «Пташечки» пам'яті для кожного акумулятора
bool bat1_was_full = false;
bool bat2_was_full = false;

// ВИПРАВЛЕНО: Адреса змінена на 0x27 відповідно до сканування заліза
LiquidCrystal_I2C lcd(0x27, 16, 2); 

void setup() {
  pinMode(PIN_CONTROL, OUTPUT);
  digitalWrite(PIN_CONTROL, HIGH);
  
  // ВИПРАВЛЕНО: Правильний запуск дисплея для вашої бібліотеки
  lcd.begin(16, 2);
  lcd.backlight();
  lcd.clear();
  
  lcd.setCursor(0, 0);
  lcd.print("System Start...");
  delay(1500);
  lcd.clear();
}

void loop() {
  int rawA0 = analogRead(PIN_BAT1);
  int rawA1 = analogRead(PIN_BAT2);
  
  float voltageA0 = (rawA0 * V_REF / 1024.0) * RATIO_A0;
  float voltageA1 = (rawA1 * V_REF / 1024.0) * RATIO_A1;
  
  float bat1 = voltageA0;             
  float bat2 = voltageA1 - voltageA0; 
  float total = voltageA1;            
  
  if (bat2 < 0) bat2 = 0;

  // --- ЛОГІКА З ФІКСАЦІЄЮ ЗАРЯДУ ---
  if (charging) {
    if (bat1 >= CHARGE_DONE_VOLTAGE) {
      bat1_was_full = true;
    }
    
    if (bat2 >= CHARGE_DONE_VOLTAGE) {
      bat2_was_full = true;
    }

    if (bat1_was_full && bat2_was_full && !timerStarted) {
      balanceStartTime = millis(); 
      timerStarted = true;         
    }

    if (timerStarted && (millis() - balanceStartTime >= BALANCE_TIME)) {
      digitalWrite(PIN_CONTROL, LOW); 
      charging = false;
      timerStarted = false;
    }
  } 
  else {
    if (bat1 <= MIN_VOLTAGE || bat2 <= MIN_VOLTAGE) {
      bat1_was_full = false;
      bat2_was_full = false;
      digitalWrite(PIN_CONTROL, HIGH); 
      charging = true;
    }
  }

  // --- ВИВЕДЕННЯ ІНФОРМАЦІЇ НА ДИСПЛЕЙ ---
  lcd.setCursor(0, 0);
  lcd.print("B1:");
  lcd.print(bat1, 1); 
  lcd.print(bat1_was_full ? "F " : "V "); 
  
  lcd.setCursor(8, 0);
  lcd.print("B2:");
  lcd.print(bat2, 1); 
  lcd.print(bat2_was_full ? "F " : "V ");
  
  lcd.setCursor(0, 1);
  if (timerStarted) {
    unsigned long passed = millis() - balanceStartTime;
    unsigned long remainingSeconds = (BALANCE_TIME - passed) / 1000;
    int remMin = remainingSeconds / 60;
    int remSec = remainingSeconds % 60;
    
    lcd.print("Bal: ");
    lcd.print(remMin);
    lcd.print("m");
    if (remSec < 10) lcd.print("0"); 
    lcd.print(remSec);
    // ВИПРАВЛЕНО: Додано додаткові пробіли наприкінці рядка для очищення старого тексту
    lcd.print("s        "); 
  } 
  else if (charging) {
    lcd.print("T:");
    lcd.print(total, 2);
    lcd.print("V  [CHRG]  "); // Пробіли для затирання тексту балансування
  } 
  else {
    lcd.print("T:");
    lcd.print(total, 2);
    lcd.print("V  [FULL]  "); // Пробіли для затирання тексту балансування
  }
  
  delay(500); 
}
