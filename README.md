# IoT-Based Automatic Plant Watering Management System

An ESP32-based system that monitors soil moisture and water level and waters plants automatically. It can be monitored and controlled from a web dashboard and from the Blynk app.

## Features
- Real-time soil moisture and water level readings
- Auto mode: the pump turns on when the soil is dry
- Manual mode: a button to supply water on demand
- Web dashboard served by the ESP32 over WiFi
- Blynk dashboard for remote monitoring and control

## Hardware Used
- ESP32 development board (DOIT ESP32 DevKit V1)
- Soil moisture sensor
- Water level sensor
- 1-channel 5V relay module
- 6V water pump with tube
- 2 x 18650 Li-ion batteries
- Jumper wires

## Software Used
- Arduino IDE
- HTML / CSS / JavaScript (web dashboard)
- Blynk IoT platform

## Pin Connections
| Component | ESP32 Pin |
|---|---|
| Soil moisture sensor | D35 |
| Water level sensor | D34 |
| Relay module | GPIO18 |

## Dashboards

### Web Dashboard
![Web dashboard](images/1.png)

### Blynk Dashboard
![Blynk dashboard](images/2.png)


## How to Run
1. Open `Chemistry_project.ino` in Arduino IDE.
2. Select **DOIT ESP32 DEVKIT V1** as the board and choose your COM port.
3. Enter your own WiFi name, password, and Blynk token in the code (do not share them publicly).
4. Upload the code to the ESP32.
5. Connect to the same WiFi and open the ESP32's IP address in a browser to see the web dashboard.

## Limitations
- Runs on batteries; a mains power supply was not added due to time constraints.


## Department
Department of Chemistry
