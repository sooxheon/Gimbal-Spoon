# 온결 스푼 (Gimbal Spoon)

손잡이 센서로 손 기울기와 떨림을 재고, 두 서보로 스푼을 수평으로 유지하는 짐벌 스푼과 그 앱입니다.

- **수평 보정은 기기 기본 기능**입니다. 한 번 점검·저장해 두면 전원만 켜도 작동하고, 휴대폰은 필요 없습니다.
- **앱(이 저장소의 웹)** 은 식사 기록, 실시간 떨림, 주간 리포트, 민감도 설정을 맡습니다. 스푼 보드가 이 앱을 직접 보여줍니다.

## 폴더
| 위치 | 내용 | 수정 도구 |
|---|---|---|
| `index.html`, `style.css`, `app.js` | 팀 앱 화면 (기존 디자인) | VS Code |
| `device-link.js` | 팀 앱 ↔ 스푼 기기 연결 | VS Code |
| `assets/` | 아이콘, 글꼴(`fonts/Pretendard-subset.woff2` = 앱에 쓰인 글자만 담은 Pretendard) | |
| `test-page/` | 팀원용 기기 점검 페이지 (보드 주소 `/test`) | VS Code |
| `firmware/Easier_Eat_SG92R_Web/` | 보드 펌웨어 (.ino + .h 4개, 같은 폴더 유지) | Arduino IDE |
| `tools/build_web_files.py` | 웹 파일을 펌웨어에 넣을 `WebFiles.h`로 묶기 | 터미널 |
| `tools/subset_font.py` | 새 한글 문구를 넣었을 때 글꼴 다시 만들기 | 터미널 |
| `server.py` | 노트북 개발용 서버 (앱 + 보드 중계) | 터미널 |
| `demo_qr/` | 데모용 QR (Wi-Fi 연결, 앱 주소, 기기 없이 앱 둘러보기) | |
| `tests/` | 자동 검사 (보드에는 안 올라감) | |
| `HARDWARE_GUIDE_KO.md` | 배선·전원·제어 방식·API 자세한 설명 | |

## 1. 보드에 올리기 (Arduino IDE)
1. `firmware/Easier_Eat_SG92R_Web/Easier_Eat_SG92R_Web.ino`를 연다. `ControlMath.h`, `Tremor.h`, `WebFiles.h`가 탭으로 함께 보여야 한다.
2. 보드 매니저: `esp32 by Espressif Systems` 3.x. 보드 **ESP32C3 Dev Module**, USB CDC On Boot **Enabled**.
3. ✓(검증) → 업로드. 시리얼 모니터 115200에서 RESET 후 `[IMU] start: OK, SDA GPIO9 SCL GPIO8`을 확인한다.
   배선: 서보 1 → GPIO4, 서보 2 → GPIO3, 센서 SDA → GPIO9, SCL → GPIO8, VCC → 3.3, GND → G.
   **USB를 꽂을 때는 전원 스위치를 끈다**(승압 5V가 보드 5V 핀에 연결된 회로라 두 전원이 합쳐지지 않게).
4. `Sketch too big`이 나오면: Tools → Partition Scheme → **Huge APP (3MB No OTA/1MB SPIFFS)** 후 다시 업로드.

외부 라이브러리 설치는 필요 없다. 배선·전원은 `HARDWARE_GUIDE_KO.md` 참고.

## 2. 처음 한 번: 기기 점검 (팀원)
조립을 마친 뒤 한 번, 분해·재조립했을 때만 한다.
1. 휴대폰을 Wi-Fi `Team1_GimbalSpoon`(비밀번호 `Team1_2026`)에 연결하고 **http://192.168.4.1/test** 를 연다.
2. 페이지 순서대로: 서보 시험 → 두 서보 중앙에서 조립 → 축·바깥 축·방향 선택 후 적용 → 영점 → 20초 보정 시험으로 방향·서보 계수 확인.
3. **설정 저장 (자동 보정에 사용)** 을 누른다.
4. 점검 페이지를 닫으면 약 3초 뒤 자동 수평 보정이 시작된다. (점검 페이지가 열려 있는 동안은 일시정지)

## 3. 평소 사용 · 데모
- **전원을 켜면** 약 1초 뒤 수평 보정이 작동한다. 휴대폰이 없어도 된다.
- 1분 동안 움직임이 없으면 서보가 쉬고, 다시 들면 바로 재개한다.
- 스푼은 축마다 최대 약 ±75°, 초당 약 180°까지 보정한다. 그보다 크게 기울이면(손잡이 85° 초과, 기준에서 80° 초과) 잠시 멈췄다가 돌아오면 재개한다.
- **앱 보기:** 휴대폰을 `Team1_GimbalSpoon`에 연결하면 앱이 자동으로 뜬다. 안 뜨면 QR(`demo_qr/02_open_spoon.png`) 또는 http://192.168.4.1
- **기기 없이 앱 둘러보기:** QR(`demo_qr/03_app_online.png`) 또는 https://sooxheon.github.io/Gimbal-Spoon/ — 인터넷이 되는 곳에서 데모 값으로 화면을 본다. 실제 측정은 스푼 와이파이(01 → 02)로 한다.
  처음 한 번 GitHub 저장소 **Settings → Pages → Deploy from a branch → main / (root) → Save** 를 해 두어야 열린다.
