# VMS 개발 가이드

마지막 검토: 2026‑09‑06.

## 1. 개발 환경

### 1.1 도구 체인

| 구성요소 | 버전 (검증됨) |
|----------|---------------|
| OS | Windows 10/11 64‑bit |
| MSYS2 MinGW64 GCC | 15.2 |
| Qt6 | 6.10 |
| FFmpeg | 8.0.1 (`avcodec-62`, `avformat-62`, `avutil-60`, `swscale-9`, `swresample-6`) |
| CMake | 3.21+ |
| SQLite | 3.x (Qt SQL 드라이버 경유) |

### 1.2 설치

MSYS2 MinGW64 셸에서:

```bash
pacman -Syu
pacman -S mingw-w64-x86_64-{gcc,cmake,ninja,qt6-base,qt6-tools,qt6-translations,qt6-httpserver,qt6-websockets,ffmpeg,sqlite3}
```

FFmpeg는 `pkg-config`로 찾는다. MinGW64 셸이 아니면 `PKG_CONFIG_PATH`에 `C:/msys64/mingw64/lib/pkgconfig`가 있어야 한다.

### 1.3 IDE

- VS Code: C/C++, CMake Tools 확장. 키트는 MSYS2 MinGW64 GCC.
- Qt Creator: Kit = MinGW 64‑bit, CMake = MSYS2 cmake.

## 2. 빌드

```bash
cd d:/Projects/VMS

# Debug (저장소의 build/는 이 설정으로 생성됨)
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j4

# Release
cmake -S . -B build-release -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j4

# Ninja (더 빠름)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build
```

Analyzer(AI 분석 서비스)는 CMake 빌드 밖의 파이썬 파일이다. Ollama가 있는 PC에서: `ollama pull gemma3:12b` → `py analyzer/analyzer_service.py --port 8700 --model gemma3:12b --verbose` → VMS의 시스템 설정 > AI 분석에 `http://127.0.0.1:8700`. Ollama 없이 흐름만 볼 때는 `py tools/fake_ollama.py --port 11434`를 먼저 띄우거나(Analyzer까지 시험), `py tools/fake_analyzer.py --port 8700`만 띄운다(엔진만 시험). 모델이나 프롬프트를 바꿨을 때는 VMS 없이 `py tools/analyzer_eval.py --url http://127.0.0.1:8700 --images "<캡처 폴더>" --limit 40 --out report.html`로 그림 40장과 기본 질문 11개를 보내 보고서(상자를 그린 그림, 한 장의 시간, 질문 해석)를 만든다. `--labels <json>`으로 정답을 주면 맞은 비율도 나온다(모양은 파일 맨 위).

실행: `./build/VMS.exe` (전체), `./build/device_manager.exe` (장치 관리만), `./build/system_settings.exe` (시스템 설정만. `--no-login` 으로 로그인 생략, `--page 2` 처럼 처음 보일 페이지 지정), `./build/vms_engine.exe` (엔진: 녹화와 카메라 이벤트. VMS.exe 와 함께 실행 가능). 엔진을 짧게 시험하려면 `./build/vms_engine.exe --storage D:/rec --segment 20 --duration 60 --camera <이름>`, 끝낼 때는 Ctrl+C. VMS.exe 의 로그는 `%APPDATA%/VMS/VMS/vms_debug.log`에 쓰인다. 빌드는 `-Wall -Wextra`에서 경고 0을 유지한다.

화면을 눌러 보지 않고 확인하기: `./build/VMS.exe --engine <주소> --playback <카메라>@<ISO 시각> --screenshot shot.png --screenshot-delay 6` 은 창을 띄우고 6초 뒤 창 그림을 PNG로 저장한 다음 끝난다(`--live <카메라>`와도 함께 쓸 수 있다).

웹 화면: `frontend/`에서 `npm install` 뒤 `npm run build`를 하면 `frontend/dist`가 생기고, 다음 CMake 빌드가 그것을 `build/web/`으로 복사한다. 엔진을 띄우고 브라우저에서 `http://127.0.0.1:8600/`을 연다. 화면을 고치는 동안에는 `npm run dev`(포트 5173, `/api`는 엔진으로 넘겨줌)를 쓴다. 엔진은 `--web-dir <폴더>`로 다른 폴더를, `--web-dir none`으로 끄기를 받는다.

