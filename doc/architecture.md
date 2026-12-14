| `vms_engine.exe` | `apps/engine` | 화면 없는 엔진(콘솔). 등록된 카메라 전부를 녹화하고 카메라 이벤트를 저장 | `vms_common`, `vms_record` |
# VMS 아키텍처 (현재 코드 기준)`PlaybackController`, `VideoDecoder` | `vms_device`, Qt Gui, FFmpeg |
| `vms_event` | `libs/event` | `OnvifMetadataParser` (메타데이터 트랙 → `CameraEvent`) | `vms_device`, Qt Core |
| `vms_record` | `libs/record` | `RecordManager`, `RecordSession`, `SegmentWriter` | `vms_device`, `vms_event`, Qt Core, FFmpeg. **Qt Gui 없음** |

마지막 검토: 2026‑12‑06. 이 문서는 **현재 구현된 것**만 적는다. 목표 아키텍처는 [intelligent-vms-concept.md](intelligent-vms-concept.md) 5절을 본다.

## 개요

코드는 모듈(정적 라이브러리)과 그것을 링크하는 실행 파일로 나뉜다(2026‑12‑06 재구성). 모듈마다 작은 실행 파일을 둘 수 있어 그 모듈만 띄워 디버깅한다. 실행 파일끼리 IPC 는 하지 않고 같은 라이브러리를 링크한다.

| 타깃 | 위치 | 내용 | 의존 |
|------|------|------|------|
| `vms_common` | `libs/common` | 로그 핸들러(`installAppLog`), 시스템 설정(`AppSettings`, settings.ini), 언어(`installAppLanguage`) | Qt Core |
| `vms_device` | `libs/device` | `DeviceRegistry`, `Database`, `CameraInfo`, `OnvifClient`, `DeviceDiscovery`, `local_interfaces` | Qt Core/Network/Sql. **FFmpeg·Widgets 없음** |
| `vms_stream_probe` | `libs/stream_probe` | `StreamHealthChecker` (엔진과 `vms_stream`이 함께 쓴다) | `vms_common`, Qt Core, FFmpeg |
| `vms_stream` | `libs/stream` | `StreamManager`, `StreamReceiver`, `PlaybackController`, `VideoDecoder` | `vms_device`, `vms_stream_probe`, Qt Gui, FFmpeg |
| `vms_ui_common` | `libs/ui_common` | `VideoWidget`, `applyDarkTheme()` | `vms_stream`, Qt Widgets |
| `vms_device_ui` | `libs/device_ui` | `DeviceManageWidget`, `AddCameraDialog`, `NetworkSettingsDialog` | `vms_device`, `vms_stream`(미리보기), `vms_ui_common` |
| `VMS.exe` | `apps/vms` | `MainWindow`, `VideoGrid`, `CameraTree`, `PlaybackView`, `TimelineWidget`, `PtzControl` | 전부 |
| `device_manager.exe` | `apps/device_manager` | 장치 관리 화면만 단독 실행 | `vms_common`, `vms_device_ui` |
| `vms_settings_ui` | `libs/settings_ui` | `SystemSettingsWidget`, 설정 페이지 4개(`SettingsPage` 상속), `UserEditDialog`, `LoginDialog` | `vms_common`, `vms_device`, Qt Widgets. **FFmpeg 없음** |
| `system_settings.exe` | `apps/system_settings` | 시스템 설정 화면만 단독 실행 | `vms_ui_common`, `vms_settings_ui` |

`system_settings.exe`는 VMS.exe와 같은 `settings.ini`와 같은 DB(`users` 테이블만 쓴다)를 쓰고 로그는 `system_settings_debug.log`에 남긴다. WAL 이라 VMS.exe·엔진과 함께 띄워도 된다. 로그인을 요구하는 설정이면 관리자 로그인을 묻는다. `--no-login`(디버깅·복구용), `--page <n>`(처음 보일 페이지).

