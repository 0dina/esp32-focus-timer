# ESP32 Focus Timer

IR 센서로 착석 여부를 확인하고, 조도센서로 책상 밝기를 읽어 집중 시간을 누적하는 장치이다. 버튼 하나로 시작과 종료를 조작하며, 자리를 비우거나 주변이 어두워지면 자동으로 일시정지한다.

**제출본 구성:** 최종 펌웨어, Wokwi 배선도, 부품 및 핀 설명, 빌드 도구 설정, 제작 보고서와 검증 기록.

![Focus Timer 배선도](docs/images/wiring.png)

## 파일 안내

| 경로 | 내용 |
|---|---|
| [focus_tracker/focus_tracker.ino](focus_tracker/focus_tracker.ino) | 최종 Arduino 소스 |
| [diagram.json](diagram.json) | Wokwi 배선도 |
| [docs/HARDWARE.md](docs/HARDWARE.md) | 부품, 실제 배선, 시뮬레이터 차이 |
| [docs/VALIDATION.md](docs/VALIDATION.md) | 빌드 및 실물 확인 결과 |
| [docs/report.docx](docs/report.docx) | 한국어 제작 보고서 |
| [project.json](project.json) | 보드 및 의존성 버전 |
| [tools/esp32.ps1](tools/esp32.ps1) | 설치, 빌드, 업로드, 모니터 명령 |

## 주요 동작

| 상태 | 조건 | LED |
|---|---|---|
| READY | 세션 시작 전 또는 종료 후 | 모두 꺼짐 |
| STUDY | 세션 진행, 집중 시간 누적 | GPIO18 빨강 |
| PAUSED LIGHT | 어두움이 2초 넘게 지속 | GPIO19 파랑 |
| PAUSED AWAY | 미착석이 5초 넘게 지속 | GPIO23 노랑 |

- 버튼을 누르면 세션이 시작되고, 진행 또는 일시정지 중 다시 누르면 종료된다.
- 자리 비움으로 정지한 경우 착석이 0.4초 넘게 지속되면 재개한다. 어두움으로 정지한 경우 밝음이 0.5초 넘게 지속되면 재개한다.
- 종료 시 세션 시간과 일시정지 횟수를 4초간 표시한다.
- `TODAY`는 부팅 후 종료한 세션의 누적값이다. 날짜를 판별하거나 전원 종료 후 기록을 보관하지 않는다.
- 부저 출력 코드는 활성화되어 있고 시작, 정지, 재개, 종료에 서로 다른 패턴을 사용한다. 무음은 `USE_BUZZER=0`으로 설정한다.
- 기본값 `USE_MQTT=0`에서는 Wi-Fi와 MQTT를 사용하지 않는다. 예제의 `YOUR_SSID`, `YOUR_PASS`는 실제 인증 정보가 아니다.

## 핀 연결

| 부품 | ESP32 핀 | 연결 |
|---|---|---|
| OLED SDA / SCL | GPIO21 / GPIO22 | VCC 3.3 V, 공통 GND |
| HW-201 계열 IR OUT | GPIO25 | 감지 LOW, VCC 3.3 V |
| 조도센서 AO | GPIO34 | VCC 3.3 V, DO 미사용 |
| START/STOP 버튼 | GPIO32 | 반대편 GND, 내부 풀업 |
| 빨강 LED | GPIO18 | GPIO → 1 kΩ → 애노드(+), 캐소드(−) → GND |
| 파랑 LED | GPIO19 | 동일한 직렬저항 및 GND 구성 |
| 노랑 LED | GPIO23 | 동일한 직렬저항 및 GND 구성 |
| 부저 제어 | GPIO27 | 회로도는 피에조 부저 +, −는 GND |

## 빌드 및 실행

검증 환경은 **Arduino CLI 1.6.0, ESP32 Arduino 코어 3.3.12**, 보드 식별자는 `esp32:esp32:esp32`이다. 라이브러리 버전은 [project.json](project.json)에 고정하였다. PlatformIO는 필요하지 않다.

### Windows와 VS Code

