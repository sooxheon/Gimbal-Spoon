"""Make the demo QR codes in demo_qr/ (no pip install needed).

    python tools/generate_qr.py
Change SSID / PASSWORD here if you change AP_SSID / AP_PASS in the firmware.
"""
import sys
from pathlib import Path

SSID = 'Team1_GimbalSpoon'
PASSWORD = 'Team1_2026'
APP_URL = 'http://192.168.4.1'
# App without the spoon (internet, demo values). GitHub repo -> Settings -> Pages -> main / (root).
ONLINE_URL = 'https://sooxheon.github.io/Gimbal-Spoon/'

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import qrmini  # noqa: E402  (small QR encoder in this folder; needs Pillow)

out = root / 'demo_qr'
out.mkdir(exist_ok=True)
qrmini.save_png(f'WIFI:T:WPA;S:{SSID};P:{PASSWORD};;', out / '01_join_wifi.png')
qrmini.save_png(APP_URL, out / '02_open_spoon.png')
qrmini.save_png(ONLINE_URL, out / '03_app_online.png')
print('QR images generated in demo_qr/')