**시스템 설정의 흐름.** `AppSettings`는 필요한 곳에서 만들어 읽고 버리는 값 객체다. 만들 때마다 파일을 다시 보므로 프로세스 사이의 알림 없이도 다음 읽기에 반영된다. 설정 화면은 `SettingsPage::load → changed() → validate → save` 순서로 돌고, Apply 뒤 `SystemSettingsWidget::settingsApplied()`가 난다. 읽는 곳: 검색 프로토콜·시간은 `DeviceManageWidget::onStartSearch`, 카메라 기본 계정·ONVIF 포트는 `AddCameraDialog`, RTSP 전송 방식·타임아웃은 `StreamReceiver`·`StreamHealthChecker`·`RecordSession`, 녹화 폴더·세그먼트 길이는 엔진의 명령줄 기본값, 디스크 할당은 엔진의 `StorageCleaner`(1분마다. 닫힌 세그먼트만 지운다).

`device_manager.exe`는 VMS.exe와 같은 DB(`%APPDATA%/VMS/VMS/vms.db`)를 쓰고 로그만 `device_manager_debug.log`로 따로 남긴다. 두 프로그램은 실행 중 서로의 변경을 알지 못하므로(각자 메모리에 목록을 올려 둔다) 동시에 띄우지 않는다.

`vms_engine.exe`는 VMS.exe와 함께 실행한다. DB는 WAL 모드로 열고, 엔진은 `recordings`와 `camera_events`에만 쓰며 카메라 목록은 10초마다 다시 읽는다(`DeviceRegistry::reload()`). 카메라마다 `RecordSession` 스레드 하나가 메인 스트림을 읽어 **디코드 없이** 영상·오디오는 `SegmentWriter`(MKV remux)로, 메타데이터 트랙은 `OnvifMetadataParser`로 보낸다. DB 쓰기는 시그널을 받은 `RecordManager`가 메인 스레드에서 한다. 로그는 `vms_engine_debug.log`.

## 클래스와 구현 상태

### UI (libs/ui_common, libs/device_ui, apps/vms)

| 클래스 | 역할 | 상태 |
|--------|------|------|
| `MainWindow` | 헤더 탭(Main View / Device Manage / Playback / Record Schedule / Sys. Settings), 좌측 카메라 트리, 중앙 `QStackedWidget`, 하단 레이아웃 버튼. `DeviceRegistry`, `StreamManager`, `OnvifClient`를 `unique_ptr`로 소유 | 구현. Record Schedule 탭은 플레이스홀더. Sys. Settings 탭은 `SystemSettingsWidget` |
| `VideoGrid` | 1×1, 2×2, 1+7, 3×3, 4×4 레이아웃. 더블클릭 최대화 토글. F2로 통계 오버레이 | 구현 |
| `VideoWidget` | 스트림 1개 표시. `frameReady`를 큐드 커넥션으로 받아 33ms 타이머로 스케일·그리기 | 구현 |
| `CameraTree` | 카메라 목록, 30초마다 TCP 핑으로 온라인 아이콘(도달 가능 여부), 우클릭 메뉴(Start/Stop은 실제 스트리밍 여부, Edit/Delete). Start와 Edit는 시그널로 `MainWindow`에 위임 | 구현 |
| `DeviceManageWidget` | 검색된 장치 표 + 추가된 장치 표. ONVIF/mDNS/SSDP 검색 결과 병합, 추가/수정/삭제, IP 변경 | 구현 |
| `AddCameraDialog` | ONVIF: GetServices→(폴백 GetCapabilities)→GetDeviceInformation→GetProfiles→GetStreamUri(메인/서브). RTSP: URL 직접 입력. 미리보기 | 구현 |
| `NetworkSettingsDialog` | ONVIF GetNetworkInterfaces / SetNetworkInterfaces / SetNetworkDefaultGateway / SystemReboot | 구현 |
| `PlaybackView` | 파일 열기 → 재생/일시정지/정지/속도/탐색. 타임라인 위젯 | 구현 (파일 직접 열기만) |
| `TimelineWidget` | 구간 표시, 휠 줌, 클릭 탐색 | 구현 (데이터 연결 없음) |
| `PtzControl` | PTZ 조작 패널 | 라이브 칸의 메뉴에서 열린다. 엔진의 `GET/POST /cameras/{id}/ptz` 를 쓴다 (2026‑12‑12) |