HTTPS로 열기(다른 PC의 브라우저에서 영상을 보려면 필요하다): 엔진에 `--tls-cert`와 `--tls-key`를 주면 HTTP 포트는 그대로 두고 `--tls-port`(기본 8643)에 HTTPS/WSS를 하나 더 연다. 시험용 자체 서명 인증서는 MSYS2 셸에서 이렇게 만든다(`subjectAltName`에 브라우저가 접속할 주소를 넣는다).

```bash
MSYS2_ARG_CONV_EXCL='*' openssl req -x509 -newkey rsa:2048 -nodes -days 365 \
    -keyout key.pem -out cert.pem -subj "/CN=vms-engine" \
    -addext "subjectAltName=IP:127.0.0.1,IP:192.168.0.10,DNS:localhost"
./build/vms_engine.exe --tls-cert cert.pem --tls-key key.pem          # https://127.0.0.1:8643/
curl --cacert cert.pem https://127.0.0.1:8643/api/v1/system/info      # 확인
```

키가 든 `.pfx`/`.p12` 하나만 줘도 된다(암호는 환경 변수 `VMS_TLS_KEY_PASSWORD`). 자체 서명 인증서는 브라우저가 경고를 띄운다. 인증서나 키가 잘못되면 로그에 이유가 남고 HTTPS만 꺼진다.

테스트 스위트와 린터는 없다. 검증은 빌드 → 실행 → 로그 확인이다.

## 3. 프로젝트 구조

```
VMS/
├── CMakeLists.txt
├── CLAUDE.md                # AI 코딩 도구용 요약
├── README.md
├── deploy.bat               # Release 빌드 → deploy/ 폴더 생성
├── cam_device_manager.bat   # Camera/ Python 도구 실행
├── doc/                     # 이 문서들 (doc/README.md가 목차)
├── libs/                    # 모듈(정적 라이브러리). 폴더마다 CMakeLists.txt
│   ├── common/              # vms_common: installAppLog (로그 핸들러), AppSettings (settings.ini), installAppLanguage
│   ├── device/              # vms_device: DeviceRegistry, Database, CameraInfo, OnvifClient,
│   │                        # DeviceDiscovery, local_interfaces. FFmpeg·Widgets 의존 금지
│   ├── stream/              # vms_stream: StreamManager, StreamReceiver, StreamHealthChecker,
│   │                        # (PlaybackController, VideoDecoder 는 삭제됨)
│   ├── event/               # vms_event: OnvifMetadataParser (메타데이터 트랙 → CameraEvent)
│   ├── record/              # vms_record: RecordManager, RecordSession, SegmentWriter. Qt Gui 의존 금지
│   ├── ui_common/           # vms_ui_common: VideoWidget, applyDarkTheme
│   ├── device_ui/           # vms_device_ui: DeviceManageWidget, AddCameraDialog, NetworkSettingsDialog
│   └── settings_ui/         # vms_settings_ui: SystemSettingsWidget, 설정 페이지들, UserEditDialog, LoginDialog
├── apps/                    # 실행 파일
│   ├── vms/                 # VMS.exe: main, MainWindow, VideoGrid, CameraTree, PlaybackView,
│   │                        # TimelineWidget, PtzControl(미연결)
│   ├── engine/              # vms_engine.exe: 화면 없는 엔진. 녹화 + 카메라 이벤트 저장
│   ├── device_manager/      # device_manager.exe: 장치 관리 화면 단독 실행
│   └── system_settings/     # system_settings.exe: 시스템 설정 화면 단독 실행
├── resources/               # resources.qrc, images/logo.png
├── Camera/                  # 별도 PyQt5 도구: 특정 벤더 HTTP JSON API(/api/v1/...) 설정 도구. CMake 빌드와 무관
├── OnViF/discovery.py       # WS-Discovery 실험 스크립트
├── python-3.8.10-embed-amd64/  # Camera/ 도구용 임베디드 파이썬 (git 제외)
└── __rapidvms/              # 참고용 원본 (git 제외, AGPL). 코드 복사 금지
```