- **식사 자동 기록:** 앱이 열려 있을 때 스푼을 들고 움직이면 측정이 자동으로 시작된다. 기록은 휴대폰에 저장된다. 시연 중에는 휴대폰 화면이 꺼지지 않게 한다.
- Wi-Fi 연결 기기는 1대로 제한된다. 노트북이 연결되어 있으면 휴대폰은 연결되지 않는다.
- 끄는 방법은 전원 스위치다.

## 4. 앱 화면을 고칠 때 (VS Code)
1. 노트북을 `Team1_GimbalSpoon` Wi-Fi에 연결하고, VS Code 터미널에서 `python server.py`
2. 브라우저 **http://127.0.0.1:8000** (앱), **http://127.0.0.1:8000/test/** (점검 페이지). 고친 뒤 새로고침하면 바로 보인다.
3. 보드에 반영하려면:
   ```powershell
   python tools/build_web_files.py
   ```
   그다음 Arduino IDE로 펌웨어를 다시 업로드한다. **휴대폰으로 192.168.4.1을 열어 바뀐 화면을 확인**한다.
4. 새 한글 문구를 추가했다면 build 전에 글꼴도 다시 만든다(처음 한 번 `python -m pip install fonttools brotli`):
   ```powershell
   python tools/subset_font.py
   ```
   안 하면 새 글자만 휴대폰 기본 글꼴로 보인다. build 스크립트가 빠진 글자를 알려준다.
5. 보드 안에는 인터넷이 없다. CDN 글꼴·라이브러리·외부 이미지를 쓰지 말고 파일을 `assets/`에 넣는다(build 스크립트가 경고함). 큰 사진·영상은 보드 메모리에 들어가지 않는다.

보드 없이 `index.html`을 열거나 일반 웹 호스팅에 올리면 기존 데모 동작(가짜 측정값)으로 보인다.

## 앱과 기기가 연결되는 방식 (`device-link.js`)
- 0.5초마다 보드 상태를 읽어 실시간 떨림(Hz, g), 연결 상태, 펌웨어 버전, 수평 보정 상태(설정 → 기기 관리)를 앱에 표시한다.
- 식사 자동 기록: 보드가 “스푼을 들고 움직이는 중”이라고 알리면 측정을 시작한다. 측정을 끝낸 뒤에는 스푼을 한 번 내려놓아야 다시 자동 시작한다.
- 민감도: 높음 / 보통 / 낮음 → 보드 반응 임계값 **0.3° / 0.8° / 2.0°**. 바꾸면 보드에도 저장된다. 높을수록 작은 기울기도 바로잡지만 서보가 자주 움직인다.
- `app.js` 수정은 세 군데뿐이다: 기기 연결 시 가짜 측정값 끄기, 평균 주파수에서 0Hz 제외, 기기 관리에 ‘수평 보정’ 줄 추가. 리포트의 예시 값은 `CONFIG.DEMO_MODE`가 그대로 결정한다.

## 알아둘 점
- **배터리 82%는 임시 값**이다(측정 회로 없음). 발표 때 측정값이라고 소개하지 않는다.
- **떨림 값은 의학적으로 검증되지 않은** 기록·표시용 값이다.
- 수평 보정은 손잡이를 천천히 기울일 때 수평을 유지하는 수준이다. 빠른 손떨림을 상쇄하는 단계는 아니다.

## 확인한 것 / 못 한 것
- 수평 보정·떨림 계산 단위 테스트, 펌웨어 PC 시뮬레이션 41개 항목, Arduino IDE 방식 컴파일 검사, 개발 서버 테스트 9개, 실제 브라우저로 보드가 주는 그대로의 앱·점검 페이지 확인(글꼴, 자동 기록, 민감도 전달, 외부 요청 없음)을 통과했다. 자세한 내용은 `HARDWARE_GUIDE_KO.md`.
- **실제 ESP32 보드 컴파일·업로드·기구 동작은 아직 확인하지 못했다.** 오류가 나면 메시지를 그대로 공유한다.

자동 검사 실행(선택, 저장소 폴더에서):
```powershell
python -m unittest discover -s tests -v
g++ -std=c++17 -I firmware/Easier_Eat_SG92R_Web tests/test_control_math.cpp -o t && ./t
g++ -std=c++17 -I firmware/Easier_Eat_SG92R_Web tests/test_tremor.cpp -o t && ./t
g++ -std=c++17 -I tests/host_sim/stubs -I firmware/Easier_Eat_SG92R_Web tests/host_sim/test_firmware_sim.cpp -o sim && ./sim
```

글꼴: Pretendard, SIL Open Font License 1.1 (`assets/Pretendard-LICENSE.txt`).