1. [Arduino CLI](https://docs.arduino.cc/arduino-cli/installation/)를 설치하고 `arduino-cli version`이 실행되도록 PATH에 추가한다.
2. 이 저장소의 루트 폴더를 VS Code에서 연다.
3. **터미널 → 작업 실행 → ESP32: Setup**으로 보드 패키지와 라이브러리를 설치한다. 최초 설치 시 인터넷 연결이 필요하다.
4. **Ctrl+Shift+B** 또는 **ESP32: Build**로 컴파일한다.
5. 보드 본체 USB를 연결한 뒤 **ESP32: Ports**로 포트를 확인한다.
6. **ESP32: Upload**를 실행하고 실제 포트를 입력한다. Upload는 빌드를 먼저 수행한다.
7. **ESP32: Monitor**에서 115200 baud 출력을 확인한다. 업로드 전에는 시리얼 모니터를 종료한다.

PowerShell에서도 같은 작업을 실행할 수 있다.

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\esp32.ps1 -Action Setup
powershell -ExecutionPolicy Bypass -File .\tools\esp32.ps1 -Action Build
powershell -ExecutionPolicy Bypass -File .\tools\esp32.ps1 -Action Ports
powershell -ExecutionPolicy Bypass -File .\tools\esp32.ps1 -Action Upload -Port COM5
powershell -ExecutionPolicy Bypass -File .\tools\esp32.ps1 -Action Monitor -Port COM5
```

`COM5`는 예시이며 PC에 따라 다르다. CLI가 PATH에 없으면 각 명령에 `-CliPath "Arduino CLI 실행 파일 경로"`를 추가한다. 기존 Arduino 설정을 사용할 때는 `-ConfigPath "설정 파일 경로"`를 지정할 수 있다. 저장소에는 개인 PC의 절대 경로나 설치된 컴파일러를 포함하지 않았다.

### Arduino IDE 및 다른 운영체제

Arduino IDE에서 ESP32 보드 패키지 3.3.12와 위 라이브러리 버전을 설치하고, 아래에 표시한 `.ino`를 연다. 보드는 **ESP32 Dev Module**, 시리얼 통신 속도는 **115200**으로 선택한다. macOS/Linux에서는 Arduino CLI의 `core install`, `lib install`, `compile`, `upload`를 사용할 수 있다. Windows 외 환경은 이번 제출 검증 범위에 포함하지 않았다.


열 파일: **`focus_tracker/focus_tracker.ino`**. 라이브러리는 Adafruit BusIO 1.17.4, Adafruit GFX Library 2.0.0, Adafruit SSD1306 2.5.18이다. MQTT를 켜는 경우 PubSubClient 2.8을 사용하며 Setup 작업은 이 선택 의존성도 설치한다.

## Wokwi 사용

VS Code에서 Wokwi 확장을 사용하는 경우 먼저 빌드한 후 **Wokwi: Start Simulator**를 실행한다. `wokwi.toml`은 `build/focus_tracker.ino.bin`과 `.elf`를 참조한다. 확장의 계정 및 이용 설정은 Wokwi 안내를 따른다.

웹 편집기에서는 ESP32 프로젝트에 `.ino`, `diagram.json`, `libraries.txt`를 넣는다. **실물 IR 센서를 대신한 두 번째 조도센서의 DO가 GPIO25에 연결되어 있다.** 해당 가상 센서를 밝게 하면 감지(착석), 어둡게 하면 미감지(자리 비움)를 모사한다. GPIO34에 연결된 첫 번째 조도센서가 실제 밝기 입력이다. 버튼 단축키는 `S`이다.

## 설정과 확인 범위

- 조도 기준: 밝음 `1200` 미만, 어두움 `1600` 초과. 코드가 표시하는 mV는 `ADC × 3300 / 4095`의 근사값이며 실제 보정 전압이나 lux가 아니다.
- 자동 재개는 각 일시정지 원인별 조건을 확인한다. 착석과 밝음을 동시에 확인하도록 바꾼 구현은 아니다.
- 반복문 지연이 200 ms를 넘으면 시간 증가량을 200 ms로 제한하므로 장시간 계시 정확도를 보증하지 않는다.
- 시뮬레이터의 IR 대체 입력과 실물 센서 감지 범위는 구분해야 한다.
- [검증 기록](docs/VALIDATION.md)에 현재 제출본의 빌드 결과와 기존 실물 확인 범위를 정리하였다.