## 4. 코딩 규칙

### 4.1 네이밍

| 항목 | 규칙 | 예 |
|------|------|----|
| 클래스 | PascalCase | `DeviceRegistry` |
| 함수 | camelCase | `startStream()` |
| 슬롯 | `onXxx()` | `onCameraAdded()` |
| 멤버 변수 | `m_camelCase` | `m_cameras` |
| 상수 | UPPER_SNAKE | `MAX_RETRIES` |
| 파일 | snake_case | `device_registry.cpp` |

### 4.2 헤더

`#ifndef DEVICE_REGISTRY_H` 스타일 가드. `#pragma once`는 쓰지 않는다. FFmpeg 헤더는 반드시 `extern "C" { }`로 감싼다.

인클루드 경로는 평평하다. 각 라이브러리가 자기 폴더를 PUBLIC include 경로로 내보내므로, 그 라이브러리를 링크한 타깃에서는 `#include "device_registry.h"`처럼 파일 이름만 쓴다. 링크하지 않은 모듈의 헤더는 보이지 않는다(예: `libs/device` 에서 `stream_receiver.h` 를 include 하면 빌드가 깨진다. 의도된 경계다).

시그널/슬롯 인자로 쓰는 타입은 헤더에서 전방 선언하지 말고 정의된 헤더를 include 한다. moc 이 생성한 코드는 라이브러리마다 따로 컴파일되므로 불완전 타입이면 빌드가 실패한다.

### 4.3 새 파일 추가

파일이 속한 모듈의 `CMakeLists.txt`(`libs/<모듈>/` 또는 `apps/<앱>/`)에 **헤더까지** 추가한다. AUTOMOC이 `Q_OBJECT` 헤더를 찾으려면 목록에 있어야 한다.

새 모듈은 `libs/<이름>/CMakeLists.txt`에 `add_library(vms_<이름> STATIC ...)`로 만들고 최상위 `CMakeLists.txt`에 `add_subdirectory`를 추가한다. 그 모듈만 띄우는 실행 파일은 `apps/<이름>/`에 `main.cpp` 하나로 둔다(`apps/device_manager` 참고).

### 4.4 Qt 시그널/슬롯

```cpp
signals:
    void cameraAdded(const QString& id);
private slots:
    void onCameraAdded(const QString& id);

connect(m_deviceRegistry, &DeviceRegistry::cameraAdded,
        this, &MainWindow::onCameraAdded);
```

스레드를 넘는 시그널은 값 타입(`VideoFrame`, `StreamStats`)만 실어 보낸다. 복사 가능한 구조체면 별도 등록 없이 큐드 커넥션이 된다. 원시 포인터를 스레드 너머로 보내지 않는다.

### 4.5 메모리

- Qt 객체는 부모‑자식으로 관리. `MainWindow`의 `DeviceRegistry`, `StreamManager`, `OnvifClient`는 `unique_ptr`이면서 부모도 `this`다(먼저 `unique_ptr`이 지우고, 지워진 자식은 부모 목록에서 빠지므로 이중 해제는 없다).
- FFmpeg 컨텍스트를 가진 클래스는 `cleanup()`을 두고 소멸자와 재오픈 시 호출한다.
- `QObject`를 다른 객체가 참조 중일 때 지우려면 `deleteLater()`를 쓰고, 참조하는 쪽은 `QPointer`나 `destroyed` 시그널로 방어한다(known‑issues 1의 교훈).

### 4.6 로깅

`qDebug/qWarning/qCritical`만 쓴다. `installAppLog()`(libs/common)가 설치한 핸들러가 stderr와 `%APPDATA%/VMS/VMS/vms_debug.log`(device_manager.exe 는 `device_manager_debug.log`)로 보내며 뮤텍스로 직렬화되어 있어 워커 스레드에서 불러도 된다. 비밀번호가 포함된 URL이나 SOAP 본문을 로그에 남기지 않는다.

### 4.7 번역 (i18n)

지원 언어는 영어, 한국어, 중국어 간체다. 화면 글은 키/값 JSON 으로 관리한다(Qt Linguist 의 `.ts`/`.qm`은 쓰지 않는다).

