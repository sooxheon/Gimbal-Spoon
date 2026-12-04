# Optional regeneration: python -m pip install "qrcode[pil]"
from pathlib import Path
import qrcode
root=Path(__file__).resolve().parents[1]
out=root/'demo_qr';out.mkdir(exist_ok=True)
for name,payload in [('01_join_wifi.png','WIFI:T:WPA;S:EasierEat-Test;P:spoon2026;;'),
                     ('02_open_spoon.png','http://192.168.4.1')]:
    qr=qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M,box_size=14,border=4)
    qr.add_data(payload);qr.make(fit=True);qr.make_image(fill_color='black',back_color='white').save(out/name)
print('QR images generated in demo_qr/')
