# AI-Based Road Accident Alert System with Driver Drowsiness Detection

A low-cost IoT prototype that detects road accidents, sends the location to emergency contacts on Telegram, and warns a drowsy driver.

![Prototype](images/prototype.jpeg)

## Features
- Crash detection using motion and GPS speed, designed around a Random Forest classifier
- 5-second countdown with a Cancel button, plus a manual SOS button
- Telegram alerts with a Google Maps link, saved and retried if the network drops
- Drowsiness detection from eye closure, yawning and head nodding
- Fatigue alert after 3 warnings in 10 minutes

![Telegram alerts](images/telegram-alerts.jpeg)

## Hardware
ESP32 DevKit, MPU6050, NEO-6M GPS, passive buzzer, 3 LEDs, 2 push buttons, Li-ion battery with T6845-C module, laptop with webcam.

## Software
Arduino (C++), TinyGPSPlus, LittleFS, FreeRTOS, Python, OpenCV, MediaPipe, pyserial, scikit-learn, Telegram Bot API.

## How to run
1. Put your WiFi and bot details in `secrets.h` locally. Do not commit them.
2. Set the pin numbers in `accident_alert.ino` and upload it to the ESP32.
3. Run `pip install opencv-python mediapipe==0.10.14 pyserial`
4. Run `python drowsiness/drowsiness_detector.py COM5` with your port.

## About the code
The code here is a reference implementation written from the project report with AI assistance. It may differ from the build used in the demo. The crash check is a threshold placeholder; the trained model is not included.

## Limitations
Alerts need WiFi or a phone hotspot, drowsiness detection needs a laptop and good lighting, and this is a prototype that has not been validated for real vehicles.

## My contribution
_Write 2 or 3 lines on the parts you worked on._