### Core (libs/device, libs/stream)

| 클래스 | 역할 | 상태 |
|--------|------|------|
| `CameraInfo` (`camera.h`) | 카메라 데이터 구조. 메인/서브 RTSP URL, ONVIF 경로, 기본 URL 추측 로직 | 구현 |
| `DeviceRegistry` | 카메라 CRUD + DB 동기화. 목록은 메모리(`QMap`)에 두고 변경만 SQLite 에 쓴다. 스트림 상태(런타임 값)를 보관하고 `cameraStatusChanged` 로 알린다 | 구현 |
| `StreamManager` | 카메라별 `StreamReceiver` 1개 소유. 메인/서브 전환(`restartStream`). `StreamHealthChecker` 로 60초마다 메인/서브 스트림을 확인해 `DeviceRegistry::setStreamState` 로 기록. 레지스트리의 추가/수정/삭제 시그널을 따라간다. VMS.exe에서는 헬스 체크를 끄고(`setHealthChecksEnabled(false)`) 엔진의 `StreamHealthMonitor`가 확인한 상태를 쓴다 | 구현 |
| `StreamReceiver` | `QThread`. `open()`에서 `avformat_open_input`(호출 스레드에서 최대 5초 블로킹), `run()`에서 read→decode→`sws_scale`→RGB32 `QImage`→`frameReady` emit. `stop()`은 FFmpeg interrupt callback으로 블로킹을 끊고 스레드 종료를 기다린다. 통계 | 구현 |
| `OnvifClient` | WS‑Discovery(인터페이스마다 소켓, 프로브 2회, IP 기준 중복 제거), SOAP 직접 생성(WS‑Security UsernameToken 다이제스트), GetServices/GetCapabilities/GetDeviceInformation/GetProfiles/GetStreamUri/PTZ ContinuousMove·Stop/네트워크 설정. 단일 `QNetworkAccessManager`, 500/503 재시도 | 구현. 인스턴스 1개를 여러 위젯이 공유 |
| `DeviceDiscovery` | mDNS(5353), SSDP(1900) 검색. 인터페이스마다 소켓을 만들어 각각 질의하고 0.9초마다 재전송. 휴리스틱으로 카메라 여부 판단 | 구현. WS‑Discovery는 `OnvifClient`가 담당 |
| `local_interfaces` (함수) | 검색에 쓸 IPv4 인터페이스 열거, 인터페이스 주소 바인드 + 멀티캐스트 송신 인터페이스 지정 | 구현. `OnvifClient`, `DeviceDiscovery`, `DeviceManageWidget`이 공용 |
| `PlaybackController` | 파일 열기, 타이머 기반 GUI 스레드 디코드, seek, 속도 | 구현 |
| `RecordManager` / `RecordSession` / `SegmentWriter` | 카메라별 상시 녹화 세션, 디코드 없는 MKV 세그먼트 기록, 인덱스 저장 | 동작 (`vms_engine.exe`). 보존 기간 정리 없음 |
| `OnvifMetadataParser` | 메타데이터 트랙의 ONVIF XML → `CameraEvent` | 구현. 시험 카메라는 제조사 전용 형식이라 이벤트가 나오지 않음 |
| `VideoDecoder` | 독립 디코더 | 컴파일만 됨. 호출 없음 |

### 저장소 (libs/device)

| 클래스 | 역할 | 상태 |
|--------|------|------|
| `Database` | SQLite 래퍼. `cameras`, `recordings` 테이블, 시작 시 `ALTER TABLE` 마이그레이션 | 구현. `recordings`는 쓰는 곳 없음 |

## 소유 관계