- 언어마다 파일 하나: `translations/en.json`, `ko.json`, `zh.json`. 세 파일은 같은 키를 갖고 값만 다르다. `en.json`이 기준(모든 키)이다.

```json
{ "main_window": { "playback": "Playback", "camera_added": "Camera added: %1" } }
```

- 소스에는 글 대신 키를 쓴다: `tr("main_window.playback")`. 키는 `그룹.이름`이고 그룹은 보통 클래스 이름의 snake_case, 여러 화면이 같이 쓰는 글은 `common`, `main.cpp`의 글은 `app`이다. `QObject`가 아닌 곳에서는 `QObject::tr`. 값이 들어가는 자리는 문자열을 이어 붙이지 말고 값에 `%1`을 쓴다(언어마다 어순이 다르다).
- 글을 추가할 때: 키를 정해 `tr("그룹.이름")`을 쓰고 **세 JSON 모두**에 값을 넣은 뒤 빌드한다. 별도 추출 단계는 없다.
- 키가 빠졌을 때: 선택한 언어에 없으면 영어 값이 나오고 시작 로그에 `Language: ko has no value for key ...` 경고가 남는다. `en.json`에도 없으면 화면에 키 자체(`main_window.playback`)가 보인다.
- JSON 은 실행 파일에 리소스(`:/i18n/`)로 내장된다(`libs/common/CMakeLists.txt`). 빌드는 `build/translations/`로도 복사하며, `<실행 폴더>/translations/<언어>.json`이 있으면 그 값이 내장 값보다 우선한다. 문구만 고칠 때는 그 파일을 고치고 프로그램을 다시 시작하면 된다.
- 읽는 코드는 `installAppLanguage()`(libs/common/app_language.cpp)다. `QTranslator`를 상속한 번역기가 `tr()`의 키를 JSON 값으로 바꾼다. 언어는 Sys. Settings > General 에서 고르고 다시 시작한다. 손으로 시험하려면 `settings.ini`의 `[app]`에 `language=zh`(또는 `ko`, `en`, `system`).
- OK/Cancel 같은 Qt 표준 버튼은 Qt 가 제공하는 `qtbase_ko.qm`, `qtbase_zh_CN.qm`으로 번역된다(pacman `qt6-translations`).
- 언어를 추가하려면: `translations/<코드>.json`, 최상위 `CMakeLists.txt`의 `VMS_LANGUAGE_FILES`와 `libs/common/CMakeLists.txt`의 리소스 목록, `app_language.cpp`의 `resolveLanguageCode`·`localeFor`, `AppSettings::language()`가 받는 코드, `GeneralSettingsPage`의 콤보, `deploy.bat`의 `qtbase_*.qm` 목록.

## 5. FFmpeg 패턴

### 5.1 RTSP 열기 (FFmpeg 8 옵션명)

```cpp
AVDictionary* options = nullptr;
av_dict_set(&options, "rtsp_transport", "tcp", 0);
av_dict_set(&options, "timeout", "5000000", 0);   // µs. FFmpeg 5+에서 stimeout 대신
av_dict_set(&options, "max_delay", "100000", 0);
int ret = avformat_open_input(&fmt, url, nullptr, &options);
av_dict_free(&options);   // 소비되지 않은 옵션이 남아 있으면 이름이 틀린 것
```

옵션명이 맞는지는 `ffmpeg -h demuxer=rtsp`로 확인한다.

### 5.2 블로킹 읽기 중단

```cpp
static int interruptCb(void* ctx) {
    return static_cast<StreamReceiver*>(ctx)->shouldStop() ? 1 : 0;
}
fmt->interrupt_callback.callback = interruptCb;
fmt->interrupt_callback.opaque = this;
```

`avformat_open_input` 전에 설정한다. 이것이 있으면 `QThread::terminate()`가 필요 없다.

### 5.3 디코드

```cpp
avcodec_send_packet(codecCtx, packet);
while (avcodec_receive_frame(codecCtx, frame) == 0) {
    // 프레임 처리
}
```

