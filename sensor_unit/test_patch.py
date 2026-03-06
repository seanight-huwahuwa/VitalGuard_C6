import re

with open('/Users/macmini/Projects/esp32c6/sensor_unit/src/main.cpp', 'r') as f:
    content = f.read()

# Look for WiFi.disconnect(true, true);
if "WiFi.disconnect(true, true);" in content:
    print("Found WiFi.disconnect in sensor_unit")