```
main() ─ MainWindow
          ├─ unique_ptr<DeviceRegistry> ─ unique_ptr<Database>
          ├─ unique_ptr<StreamManager> ── DeviceRegistry* (raw, 레지스트리가 더 오래 산다)
          │                           ├─ QHash<id, StreamReceiver*>   (카메라당 1개, 소유. deleteLater 로 삭제)
          │                           └─ unique_ptr<StreamHealthChecker>
          ├─ unique_ptr<OnvifClient>
          └─ QObject 자식 위젯들
               ├─ CameraTree        ── DeviceRegistry*, StreamManager* (raw)
               ├─ VideoGrid ── VideoWidget[] ── QPointer<StreamReceiver> (StreamManager 소유, 삭제되면 null)
               ├─ DeviceManageWidget ── DeviceRegistry*, OnvifClient*, DeviceDiscovery(자식)
               └─ PlaybackView ── unique_ptr<PlaybackController>
```

`device_manager.exe`의 `main()`은 같은 `DeviceRegistry`, `StreamManager`(헬스 체크용), `OnvifClient`를 스택에 만들고 `DeviceManageWidget` 하나를 창에 올린다.

UI 위젯은 리시버를 소유하지 않고 `StreamManager::getStreamReceiver(id)`로 얻어 `QPointer`로 참조하며 시그널만 연결한다. `StreamManager`는 리시버를 `deleteLater`로 지우면서 `streamStopped`를 내보내고, `MainWindow`가 이를 받아 그리드 슬롯을 비운다(메인/서브 전환 중에는 슬롯을 유지하고 새 리시버로 교체). 워커 스레드가 끊김(`disconnected`)을 알리면 `StreamManager`가 같은 경로로 정리한다. 카메라가 삭제되면 `DeviceRegistry::cameraRemoved` 를 받은 `StreamManager`가 그 세션을 닫는다.

## 데이터 흐름

### 라이브 스트리밍

```mermaid
sequenceDiagram
    participant U as 사용자
    participant MW as MainWindow
    participant CM as StreamManager
    participant SR as StreamReceiver (QThread)
    participant VW as VideoWidget

    U->>MW: 카메라 트리 더블클릭
    MW->>MW: shouldUseSubStream() = (레이아웃 셀 수 > 1)
    MW->>CM: startStream(id, useSub)
    CM->>SR: new + open(url, user, pass)   ※ GUI 스레드에서 최대 5초 블로킹
    SR->>SR: avformat_open_input / find_stream_info / 디코더 초기화
    CM->>SR: start()
    MW->>VW: (VideoGrid::addStream) setStreamReceiver(SR)
    loop run()
        SR->>SR: av_read_frame → send/receive_frame → sws_scale → QImage.copy()
        SR-->>VW: frameReady(VideoFrame)  [QueuedConnection]
    end
    VW->>VW: 33ms 타이머: scaled() → update() → paintEvent
    SR-->>CM: disconnected (끊김/EOF/오류)  [QueuedConnection]
    CM->>CM: stopStream(id) → streamStopped(id), 해당 스트림 Failed 표시 후 checkCameraHealth(id)
    CM-->>MW: streamStopped → VideoGrid::removeStream → "No Signal"
```

레이아웃이 1×1↔다중으로 바뀌면 `MainWindow::updateStreamsForLayout()`이 실행 중인 모든 카메라를 `restartStream`으로 메인/서브 URL로 재접속한다.

### 장치 검색 (Device Manage 탭)

```mermaid
sequenceDiagram
    participant DM as DeviceManageWidget
    participant OC as OnvifClient
    participant DD as DeviceDiscovery

    DM->>DM: 선택한 NIC (기본: 전체 IPv4 인터페이스)
    DM->>OC: discover(5000, addrs)          [WS-Discovery 3702, 인터페이스마다 소켓]
    DM->>DD: startDiscovery(5000, addrs)    [mDNS 5353 + SSDP 1900, 인터페이스마다 소켓]
    OC-->>DM: deviceDiscovered(OnvifDevice)   → 즉시 표에 추가
    DD-->>DM: deviceDiscovered(DiscoveredDevice)
    Note over DM: ONVIF 타입은 즉시 추가, UPnP/mDNS는 보류 목록에 저장
    OC-->>DM: discoveryFinished
    DD-->>DM: discoveryFinished
    DM->>DM: 보류 목록을 ONVIF IP·이미 추가된 IP와 대조해 표에 추가
```