프레임 스레딩을 켰다면 `receive_frame`을 `EAGAIN`이 나올 때까지 반복해야 프레임을 잃지 않는다.

### 5.4 YUV → RGB

```cpp
sws_scale(swsCtx, frame->data, frame->linesize, 0, height,
          frameRGB->data, frameRGB->linesize);
QImage img(frameRGB->data[0], width, height, frameRGB->linesize[0], QImage::Format_RGB32);
emit frameReady(img.copy());   // 버퍼가 재사용되므로 반드시 복사
```

## 6. ONVIF 패턴

SOAP 본문은 `OnvifClient::create*Request()`에서 문자열로 만들고 `createSoapEnvelope()`가 WS‑Security 헤더를 붙인다. 새 명령을 추가하려면:

1. `createXxxRequest()` 작성, `SOAPAction` 헤더 값 확인(WSDL의 `wsa:Action`).
2. `m_networkManager->post()` 후 `reply->setProperty("requestType", "Xxx")`.
3. `onHttpFinished()`의 분기에 `parseXxxResponse()` 추가.
4. 응답은 `QXmlStreamReader`로 로컬 이름만 비교한다(네임스페이스 접두사는 카메라마다 다르다).

WS‑Security PasswordDigest = `Base64(SHA1(nonce + created + password))`, `created`는 UTC `yyyy-MM-ddTHH:mm:ssZ`. 카메라와 PC의 시계가 5분 이상 어긋나면 인증이 실패하는 카메라가 있다.

## 7. 디버깅

```bash
export QT_DEBUG_PLUGINS=1                       # 플러그인 로딩 문제
export QT_LOGGING_RULES="qt.network.*=true"     # HTTP/소켓 상세
```

FFmpeg 에러 코드는 `av_strerror(ret, buf, sizeof buf)`로 문자열화한다.

공개 테스트 RTSP: `rtsp://wowzaec2demo.streamlock.net/vod/mp4:BigBuckBunny_115k.mp4`

### 카메라 없이 16채널 부하 재기

카메라가 꺼져 있어도 녹화 파일 하나를 `ffmpeg`로 되돌려 보내 가상 카메라를 만들 수 있다. 엔진은 카메라 주소를 FFmpeg에 그대로 넘기므로 `tcp://` 주소도 열린다. 실제 `vms.db`와 녹화 폴더를 건드리지 않도록 빈 폴더를 `--data-dir`로 준다.

```bash
# 1) 가상 카메라 16대 (접속 하나만 받는다. 엔진이 끊으면 ffmpeg 도 끝난다)
for i in $(seq 1 16); do
  ffmpeg -v error -re -stream_loop -1 -i sample.mkv -c copy -f mpegts "tcp://127.0.0.1:$((8700+i))?listen=1" &
done
# 2) <scratch>/vms.db 의 cameras 표에 rtsp_url = 'tcp://127.0.0.1:87xx' 인 행 16개를 넣고,
#    <scratch>/settings.ini 에 [api] port=8602, [storage] root=<scratch>/rec 를 적는다
VMS_MAIN_LOOP_WARN_MS=100 ./build/vms_engine.exe --data-dir <scratch> --health 0 --segment 10 --duration 90 &
# 3) 시청 연결 N 개 (디코드 없이 전달 지연만 잰다)
for j in $(seq 1 16); do
  ./build/stream_tester.exe --url http://127.0.0.1:8602 --camera sim$j --no-display --no-decode --duration 60 > t$j.log &
done
```

볼 것: `stream_tester`의 `relay avg / max`와 `gaps`·`discontinuities`, 엔진 로그의 `Main loop did not respond` 경고, `GET /system/status`의 `mainLoopMaxLagMs`. 가상 카메라는 모두 같은 파일을 같은 순간에 시작하므로 키프레임과 세그먼트 교체가 16대 동시에 일어난다(실제보다 가혹하다). 파일이 처음으로 되감길 때마다 1초쯤 영상이 비는 것은 `ffmpeg` 쪽 현상이다.
**클라이언트(VMS.exe) 쪽 16채널 재기.** 서브 스트림 크기의 파일을 만들어(`ffmpeg -i 녹화.mkv -an -vf scale=800:450 -c:v libx264 -preset veryfast -g 50 -bf 0 sub.mkv`) 위와 같이 16개 포트로 내보내고, 카메라 16대를 `rtspUrlSub = tcp://127.0.0.1:88xx` 로 등록한 뒤(`--no-record` 엔진에 `POST /cameras`) `VMS.exe --engine <url> --live-group "" --screenshot x.png --screenshot-delay 50` 으로 16분할을 띄워 그동안의 프로세스·스레드 CPU 시간을 잰다(`GetProcessTimes` / `GetThreadTimes`; 가장 먼저 만들어진 스레드가 GUI 스레드). 2026‑12‑14 결과: VMS.exe 코어 1.5~2개분, GUI 스레드 20~22 %, 엔진 10~20 % (20코어 PC, Debug 빌드). `ffmpeg` 는 접속 하나만 받으므로 실행할 때마다 다시 띄운다.

ONVIF 시뮬레이터: ONVIF Device Test Tool (onvif.org)

### 화면을 스크립트로 눌러 보기

`VMS.exe --ui-script <파일>` 은 파일의 명령을 한 줄씩 실행하고 결과를 로그(`vms_debug.log`)에 `UI script: ...` 로 남긴다. 사람이 누르지 않고도 버튼, 콤보, 목록, 메뉴, 단축키가 이어져 있는지 볼 수 있다. 명령 전체는 `apps/vms/test_script.h` 에 있다.

```
# 이벤트 탭: 기간과 종류를 바꾸고 둘째 줄을 더블클릭한다
wait 5000
click 이벤트
dump                       # 지금 누를 수 있는 버튼·콤보·입력 칸을 로그에 적는다
combo "최근 30일"
type "글자로 거르기..." passing
label "건"                 # 이 글자가 보이는 라벨이 없으면 실패
dblrow 1
screenshot C:\temp\after.png
quit                       # 실패한 줄이 있으면 종료 코드 1
```

- 글자는 화면 언어 그대로 적는다(한국어 화면이면 한국어). 글자가 없는 버튼은 `objectName` 으로 찾는다(분할 버튼은 `layout1`, `layout4`, `layout8`, `layout9`, `layout16`).
- 대화상자나 메뉴가 떠 있어도 다음 줄이 실행된다. 대화상자가 떠 있는 동안에는 그 안의 위젯만 찾는다.
- Windows 파일 대화상자와 드래그 앤 드롭은 다루지 못한다.
- 순환 버튼이나 분할 버튼을 누르는 스크립트는 사용자가 누른 것과 똑같이 레지스트리(`HKCU\Software\VMS\VMS`)에 저장하므로, 시험 뒤에 `gridLayout` 을 되돌리고 `liveSequence` 를 지운다.

## 8. 배포

1. Release 빌드를 만든다. 개발용 `build/`(Debug)를 건드리지 않게 다른 폴더에 만든다:
   `cmake -S . -B build-release -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release` → `cmake --build build-release -j8`
   (웹 화면을 넣으려면 그 전에 `frontend/` 에서 `npm run build`. CMake 는 npm 을 돌리지 않는다.)
2. 저장소 폴더에서 `deploy.bat build-release` 실행(cmd.exe) → 기존 `deploy/` 를 지우고 실행 파일, `windeployqt` 결과, FFmpeg/MinGW DLL, `translations/`, `web/`, `analyzer/` 를 `deploy/` 로 복사. 인자 없이 부르면 `build/` 를 쓰고, 둘째 인자 `quiet` 는 끝의 탐색기와 키 입력 대기를 뺀다. `deploy/` 의 프로그램이 실행 중이면 폴더를 지우지 못하므로 먼저 끈다.
3. FFmpeg를 업그레이드하면 `deploy.bat`의 `FFMPEG_DLLS` 버전 접미사를 갱신한다. 누락 DLL은 MinGW64 셸에서 `ldd build/VMS.exe | grep mingw`로 확인.

## 9. 다음 작업

우선순위와 로드맵은 [known-issues.md](known-issues.md)와 [intelligent-vms-research.md](intelligent-vms-research.md) 14절을 본다.