### ONVIF 카메라 추가 (AddCameraDialog)

```
Test Connection
  → setCredentials → GetServices
    → media URL 없으면 GetCapabilities
      → 그래도 없으면 device_service URL을 media URL로 사용
  → (300ms 후) GetDeviceInformation → 모델/시리얼/제조사 표시
  → (800ms 후) GetProfiles → 해상도순 정렬, 메인=최고, 서브=최저
  → (500ms, 1500ms 후) GetStreamUri ×2 → 메인/서브 URL 표시
  → 메인 URL로 미리보기 StreamReceiver 시작
OK → CameraInfo 반환 → DeviceRegistry::addCamera → DB 저장
```

지연(`QTimer::singleShot`)은 일부 카메라가 연속 SOAP 요청에 503을 반환하는 문제를 피하기 위한 것이다.

## 스레딩 모델

```
Main Thread (Qt Event Loop)
  - 모든 UI, 시그널/슬롯, 그리기
  - StreamReceiver::open()  ← 네트워크 블로킹 (timeout 5초, interrupt callback 으로 중단 가능. known-issues R1)
  - PlaybackController 디코드 (타이머)
  - OnvifClient / DeviceDiscovery (비동기 소켓, 블로킹 없음)

StreamReceiver::run()  ×N (카메라당 1개)
  - av_read_frame → 디코드 → 색변환 → frameReady emit
  - avcodec thread_count = 720p 초과 4, 이하 2 (FRAME|SLICE)

QThreadPool (global)
  - CameraTree::CameraStatusChecker: 30초마다 카메라당 TCP connect 1회
```

### 스레드 간 데이터

- `VideoFrame`(QImage 복사본), `StreamStats`는 값으로 큐드 커넥션을 통해 전달. `qRegisterMetaType` 없이 Qt 6 moc 자동 등록에 의존.
- `StreamReceiver::m_mutex`는 `open/close`와 `run()`의 읽기·디코드 구간을 함께 잠근다. `stop()`이 `m_abortRequested`를 세우면 FFmpeg interrupt callback이 블로킹 읽기를 즉시 끝내므로 `close()`는 오래 기다리지 않는다. `QThread::terminate()`는 쓰지 않는다.
- `VideoWidget::m_frameMutex`는 실제로는 GUI 스레드 안에서만 쓰인다(수신 슬롯이 큐드라 GUI 스레드에서 실행).

## 영속화

| 대상 | 위치 |
|------|------|
| 카메라 정보 (비밀번호 평문) | `%APPDATA%/VMS/VMS/vms.db` (`QStandardPaths::AppDataLocation`) |
| 윈도우 geometry, 마지막 그리드 레이아웃 | `QSettings("VMS","VMS")` → 레지스트리 `HKCU\Software\VMS\VMS` |
| 디버그 로그 | `%APPDATA%/VMS/VMS/vms_debug.log` (stderr에도 출력, 뮤텍스로 직렬화) |

## 의존성

```
VMS.exe
├── Qt6::Widgets, Qt6::Network, Qt6::Sql
├── libavformat, libavcodec, libavutil, libswscale, libswresample
└── ws2_32
```

## rapidvms와의 비교

| 항목 | rapidvms | 본 프로젝트 |
|------|----------|-------------|
| Qt | 5.x | 6.x |
| 빌드 | VS Solution / Makefile | CMake |
| ONVIF | gSOAP | Qt Network로 직접 구현 |
| 렌더링 | D3D / SDL2 | QPainter / QImage |
| 저장소 | LevelDB | SQLite |
| 구조 | Client‑Server | 단독 실행형 |
