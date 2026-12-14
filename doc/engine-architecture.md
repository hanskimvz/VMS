# 엔진 중심 아키텍처 (설계, 스펙, 구현 계획)

작성일: 2026‑12‑10 · 상태: 설계안 v0.1. API 서버 뼈대만 구현됨(11절 "진행 상태"). 코드가 지금 하는 일은 [architecture.md](architecture.md)를 본다.

이 문서는 "모든 기능은 `vms_engine.exe`에 있고, VMS.exe와 웹은 접속해서 쓰는 화면일 뿐"이라는 새 구조를 정의한다. [system-overview.md](system-overview.md)의 결정 D2, D4, D5와 "저장소 읽기" 항목을 이 문서가 대체한다(12절). DB 선택의 근거는 [database-review.md](database-review.md)에 있다.

## 1. 원칙

| # | 원칙 | 뜻 |
|---|------|-----|
| P1 | **기능은 엔진에만 있다** | 카메라 접속, 녹화, 장치 검색, ONVIF, 이벤트, 설정, 사용자, 검색은 엔진이 한다. 클라이언트는 요청하고 표시한다 |
| P2 | **클라이언트는 카메라를 모른다** | 클라이언트는 카메라에 직접 접속하지 않고, 카메라 비밀번호를 받지 않는다. 엔진 주소 하나만 안다 |
| P3 | **엔진은 디코드하지 않는다** | 영상은 압축된 패킷 그대로 중계한다. 디코드는 클라이언트(Qt는 FFmpeg, 웹은 브라우저)가 한다. 예외는 이후의 분석용 캡처뿐이다 |
| P4 | **API는 한 벌이다** | VMS.exe, 웹, 디버깅 도구가 같은 HTTP + WebSocket API를 쓴다 |
| P5 | **저장소는 엔진만 연다** | DB와 녹화 파일을 여는 프로세스는 엔진 하나다 |
| P6 | **녹화가 최우선이다** | 느린 클라이언트, 무거운 조회, API 오류가 녹화를 멈추거나 늦추면 안 된다 |

## 2. 전체 구조
<img src="image/6efcda69-42b4-4fed-b878-bb169cffe2a7.webp" />

카메라와 통신하는 프로세스는 엔진뿐이다. VMS.exe는 같은 PC에서도, 다른 PC에서도 같은 방식으로 접속한다.

## 3. 프로세스와 배치

### 3.1 프로세스

| 프로세스 | 역할 | 실행 |
|----------|------|------|
| `vms_engine.exe` | 모든 기능과 API 서버 | Windows 서비스(자동 시작). 개발 중에는 콘솔 |
| `VMS.exe` | 운영자 화면. 엔진에 접속 | 사용자가 켤 때. 여러 대, 여러 개 동시 실행 가능 |
| 웹 화면 | 엔진이 내려주는 정적 페이지 | 브라우저 |
| `device_manager.exe`, `system_settings.exe` | 해당 화면만 띄우는 디버깅용 클라이언트 | 필요할 때. 이제 VMS.exe와 동시에 실행해도 된다 |
| Analyzer | VLM, 임베딩 (변경 없음) | 상시 |

### 3.2 Windows 서비스

| 항목 | 내용 |
|------|------|
| 서비스 이름 | `VmsEngine` (표시 이름 "VMS Engine") |
| 명령 | `vms_engine.exe --install`, `--uninstall`, `--service`(서비스 관리자가 실행), 옵션 없이 실행하면 콘솔 모드 |
| 구현 | Win32 서비스 API를 감싼 작은 래퍼(`apps/engine/service_win.cpp`). Qt 6에는 서비스 모듈이 없다 |
| 계정 | 기본 `LocalService`. 설치 시 데이터 폴더와 녹화 폴더에 쓰기 권한을 준다. 녹화를 NAS에 둘 때는 접근 권한이 있는 계정으로 바꾼다 (미결정 O2) |
| 복구 | 비정상 종료 시 5초 뒤 재시작 (서비스 복구 옵션) |
| 종료 | 중지 요청을 받으면 새 요청을 거절하고, 세션을 멈추고, 열린 세그먼트를 닫고, DB를 닫는다. 20초 안에 끝낸다 |
| 포트 | 기본 `8600` 하나(HTTP와 WebSocket 공용). 설정으로 변경 (미결정 O1) |
| 바인드 | 기본 `127.0.0.1`. 설정에서 "원격 접속 허용"을 켜면 `0.0.0.0`으로 열고 방화벽 규칙을 추가한다 |

### 3.3 데이터 위치

서비스 계정에서는 `%APPDATA%`가 로그인 사용자와 다른 폴더를 가리키므로 엔진 데이터는 `%ProgramData%\VMS\`로 옮긴다.

| 경로 | 내용 | 소유 |
|------|------|------|
| `%ProgramData%\VMS\config.db` | 카메라, 사용자 | 엔진 |
| `%ProgramData%\VMS\index.db` | 녹화 인덱스, 카메라 이벤트 | 엔진 |
| `%ProgramData%\VMS\analysis.db` | 분석 캡처, 객체, FTS, 벡터 (이후) | 엔진 |
| `%ProgramData%\VMS\settings.ini` | 엔진 설정 | 엔진 |
| `%ProgramData%\VMS\logs\` | 엔진 로그 (일 단위 회전) | 엔진 |
| `<저장 경로>\<cameraId>\<yyyy-MM-dd>\<HHmmss>.mkv` | 녹화 (변경 없음) | 엔진 |
| `<엔진 폴더>\web\` | 웹 화면 정적 파일 | 엔진 |
| `%APPDATA%\VMS\VMS\client.ini` | 클라이언트 설정: 엔진 주소, 언어, 시작 시 최대화 | VMS.exe |
| 레지스트리 `QSettings("VMS","VMS")` | 창 위치, 그리드 배치 (변경 없음) | VMS.exe |

엔진을 처음 실행할 때 기존 `%APPDATA%\VMS\VMS\vms.db`와 `settings.ini`가 있으면 새 위치로 한 번 옮긴다. `--data-dir <폴더>` 옵션으로 위치를 바꿀 수 있다(개발, 시험용).

## 4. 엔진 내부 구조

### 4.1 구성 요소
<img src="image/9f8157e8-8ad9-4855-92a1-610a5f0238f4.webp" />


| 구성 요소 | 하는 일 | 지금 코드와의 관계 |
|-----------|---------|--------------------|
| `HttpApi` | REST 요청 라우팅, 인증·권한 검사, JSON 변환 | 신규 (`QHttpServer`) |
| `AuthManager` | 로그인, 토큰 발급·검증·만료, 로그인 실패 제한 | 신규. `UserAccount::checkPassword` 재사용 |
| `EventChannel` | 엔진에서 생긴 일을 접속한 클라이언트에 WebSocket으로 알림 | 신규 |
| `MediaServer` | 라이브·재생 WebSocket 연결을 받아 패킷을 보냄. 연결별 송신 대기열과 지연 처리 | 신규 |
| `DeviceRegistry` | 카메라 목록의 단일 소유자 | 유지. `reload()`(10초 폴링) 제거 |
| `CameraSession` | 카메라 스트림 하나를 RTSP로 읽는 스레드. 패킷을 녹화, 메타데이터 파서, 허브로 넘김 | `RecordSession`을 일반화 |
| `StreamHub` | (카메라, 메인/서브)별 구독자 관리와 패킷 분배. 최근 GOP 보관 | 신규 |
| `PlaybackSession` | 요청된 시각의 세그먼트를 찾아 읽고 속도에 맞춰 내보냄 | 신규 |
| `OnvifService` | 요청마다 독립된 `OnvifClient`를 만들어 실행 | `OnvifClient` 재사용, 공유 인스턴스 폐지 |
| `DiscoveryService` | ONVIF, mDNS, SSDP 검색 작업 실행과 결과 병합·중복 제거 | `DeviceManageWidget::onStartSearch`의 로직을 옮김 |
| `StreamHealthChecker` | 60초마다 스트림 접속 확인 | 클라이언트에서 엔진으로 이동 |
| `StorageCleaner` | 보존 기간, 용량 정리 | 유지 |
| `EventBus` | 엔진 내부 알림을 한 곳으로 모음 | 신규 |
| `*Store` | 테이블별 저장 계층. SQL은 여기에만 둠 | `Database`를 나눔 |

### 4.2 스레드 모델

| 스레드 | 수 | 하는 일 | 규칙 |
|--------|----|---------|------|
| 메인 | 1 | Qt 이벤트 루프. HTTP 요청, 이벤트 채널, 레지스트리, ONVIF·검색(비동기 소켓) | 블로킹 금지. 오래 걸리는 조회는 작업 스레드로 넘김 |
| 카메라 세션 | 스트림당 1 | `av_read_frame` → 세그먼트 쓰기, 메타데이터 파싱, 허브에 패킷 넘기기 | 허브로 넘길 때 기다리지 않는다(참조만 넣고 반환) |
| 미디어 전송 | 1 (필요하면 늘림) | 미디어 WebSocket 소유, 송신 | 구독자별 대기열. 밀리면 그 구독자만 건너뜀 |
| 재생 | 재생 연결당 1 | 세그먼트 파일 읽기, 속도 조절 | |
| DB 쓰기 | 1 | 쓰기 요청을 대기열에서 꺼내 묶음 트랜잭션으로 반영 | 200 ms 또는 500행마다 커밋 |
| 조회 작업 | 풀(2~4) | 이벤트·녹화 목록 같은 읽기 질의 | 스레드마다 읽기 전용 DB 연결 |

패킷은 한 번 복사해 참조 횟수로 공유하는 객체(`std::shared_ptr<const MediaPacket>`)로 만들어 녹화 외의 소비자에게 넘긴다. 구독자가 늘어도 복사는 늘지 않는다.

### 4.3 카메라 세션과 StreamHub

- **메인 스트림 세션**은 녹화 대상 카메라마다 항상 떠 있다. 라이브로 메인을 보는 클라이언트는 이 세션의 패킷을 함께 받는다. 카메라 입장에서 메인 접속은 1개로 유지된다.
- **서브 스트림 세션**은 첫 구독자가 생길 때 열고, 마지막 구독자가 떠난 뒤 10초가 지나면 닫는다(페이지 전환 때 열고 닫기를 반복하지 않기 위함). 이후 분석 캡처도 서브 스트림의 내부 구독자가 된다.
- 허브는 스트림마다 **가장 최근 키프레임부터의 패킷(GOP)** 을 보관한다(상한 8 MB). 새 구독자는 이것을 먼저 받아 다음 키프레임을 기다리지 않고 바로 화면이 나온다.
- 구독자 송신 대기열이 2초 분량 또는 4 MB를 넘으면 대기열을 비우고 다음 키프레임부터 다시 보낸다. 이때 첫 프레임에 `불연속` 표시를 붙인다.
- 접속이 끊기면 지금처럼 5초 뒤 재접속한다. 구독자 연결은 유지하고 `stream.state` 메시지로 상태만 알린다.

## 5. 클라이언트 구조 (VMS.exe)

| 구성 요소 | 하는 일 | 지금 코드와의 관계 |
|-----------|---------|--------------------|
| `EngineClient` | 엔진 접속, 로그인, REST 호출, 이벤트 WebSocket, 재접속 | 신규 (`libs/engine_client`) |
| `RemoteDeviceRegistry` | 카메라 목록의 로컬 사본. REST로 받아 채우고 이벤트로 갱신 | `DeviceRegistry`와 같은 조회 함수와 시그널(`cameraAdded/Updated/Removed/StatusChanged`)을 제공해 `CameraTree`, `VideoGrid`, `DeviceManageWidget` 수정을 줄인다 |
| `MediaStream` | 라이브·재생 WebSocket 하나. 수신 프레임을 해석해 디코더에 넘김 | 신규 |
| `StreamReceiver` | 패킷을 디코드해 `frameReady(VideoFrame)`을 냄 | RTSP 수신부를 떼어 내고 디코드·변환·시그널은 유지. `VideoWidget`은 변경 없음 |
| `StreamManager` | 화면에 보이는 채널의 `StreamReceiver` 수명 관리 | 헬스 체크와 RTSP URL 처리를 제거 |
| `OnvifClient`, `DeviceDiscovery`, `Database` | | 클라이언트에서 제거 (엔진 전용) |

동작 규칙:

- **시작**: `client.ini`의 엔진 주소(기본 `http://127.0.0.1:8600`)로 `GET /system/info` → 로그인 → 카메라 목록 → 이벤트 채널 연결 순서로 진행한다.
- **엔진이 없을 때**: 접속 화면에 주소 입력과 재시도를 보여 준다. 주소가 로컬이고 서비스가 설치되지 않은 개발 환경에서는 같은 폴더의 `vms_engine.exe`를 콘솔 모드로 띄울 수 있다.
- **접속이 끊겼을 때**: 화면 위에 "엔진과 연결이 끊김"을 표시하고 1, 2, 5, 10초 간격으로 재접속한다. 재접속하면 목록과 상태를 REST로 다시 받는다(놓친 이벤트를 되돌려 받지 않는다).
- **따라잡기**: 라이브 연결 직후 받은 GOP는 화면에 그리지 않고 디코드만 해서 최신 시점으로 바로 넘어간다. 디코드 대기열이 0.5초 분량을 넘으면 같은 방식으로 따라잡는다.
- **API 버전**: `system/info`의 `apiVersion` 주 버전이 다르면 접속하지 않고 버전 불일치를 알린다.

## 6. API 스펙

### 6.1 공통 규칙

| 항목 | 규칙 |
|------|------|
| 기본 주소 | `http://<host>:8600/api/v1` |
| 형식 | 요청·응답 본문은 JSON(UTF‑8). 필드 이름은 camelCase |
| 시각 | UTC, ISO 8601, 밀리초까지: `2026-12-10T03:15:00.000Z` |
| ID | 문자열. 클라이언트는 내용을 해석하지 않는다 |
| 인증 | `Authorization: Bearer <token>`. WebSocket은 주소에 `?token=<token>` (엔진은 주소의 질의 부분을 로그에 남기지 않는다) |
| 목록 | `limit`(기본 200, 최대 1000)와 `cursor`. 응답은 `{ "items": [...], "nextCursor": "..." }`. 다음이 없으면 `nextCursor`는 `null` |
| 동시 수정 | 나중에 쓴 것이 이긴다. 변경은 이벤트 채널로 모든 클라이언트에 알린다 |
| 다국어 | 엔진은 번역하지 않는다. 오류는 코드로 보내고 클라이언트가 `translations/*.json`의 `api_error.<code>` 키로 표시한다 |

오류 응답:

```json
{ "error": { "code": "camera_not_found", "message": "Camera 3f2a... does not exist" } }
```

| HTTP 상태 | 쓰는 경우 | 대표 코드 |
|-----------|-----------|-----------|
| 400 | 요청 형식·값 오류 | `invalid_request`, `invalid_time_range` |
| 401 | 토큰 없음·만료, 로그인 실패 | `unauthorized`, `invalid_credentials`, `login_locked` |
| 403 | 권한 부족 | `forbidden` |
| 404 | 대상 없음 | `camera_not_found`, `recording_not_found`, `user_not_found` |
| 409 | 충돌 | `camera_exists`, `username_exists`, `last_admin` |
| 502 | 카메라가 응답하지 않거나 거절 | `camera_unreachable`, `camera_auth_failed`, `onvif_fault` |
| 500 | 엔진 내부 오류 | `internal_error` |

### 6.2 인증과 권한

- `POST /auth/login`에 성공하면 임의의 256비트 토큰을 발급한다. 토큰은 엔진 메모리에만 있고, 마지막 사용 후 12시간이 지나면 만료된다. 엔진이 재시작하면 다시 로그인한다.
- 같은 계정으로 5번 연속 실패하면 30초 동안 로그인을 막는다.
- 설정 `requireLogin`이 꺼져 있고 요청이 같은 PC(루프백)에서 오면, 본문 없이 `POST /auth/login`을 호출해 관리자 토큰을 받을 수 있다. 원격 접속은 항상 계정이 필요하다.

| 기능 | Viewer | Operator | Administrator |
|------|:------:|:--------:|:-------------:|
| 카메라 목록·상태, 라이브 | O | O | O |
| 녹화 목록, 재생, 이벤트 조회, PTZ | | O | O |
| 녹화 파일 내려받기 | | O | O |
| 카메라 추가·수정·삭제, 검색, ONVIF 설정 | | | O |
| 시스템 설정, 사용자 관리, 엔진 상태 | | | O |

### 6.3 REST 엔드포인트

**시스템, 인증**

| 메서드 | 경로 | 권한 | 내용 |
|--------|------|------|------|
| GET | `/system/info` | 없음 | `{ name, version, apiVersion, requireLogin }`. 접속 전 확인용 |
| GET | `/system/status` | 관리자 | 가동 시간, 저장 공간, 카메라별 녹화 상태, 접속 클라이언트 수 (6.4절) |
| GET | `/system/interfaces` | 관리자 | 엔진 PC의 IPv4 인터페이스 목록 (검색 화면의 인터페이스 선택용) |
| POST | `/auth/login` | 없음 | `{ username, password }` → `{ token, expiresAt, user }` |
| POST | `/auth/logout` | 로그인 | 토큰 폐기 |
| GET | `/auth/me` | 로그인 | 현재 사용자 |

**카메라**

| 메서드 | 경로 | 권한 | 내용 |
|--------|------|------|------|
| GET | `/cameras` | 로그인 | 전체 목록 (16대 규모라 나누지 않는다) |
| GET | `/cameras/{id}` | 로그인 | 한 대 |
| POST | `/cameras` | 관리자 | 추가. 응답은 만들어진 카메라 |
| PUT | `/cameras/{id}` | 관리자 | 수정. 보낸 필드만 바꾼다. `password`를 생략하면 유지 |
| DELETE | `/cameras/{id}` | 관리자 | 삭제. 세션을 닫는다. 녹화 파일은 보존 정책에 따라 남는다 |
| POST | `/cameras/{id}/check` | 관리자 | 스트림 접속 확인을 지금 실행 |
| GET | `/cameras/{id}/ptz` | 운영자 | 이 카메라의 PTZ 를 쓸 수 있는가 → `{ supported, reason }`. `reason`: `not_onvif`, `no_ptz_service`, `no_ptz_profile`. 엔진이 처음에는 카메라에 묻는다(답이 없으면 502 `onvif_error` / 504 `camera_timeout`) |
| POST | `/cameras/{id}/ptz` | 운영자 | `{ action, speed }`. `action`: `stop`, `up`, `down`, `left`, `right`, `upLeft`, `upRight`, `downLeft`, `downRight`, `zoomIn`, `zoomOut`. `speed` 0.05~1(기본 0.5). `stop` 을 보낼 때까지 움직이고, 8초 동안 다음 명령이 없으면 엔진이 멈춘다(누르고 있는 동안에는 같은 명령을 다시 보낸다). PTZ 가 없으면 409 `ptz_not_supported` |
| GET | `/cameras/{id}/network` | 관리자 | 카메라의 네트워크 설정 (ONVIF) |
| PUT | `/cameras/{id}/network` | 관리자 | 네트워크 설정 변경 → `{ rebootNeeded }`. IP가 바뀌면 엔진이 카메라 정보도 고친다 |
| POST | `/cameras/{id}/reboot` | 관리자 | 카메라 재시작 |

**장치 검색, ONVIF 조회**

| 메서드 | 경로 | 권한 | 내용 |
|--------|------|------|------|
| POST | `/discovery` | 관리자 | `{ protocols: ["onvif","mdns","ssdp"], interfaces: ["192.168.0.10"], timeoutMs }` → `{ jobId }`. 생략한 값은 설정을 따른다. 결과는 이벤트 채널로 온다 |
| GET | `/discovery/{jobId}` | 관리자 | 지금까지 찾은 장치와 진행 상태 (이벤트를 놓쳤을 때) |
| DELETE | `/discovery/{jobId}` | 관리자 | 검색 중지 |
| POST | `/onvif/probe` | 관리자 | `{ ip, port, username, password }` → 장치 정보와 프로파일 목록(스트림 주소 포함). 등록 전 "장치 추가" 화면에서 쓴다 |

검색 결과는 엔진이 합친다. ONVIF 결과는 바로 보내고, mDNS·SSDP 결과는 검색이 끝날 때 ONVIF 결과와 이미 등록된 카메라를 IP로 걸러 낸 뒤 보낸다(지금 `DeviceManageWidget`의 규칙과 같다).

**녹화, 이벤트**

| 메서드 | 경로 | 권한 | 내용 |
|--------|------|------|------|
| GET | `/recordings?cameraId=&from=&to=` | 운영자 | 구간과 겹치는 세그먼트 목록 |
| GET | `/recordings/timeline?cameraIds=a,b&from=&to=` | 운영자 | 카메라별 녹화 구간. 이어진 세그먼트는 하나로 합친다: `{ "<cameraId>": [ { "start", "end" } ] }` |
| GET | `/recordings/{id}/file` | 운영자 | 세그먼트 파일 내려받기. `Range` 지원. 내보내기용이며 재생에는 쓰지 않는다 |
| POST | `/search/query` | 운영자 | 문장으로 찾는다: `{ query, limit?, groupSeconds? }`. Analyzer의 `/v1/parse_query`로 조건을 얻어 `/search`와 같은 검색을 돌리고, 응답에 `query`, `interpreted`(실제로 쓴 조건), `freeText`, `confidence`를 덧붙인다. 오류 `analyzer_off`(503), `analyzer_unreachable`(502), `analyzer_bad_answer`(502), `query_busy`(503) |
| POST | `/search` | 운영자 | 분석된 캡처를 조건으로 찾아 이벤트로 묶어 돌려준다(진행 상태 "분석 3") |
| GET | `/captures`, `/captures/{id}`, `/captures/{id}/thumbnail·image` | 운영자 | 주기 캡처 목록, 하나(분석 결과 포함), 그림 |
| GET | `/recordings/export?cameraId=&from=&to=` | 운영자 | 구간을 MKV 하나로 만들어 내려받기(최대 1시간). 실제 구간은 `X-Clip-Start`/`X-Clip-End` 헤더. 이 줄과 윗줄은 `?token=`으로도 인증 |
| GET | `/events?cameraId=&from=&to=&topic=` | 운영자 | 카메라 이벤트 목록(시각 순). `cameraId`를 빼면 모든 카메라의 것을 최근 것부터 `limit`개(기본 100, 최대 1000) |
| POST | `/events` | 운영자 | 북마크를 남긴다: `{ cameraId, time, text }` (`text` 200자까지) → 201 과 만들어진 이벤트(topic `user:Bookmark`). `event.camera` 로도 알린다. 404 `camera_not_found`, 400 `invalid_request` |
| DELETE | `/events/{id}` | 운영자 | 북마크 하나를 지운다 → 204, `event.removed { id }` 를 알린다. 북마크가 아닌 이벤트이거나 없으면 404 `event_not_found` |

**설정, 사용자**

| 메서드 | 경로 | 권한 | 내용 |
|--------|------|------|------|
| GET | `/settings` | 관리자 | 엔진 설정 전체 (6.4절) |
| PUT | `/settings` | 관리자 | 보낸 항목만 변경. 응답에 `restartRequired`(포트 변경 등) |
| GET | `/users` | 관리자 | 사용자 목록 |
| POST | `/users` | 관리자 | 추가 `{ username, displayName, role, password, enabled }` |
| PUT | `/users/{id}` | 관리자 | 수정. `password`가 있으면 변경 |
| DELETE | `/users/{id}` | 관리자 | 삭제. 마지막 관리자는 지우거나 끌 수 없다(`last_admin`) |
| PUT | `/auth/password` | 로그인 | 자기 비밀번호 변경 `{ oldPassword, newPassword }` |

**이후 추가** (AI 단계): `POST /search`, `GET /captures/{id}/thumbnail`. [intelligent-vms-concept.md](intelligent-vms-concept.md)의 검색 설계를 따른다.

### 6.4 데이터 형식

**Camera**

```json
{
  "id": "3f2a9c1e-...",
  "name": "주차장 1",
  "type": "onvif",
  "manufacturer": "…", "model": "NS304HD", "serialNumber": "…", "firmwareVersion": "…",
  "status": "online",
  "mainStream": { "state": "ok", "error": "" },
  "subStream":  { "state": "failed", "error": "401 Unauthorized" },
  "recording": true,
  "lastSeen": "2026-12-10T03:15:00.000Z",

  "ip": "192.168.0.64", "port": 80, "onvifPath": "/onvif/device_service",
  "username": "admin", "hasPassword": true,
  "rtspUrl": "rtsp://192.168.0.64:554/stream1", "rtspUrlSub": ""
}
```

- `type`: `onvif`, `rtsp`, `mjpeg`, `file`. `status`: `online`, `offline`, `connecting`, `error`. `state`: `ok`, `failed`, `unknown`.
- 아래 묶음(`ip`부터 `rtspUrlSub`까지)은 관리자에게만 보낸다.
- **비밀번호는 응답에 절대 넣지 않는다.** 요청(`POST`, `PUT`)에서만 `password` 필드로 받는다.

**Recording**

```json
{ "id": "…", "cameraId": "…", "startTime": "…", "endTime": null, "fileSize": 123456789, "hasAudio": true }
```

`endTime`이 `null`이면 지금 녹화 중인 세그먼트다. 파일 경로는 내보내지 않는다.

**CameraEvent**

```json
{ "id": "…", "cameraId": "…", "time": "…", "deviceTime": null,
  "topic": "tns1:RuleEngine/CellMotionDetector/Motion", "operation": "Changed",
  "source": "VideoSourceConfigurationToken=1", "data": "IsMotion=true" }
```

**User**: `{ id, username, displayName, role, enabled, createdAt, lastLogin }`. `role`: `administrator`, `operator`, `viewer`. 해시는 내보내지 않는다.

**Settings** (지금의 `AppSettings` 항목을 그대로 옮긴다)

```json
{
  "system":  { "name": "본사 1층", "requireLogin": false },
  "storage": { "root": "D:/VMS", "segmentSeconds": 600, "quotaGb": 0, "minFreeGb": 10,
               "retentionDays": 30, "overwriteOldest": true },
  "network": { "onvifDiscovery": true, "mdnsDiscovery": true, "ssdpDiscovery": true,
               "discoveryTimeoutMs": 3000, "defaultCameraUsername": "admin", "defaultOnvifPort": 80,
               "rtspTransport": "tcp", "rtspTimeoutMs": 5000 },
  "api":     { "port": 8600, "allowRemote": false }
}
```

언어와 "시작 시 최대화"는 화면마다 다를 수 있으므로 엔진 설정이 아니라 클라이언트의 `client.ini`에 둔다.

**SystemStatus**

```json
{
  "version": "0.3.0", "uptimeSec": 86400, "clients": 2,
  "storage": { "root": "D:/VMS", "totalBytes": 0, "freeBytes": 0, "recordingBytes": 0 },
  "cameras": [
    { "id": "…", "recording": { "state": "recording", "since": "…", "segmentStart": "…",
                               "bitrateKbps": 4012, "lastError": "" },
      "subscribers": { "main": 1, "sub": 2 } }
  ]
}
```

`recording.state`: `recording`, `reconnecting`, `stopped`.

### 6.5 이벤트 채널 (WebSocket)

주소: `ws://<host>:8600/api/v1/ws/events?token=<token>`. 텍스트 메시지(JSON)만 쓴다. 엔진이 15초마다 ping을 보내고 45초 동안 응답이 없으면 끊는다.

서버 → 클라이언트:

```json
{ "type": "camera.status", "time": "2026-12-10T03:15:00.000Z", "data": { } }
```

| type | data | 보내는 때 | 받는 권한 |
|------|------|-----------|-----------|
| `camera.added` | Camera | 카메라 추가 | 로그인 |
| `camera.updated` | Camera | 카메라 수정 | 로그인 |
| `camera.removed` | `{ id }` | 카메라 삭제 | 로그인 |
| `camera.status` | `{ id, status, mainStream, subStream, recording }` | 스트림 확인 결과나 녹화 상태가 바뀜 | 로그인 |
| `recording.segment` | Recording | 세그먼트 시작, 종료 (타임라인 갱신용) | 운영자 |
| `event.camera` | CameraEvent | 카메라 이벤트 발생 | 운영자 |
| `discovery.device` | `{ jobId, source, address, name, manufacturer, model, serviceUrl }` | 검색에서 장치 발견 | 관리자 |
| `discovery.info` | `{ jobId, message }` | 검색 진행 정보(어느 인터페이스로 보냈는지 등) | 관리자 |
| `discovery.finished` | `{ jobId }` | 검색 종료 | 관리자 |
| `settings.changed` | Settings | 설정 변경 | 관리자 |
| `system.alert` | `{ code, message }` | 디스크 부족, 녹화 실패 등 | 로그인 |
| `session.expired` | `{ }` | 토큰 만료·폐기. 직후 연결을 끊는다 | 본인 |

클라이언트 → 서버 (선택): 받을 종류를 줄인다. 보내지 않으면 권한이 허용하는 전부를 받는다.

```json
{ "type": "subscribe", "topics": ["camera.*", "system.alert"] }
```

### 6.6 미디어 채널 (WebSocket)

**스트림 하나에 연결 하나**를 쓴다. 연결을 닫는 것이 곧 구독 해제이고, 느린 스트림이 다른 스트림을 막지 않는다.

| 용도 | 주소 |
|------|------|
| 라이브 | `/api/v1/ws/live/{cameraId}?stream=main|sub&token=…` |
| 재생 | `/api/v1/ws/playback/{cameraId}?start=<시각>&speed=1&token=…` |

**① 스트림 정보 (텍스트, 서버 → 클라이언트).** 연결 직후, 그리고 코덱이나 해상도가 바뀔 때마다 보낸다.

```json
{ "type": "info",
  "tracks": [
    { "index": 0, "kind": "video", "codec": "h264", "width": 1920, "height": 1080,
      "extradata": "<base64, Annex B>" },
    { "index": 1, "kind": "audio", "codec": "pcm_mulaw", "sampleRate": 8000, "channels": 1,
      "extradata": "" }
  ] }
```

`codec`은 FFmpeg 코덱 이름을 쓴다(`h264`, `hevc`, `mjpeg`, `aac`, `pcm_mulaw`, `pcm_alaw`).

**② 미디어 프레임 (바이너리, 서버 → 클라이언트).** 24바이트 헤더(리틀 엔디언) 뒤에 패킷 하나가 온다.

| 오프셋 | 크기 | 필드 | 내용 |
|--------|------|------|------|
| 0 | 1 | `version` | 1 |
| 1 | 1 | `track` | `info`의 `tracks[].index` |
| 2 | 1 | `flags` | bit0 키프레임, bit1 불연속(앞 패킷과 이어지지 않음. 디코더를 비우고 이 프레임부터 시작), bit2 따라잡기용(라이브 연결 직후 보내는 보관 GOP) |
| 3 | 1 | 예약 | 0 |
| 4 | 4 | `sequence` | 트랙별로 1씩 증가. 빠진 번호로 누락을 확인 |
| 8 | 8 | `pts` | 표시 시각, 마이크로초. 연결 안에서 단조 증가 |
| 16 | 8 | `wallClock` | 이 프레임의 실제 시각, UTC 밀리초. 라이브는 엔진 수신 시각, 재생은 녹화된 시각. 타임라인 위치 표시에 쓴다 |
| 24 | … | payload | 압축된 프레임 하나 |

영상 payload 규칙: **H.264와 H.265는 항상 Annex B(시작 코드) 형식이고, 키프레임 앞에 파라미터 세트(SPS, PPS, H.265는 VPS도)를 붙인다.** 라이브는 RTSP에서 받은 그대로이고, 재생은 MKV에서 읽은 패킷을 엔진이 비트스트림 필터(`h264_mp4toannexb`, `hevc_mp4toannexb`)로 바꾼다. 이렇게 하면 클라이언트는 `extradata` 없이도 어느 키프레임에서든 디코드를 시작할 수 있고, 브라우저의 WebCodecs에도 그대로 넣을 수 있다.

**③ 상태 메시지 (텍스트, 서버 → 클라이언트)**

| type | 내용 |
|------|------|
| `stream.state` | `{ state: "connecting" | "streaming" | "reconnecting", error }`. 라이브에서 카메라 접속 상태가 바뀔 때 |
| `gap` | `{ from, to }`. 재생 중 녹화가 없는 구간을 건너뜀 |
| `end` | 재생할 녹화가 더 없음(가장 최근 녹화 끝에 도달 포함) |
| `error` | `{ code, message }`. 직후 연결을 닫는다 |

**④ 제어 메시지 (텍스트, 클라이언트 → 서버, 재생 전용)**

| type | 내용 |
|------|------|
| `seek` | `{ time }`. 그 시각 이전의 가장 가까운 키프레임부터 보낸다. 첫 프레임에 불연속 표시 |
| `speed` | `{ value }`. 0.25, 0.5, 1, 2, 4, 8, 16. 2 이하는 모든 프레임, 4 이상은 키프레임만 보낸다 |
| `pause`, `resume` | 전송 멈춤, 계속 |
| `step` | 멈춘 상태에서 다음 프레임 하나 |

재생 전송 규칙: 엔진은 `pts`와 속도에 맞춰 보내되 1초 분량을 미리 보낸다. 녹화 중인 세그먼트는 디스크에 기록된 곳까지 읽고, 끝에 닿으면 `end`를 보낸다. 역방향 재생은 v1 범위에 넣지 않는다.

### 6.7 웹

엔진은 `/api/` 밖의 경로를 `<엔진 폴더>\web\`의 정적 파일로 응답한다(`/` → `index.html`). 웹 화면은 위와 같은 API를 쓰고, 영상은 미디어 채널의 프레임을 WebCodecs로 디코드해 그린다. H.265는 브라우저와 하드웨어에 따라 재생되지 않을 수 있으므로, 웹에서는 서브 스트림을 H.264로 설정하는 것을 권장 사항으로 둔다.

## 7. 주요 흐름

### 7.1 라이브
<img src="image/9a3692ab-c1ff-41d8-8342-ae969c6fe227.webp" />

`MainWindow::syncLiveStreams()`는 그대로 "보이는 채널만 연다"는 규칙의 단일 지점으로 남고, RTSP URL 대신 (카메라 ID, 메인/서브)로 `MediaStream`을 열고 닫는다.

### 7.2 재생

1. `GET /recordings/timeline`으로 타임라인에 녹화 구간을 그리고, `GET /events`로 이벤트 마커를 올린다.
2. 사용자가 시각을 고르면 `WS /ws/playback/{id}?start=…`를 연다.
3. 엔진의 `PlaybackSession`이 `RecordingStore`에서 그 시각을 포함하는 세그먼트를 찾아 열고, 키프레임으로 이동해 보낸다. 세그먼트 끝에서는 다음 세그먼트로 넘어가고, 비어 있으면 `gap`을 보낸다.
4. 탐색, 배속, 일시 정지는 같은 연결에 제어 메시지를 보낸다.
5. 타임라인의 현재 위치는 프레임의 `wallClock`으로 표시한다.

### 7.3 장치 검색과 추가

1. `POST /discovery` → `jobId`.
2. 엔진이 엔진 PC의 인터페이스마다 프로브를 보낸다(기존 `bindDiscoverySocket()` 규칙 그대로). 결과가 `discovery.device`로 온다.
3. 사용자가 장치를 고르고 계정을 넣으면 `POST /onvif/probe` → 장치 정보와 프로파일.
4. `POST /cameras` → 엔진이 저장하고, 녹화 세션을 시작하고, `camera.added`를 모든 클라이언트에 보낸다.

검색은 이제 **엔진 PC의 네트워크**에서 이루어진다. 원격 클라이언트에서 검색해도 결과는 서버 쪽 카메라 LAN의 장치다.

## 8. 저장소

근거와 상세는 [database-review.md](database-review.md). 이 구조에서 확정하는 것만 적는다.

- SQLite 유지. 파일은 `config.db`, `index.db`, `analysis.db`로 나눈다.
- `Database` 클래스를 `CameraStore`, `UserStore`, `RecordingStore`, `EventStore`로 나누고 SQL은 그 안에만 둔다.
- 쓰기는 DB 쓰기 스레드 하나가 묶음 트랜잭션으로 한다. 읽기는 스레드별 연결을 쓴다.
- `camera_events`는 정수 키와 UTC 밀리초 정수 시각으로 바꾼다.
- 스키마 버전은 `PRAGMA user_version`으로 관리하고 엔진 시작 시 단계별로 올린다.
- 프레임마다 오는 영상 분석 메타데이터는 DB에 넣지 않는다.

## 9. 보안

| 항목 | v1 | 이후 |
|------|----|------|
| 접속 범위 | 기본은 같은 PC만. 원격 허용은 관리자가 켠다 | |
| 인증 | 토큰, 로그인 실패 제한, 역할별 권한 | 접속 기록(감사 로그) |
| 카메라 비밀번호 | API로 내보내지 않는다. DB에는 평문(지금과 같음) | DPAPI(컴퓨터 범위)로 암호화 |
| 전송 암호화 | 기본은 없음(HTTP). 인증서를 지정하면 별도 포트에서 HTTPS/WSS | 원격은 HTTPS만 받기 (O3) |
| 인터넷 노출 | 직접 노출하지 않는다. 필요하면 앞에 TLS 리버스 프록시나 VPN을 둔다 | |
| 입력 검증 | 모든 요청을 엔진에서 검사. 파일 경로는 클라이언트가 지정하지 못한다(저장 경로 설정 제외, 관리자 전용) | |

## 10. 모듈과 빌드 변경

| 모듈 | 상태 | 내용 | 쓰는 쪽 |
|------|------|------|---------|
| `libs/model` | 신규 | `CameraInfo`, `CameraEvent`, `RecordingInfo`, `UserAccount`(해시 제외) 등 값 타입과 JSON 변환, 미디어 프레임 헤더 인코딩·디코딩. Qt Core만 | 양쪽 |
| `libs/common` | 변경 | 로그, 언어. `AppSettings`를 `EngineSettings`(엔진)와 `ClientSettings`(클라이언트)로 나눔 | 양쪽 |
| `libs/device` | 변경 | 레지스트리, 저장 계층, ONVIF, 검색. `Database` 분할 | 엔진만 |
| `libs/record` | 변경 | `CameraSession`, `SegmentWriter`, `StreamHub`, `StorageCleaner` | 엔진만 |
| `libs/event` | 유지 | 메타데이터 파서 | 엔진만 |
| `libs/playback` | 신규 | `PlaybackSession` | 엔진만 |
| `libs/engine_api` | 신규 | `HttpApi`, `AuthManager`, `EventChannel`, `MediaServer`, `EventBus` | 엔진만 |
| `libs/engine_client` | 신규 | `EngineClient`, `RemoteDeviceRegistry`, `MediaStream` | 클라이언트만 |
| `libs/stream` | 변경 | `StreamReceiver`(디코드), `StreamManager`(수명 관리). RTSP 수신, 헬스 체크, `PlaybackController`의 파일 읽기 제거 | 클라이언트만 |
| `libs/ui_common`, `device_ui`, `settings_ui` | 변경 | `DeviceRegistry`/`OnvifClient`/`AppSettings`/`Database` 직접 사용을 `EngineClient` 경유로 교체 | 클라이언트만 |

의존 규칙:

- **클라이언트 쪽 타깃은 `vms_device`, `vms_record`, `vms_event`, Qt Sql을 링크하지 않는다.** 링크가 되면 설계가 새고 있다는 뜻이다.
- **엔진 쪽 타깃은 Qt Gui, Qt Widgets를 링크하지 않는다.**
- 양쪽이 함께 쓰는 것은 `vms_model`과 `vms_common`뿐이다.

추가 패키지: `pacman -S mingw-w64-x86_64-{qt6-httpserver,qt6-websockets}`. `deploy.bat`에 두 모듈의 DLL과 엔진, `web/` 폴더를 추가한다.

## 11. 구현 계획

단계마다 VMS.exe가 동작하는 상태를 유지한다. 옮기는 동안에는 옛 경로(직접 접속)와 새 경로(엔진 경유)가 함께 있고, 6단계에서 옛 경로를 지운다. 크기는 상대값이다(S < M < L).

### 진행 상태 (2026‑12‑10)

| 작업 | 상태 | 내용 |
|------|------|------|
| 0‑4 | **확인됨** | Qt 6.10.1의 `QHttpServer`가 같은 포트에서 WebSocket 업그레이드를 받는다(`addWebSocketUpgradeVerifier`). 포트는 하나로 확정 |
| 1‑1 | **구현** | `libs/engine_api`: `ApiServer`, `AuthManager`, 오류 형식, `/system/info`, `/auth/login·logout·me` |
| 1‑2 | **구현** | `EventChannel`(`/ws/events`): 권한별 전송, `subscribe`, ping, `session.expired` |
| 1‑3 | **일부** | `GET /cameras`, `GET /cameras/{id}`, `GET /system/status`(간단한 형태), `camera.*` 이벤트. 추가로 `GET /recordings`, `GET /events`, `recording.segment`, `event.camera` |
| 0‑1 | **구현** | `libs/model`: `CameraInfo`, `CameraEvent`, `RecordingInfo`, `UserAccount`와 JSON 변환(`ApiJson`, 양방향)을 `libs/device`·`libs/engine_api`에서 옮김 |
| 1‑4 | **구현** | `libs/engine_client`: `EngineClient`(접속 순서, REST, 이벤트 채널, 1·2·5·10초 재접속, 401 시 재로그인), `RemoteDeviceRegistry`(목록 사본, `DeviceRegistry`와 같은 시그널). 확인용 콘솔 클라이언트 `event_monitor.exe` |
| 1‑5 | **일부** | VMS.exe가 시작할 때 엔진에 붙고(엔진이 뜰 때까지 재시도), 상태 표시줄에 연결 상태를 보이며, 카메라 트리를 엔진에서 받은 목록으로 그린다. 주소는 `settings.ini`의 `client/engineUrl`. **접속 대화상자**: 상태 표시줄의 엔진 표시를 누르면 주소를 바꿀 수 있다(`EngineConnectDialog`: 주소 입력, `GET /system/info`로 테스트, 비우면 이 PC). 주소는 이 PC의 `settings.ini`(`client/engineUrl`)에 남고 바로 다시 접속한다. **엔진 설정 따라가기**: `EngineSettingsMirror`가 접속할 때마다 `GET /settings`를 읽고 `settings.changed`를 따라가, 이 프로세스의 `AppSettings`가 엔진 항목(시스템 이름, 검색 프로토콜, 카메라 기본값, RTSP 설정)을 엔진의 값으로 돌려준다. 그래서 엔진이 다른 PC에 있어도 창 제목·장치 검색·장치 추가가 엔진의 설정을 쓴다. 확인: 이 PC의 파일과 값이 다른 임시 엔진에 VMS.exe와 `device_manager.exe`를 붙여 로그로 확인(값 변경도 따라감). **남은 것**: 로그인 전환(인증 보류), 대화상자를 직접 눌러 보는 확인, 실제로 다른 PC에서 붙여 보는 확인 |
| 인증 | **보류** | 2026‑12‑10 결정: 인증은 나중에 한다. 엔진은 본문 없는 로그인을 어디서 오든 받아 관리자 토큰을 준다(`--require-auth`로 6.2절의 규칙으로 되돌릴 수 있다). 토큰과 권한 검사 코드는 그대로 있으므로 나중에 켜기만 하면 된다. **이 상태에서 `--allow-remote`를 켜면 포트에 닿는 누구나 관리자다** |
| 2‑1 | **구현** | `POST /cameras`, `PUT /cameras/{id}`(부분 수정, 바뀐 것이 없으면 아무것도 하지 않음), `DELETE /cameras/{id}`. VMS.exe의 카메라 추가·수정·삭제(메인 창, 장치 관리, 트리)가 `CameraEditor` 인터페이스를 거쳐 엔진으로 간다. 엔진의 `reload()` 폴링은 기본으로 껐다(`--rescan` 기본값 0): 모든 클라이언트가 API 를 거치므로 필요 없다. DB 를 직접 고치는 프로그램을 쓸 때만 `--rescan <초>`로 켠다 |
| 2‑2 | **구현(형태 다름)** | `POST /onvif/call`: 엔진이 요청마다 독립된 `OnvifClient`로 카메라에 ONVIF 요청 하나를 대신 보낸다(조회, 스트림 주소, PTZ, 네트워크 설정, 재시작). 6.3절의 `/onvif/probe`, `/cameras/{id}/ptz·network·reboot` 대신 이 한 개로 구현했다. 화면의 "장치 추가" 대화상자가 요청을 하나씩 순서대로 보내며 진행하는 구조라, 그 흐름을 바꾸지 않고 엔진으로 옮기기 위함이다. `cameraId`를 주면 엔진이 저장된 계정을 쓰므로, 등록된 카메라용 전용 엔드포인트는 나중에 이 위에 얹을 수 있다 |
| 2‑3 | **구현(형태 다름)** | `POST /discovery`, `GET·DELETE /discovery/{jobId}`, `GET /system/interfaces`, 이벤트 `discovery.device·info·error·finished`. 엔진은 찾은 장치를 합치거나 거르지 않고 종류(`onvif`/`other`)를 붙여 그대로 전하고, 중복 제거는 지금처럼 화면이 한다. `jobId`는 클라이언트가 정해 보낸다(이벤트가 응답보다 먼저 와도 구분되도록) |
| 2‑5 | **일부** | 화면 코드는 `OnvifGateway`/`DiscoveryGateway`/`CameraEditor` 인터페이스만 쓰고, VMS.exe는 엔진용 구현(`RemoteOnvifClient`, `RemoteDeviceDiscovery`, `EngineCameraEditor`)을 넣는다. 장치 관리의 표는 `CameraDirectory` 인터페이스로 엔진의 목록과 스트림 상태를 그리고(`RemoteDeviceRegistry`), 인터페이스 선택 목록도 엔진 PC 것이다(`DiscoveryGateway::requestInterfaces` → `GET /system/interfaces`). 남은 것: 수정 대화상자는 저장된 비밀번호 때문에 아직 로컬 등록부(DB)를 읽고, 미리보기와 라이브는 카메라에 직접 접속한다. `device_manager.exe`는 여전히 엔진 없이 혼자 돈다 |
| 2‑4 | **구현** | 엔진의 `StreamHealthMonitor`(`libs/record`)가 60초마다(`--health <초>`, 0이면 끔) 서브 스트림과, 녹화 세션이 없는 카메라의 메인 스트림을 열어 본다. 녹화 중인 메인 스트림은 열지 않고 녹화 세션의 접속 여부를 그대로 쓴다. 결과는 `camera.status`로 나간다. 프로브(`StreamHealthChecker`)는 엔진이 Qt Gui 없이 링크할 수 있도록 `libs/stream_probe`로 옮겼다. VMS.exe는 자체 헬스 체크를 끄고 엔진의 상태를 표시한다 |
| 0‑3 | **구현·확인** | 중계 시제품. `libs/stream_hub`의 `StreamHub`(스트림별 구독자, 최근 GOP 보관, 느린 구독자는 대기열을 버리고 다음 키프레임부터), `RecordSession`이 받은 영상·오디오 패킷을 허브에 넣음(디스크 쓰기보다 먼저, 기다리지 않음), `libs/engine_api`의 `LiveChannel`(`/ws/live/{cameraId}`), 프레임 형식은 `libs/model/media_frame.h`, 클라이언트 쪽 `MediaStream`(`libs/engine_client`), 시험 프로그램 `stream_tester.exe`. 측정(같은 PC, 2560x1440 H.264 30 fps 약 4 Mbps 1대): 엔진 수신부터 클라이언트 수신까지 평균 0~3 ms, 접속 후 첫 그림까지 약 35 ms(보관 GOP 덕분), 누락 0. 시험 프로그램을 강제 종료하거나 8초 멈춰도 녹화 세그먼트는 끊기지 않았고, 멈췄던 클라이언트는 불연속 표시 1번 뒤 실시간으로 돌아왔다. **6.6절과 다른 점**(시제품 당시. 서브 스트림과 녹화하지 않는 카메라는 아래 3‑1에서 해결): 전송은 아직 메인 스레드에서 한다(4.2절의 전송 스레드는 3단계), 카메라 세션이 다시 만들어지면 연결을 닫는다(`error: stream_closed`, 클라이언트가 다시 붙어야 함) |
| 3‑1, 3‑2 | **구현(형태 다름)** | 필요할 때만 여는 세션: `LiveSessionManager`(`libs/record`)가 서브 스트림과 녹화하지 않는 카메라의 메인 스트림을 첫 구독자가 올 때 열고, 구독자가 없어진 지 10초 뒤 닫는다. `RecordSession`의 이름은 바꾸지 않고 `Config::record = false`(중계만 하는 세션)를 추가했다. 지연 종료는 허브가 아니라 이 관리자가 한다. 이 세션이 붙어 있는 스트림은 헬스 체크가 열어 보지 않고 세션의 접속 여부를 상태로 쓴다 |
| 3‑3 | **구현(전송 스레드는 만들지 않음)** | `/ws/live/{id}?stream=main|sub`, 구독자별 대기열과 건너뛰기. 전송은 메인 스레드에서 한다. **측정(2026‑12‑11)**: 가상 카메라 16대(2560×1440, 30 fps, 약 4 Mbps, 녹화 파일을 `ffmpeg`로 되돌려 보냄)를 10초 세그먼트로 녹화하면서 시청 연결 16개일 때 엔진 전체가 코어 하나의 13%(메인 스레드 5%), 전달 지연 평균 1 ms·최대 25 ms. 48개일 때 28%(메인 15%), 평균 3 ms·최대 약 100 ms. 끊김·건너뛰기 없음. 그래서 전송 스레드는 만들지 않았다. **측정 중 찾아 고친 문제**: 연결이 48개쯤 되면 0.1~0.5초씩 영상이 밀리는 구간이 생겼다. Qt가 쓴 데이터를 "쓸 수 있음" 알림 뒤에야 보내는데, Windows의 Qt 이벤트 루프는 네이티브 메시지가 남아 있는 동안 다른 스레드가 부친 이벤트(허브의 깨우기)를 처리하지 않기 때문이다. 꺼낸 것을 보낸 직후 `flush()`로 바로 쓰게 해서 없앴다(`LiveChannel`, `PlaybackChannel`). **추가**: 메인 루프 감시(`MainLoopWatch`: 0.5초 넘게 응답하지 못하면 걸린 시간과 메인 스레드의 호출 스택을 로그에 남기고, 최댓값을 `/system/status`의 `mainLoopMaxLagMs`로 내보낸다). **실제 카메라 7대(2026‑12‑11)**: 7대를 10초 세그먼트로 녹화하면서 메인 스트림 시청 7개(`stream_tester`)와 VMS.exe 3×3 라이브(서브 7개)를 함께 돌렸다. 80초 동안 세그먼트 56개, 시청 쪽 누락·불연속 0, 전달 지연 평균 0 ms(최대 157 ms), 메인 루프 최대 지연 69 ms, 창 그림에서 7칸 모두 영상 확인. **확인하지 못한 것**: 실제 카메라 16대, 다른 PC에서의 시청(시험은 모두 같은 PC), 몇 시간 이상의 연속 운용. 전송 스레드로 옮길 때의 걸림돌: `QHttpServer`가 넘겨주는 `QWebSocket` 안의 `QTcpSocket`이 그 자식이 아니라서 `moveToThread`로 따라오지 않는다 |
| 3‑4, 3‑5 | **구현** | `StreamReceiver`에 중계 입력(`openRelay`/`setRelayTracks`/`pushRelayFrame`, 스레드는 디코드만)을 추가했고, `StreamManager::setEngineClient`를 주면 `startStream`이 `MediaStream`으로 엔진에서 받는다. VMS.exe의 라이브 화면은 이 경로를 쓴다. 끊기면 2초마다 다시 붙고, 디코드가 밀려 90프레임이 쌓이면 버리고 다음 키프레임부터 받는다. `syncLiveStreams()`는 그대로다. 확인: 같은 서브 스트림을 클라이언트 2개가 봐도 카메라 접속은 1개, 10초 안에 다시 붙으면 세션 재사용(첫 그림 6 ms), 새로 열 때는 약 1.2초, 엔진을 재시작하면 VMS.exe 라이브가 스스로 복구. **칸별 상태 표시(2026‑12‑11)**: 영상이 안 나오는 까닭을 칸에 글로 보여 준다(접속 중 / 카메라에 연결할 수 없어 재접속 중 / 엔진에 연결되어 있지 않음 / 엔진이 거절한 사유). 그림이 없으면 이름 아래에, 멈춘 마지막 그림이 있으면 그 위에 띠로 그린다(`StreamManager::LiveState` → `VideoGrid::setStatusText` → `VideoWidget`). 함께 고친 것: 엔진이 꺼져 있어 미디어 채널 접속이 실패할 때 사유가 전달되지 않던 것(`MediaStream`). 확인: `VMS.exe --live ... --screenshot`으로 정상 / 엔진 종료 뒤 / 닿지 않는 주소의 카메라 / 엔진 재시작 뒤 회복을 창 그림과 로그로 확인. **남은 것**: 오디오 |
| 4‑1 | **일부** | `GET /recordings/timeline?cameraIds=&from=&to=`(2초 이하 틈은 이어 붙이고, 녹화 중인 세그먼트의 끝은 현재 시각)를 추가했다. `/recordings`, `/events`, `recording.segment` 이벤트는 전부터 있다. `/events`는 Playback 탭의 이벤트 마커가 쓴다 |
| 4‑2 | **구현(형태 다름)** | `libs/playback`: `PlaybackService`(세션 최대 16개, DB 조회는 메인 스레드)와 `PlaybackSession`(작업 스레드가 MKV를 읽어 Annex B로 바꾸고 실제 시각에 맞춰 보낸다). 4배속 이상은 키프레임만, 다음 세그먼트가 1.5초 넘게 떨어져 있으면 `gap`, 더 없으면 `end`. 대기열(60개/8 MB)이 차면 버리지 않고 기다린다. **명세와 다른 점**: 1초 앞서 보내기는 하지 않는다. 파일의 실제 길이가 인덱스보다 길면 세그먼트 끝 약 0.5초는 속도 조절 없이 나간다 |
| 4‑3 | **구현** | `PlaybackChannel`(`libs/engine_api`): `WS /ws/playback/{cameraId}?start=&speed=`(Operator 이상), 제어 메시지 `seek`/`speed`/`pause`/`resume`/`step`. 전송은 라이브와 같이 엔진 메인 스레드에서 한다 |
| 4‑4 | **구현** | VMS.exe의 Playback 탭을 엔진 재생으로 다시 만들었다: 카메라·날짜 선택, 24시간 타임라인에 녹화 구간 표시, 누른 시각부터 재생, 일시 정지·한 프레임·0.25~16배속, 라이브 칸 메뉴의 Playback 연결. 파일 직접 열기는 없앴다. 확인: `VMS.exe --engine <url> --playback <카메라>@<ISO 시각>`으로 첫 그림, 빈 구간 건너뛰기, 끝 알림까지 로그로 확인. **이벤트 마커(2026‑12‑11)**: 타임라인을 읽을 때 그날의 `GET /events`도 읽어(`EngineClient::fetchEvents`) 막대 아래쪽에 주황색 표시로 그리고, 가까이 대면 시각·종류·값을 보여 준다. 보고 있는 날에 새 이벤트(`event.camera`)가 오면 바로 추가한다. "◀ 이벤트" / "이벤트 ▶" 버튼은 이전·다음 이벤트의 3초 앞에서 재생을 시작한다. 함께 고친 것: 하루 눈금의 시각 글자가 겹쳐 읽을 수 없던 것(간격을 화면 폭에 맞춰 고름), 짧은 녹화 구간이 1픽셀도 안 되어 보이지 않던 것(최소 2픽셀). 확인: 임시 DB에 이벤트 5건을 넣고 `VMS.exe --playback ... --screenshot <파일>`로 찍은 창 그림에서 표시 위치와 눈금을 확인(시험 카메라는 ONVIF 이벤트를 보내지 않아 실제 이벤트로는 확인하지 못했다). **종류별로 걸러 보기(2026‑12‑12)**: 이벤트 버튼 옆의 선택 목록에 그날 이벤트의 종류(topic)가 채워지고, 하나를 고르면 타임라인의 표시와 이벤트 버튼이 그 종류만 따른다. `GET /events`도 `topic=`(그 글자로 시작하는 종류)을 받는다. 확인: `curl`로 `topic` 결과(전체 5 / `tns1:RuleEngine` 3 / Motion 2 / 없는 종류 0), 창 그림에서 선택 목록. **남은 것**: 화면을 직접 눌러 보는 확인(탐색·배속·이벤트 버튼·종류 선택, 마우스를 댔을 때의 글), 엔진이 밀어 준 이벤트의 실시간 추가, 여러 카메라 동시 재생 |
| 4‑5 | **구현** | `GET /recordings/{id}/file`(운영자 이상): 닫힌 세그먼트 하나를 MKV 그대로 내려보낸다. 파일을 메모리에 올리지 않고 조각내어 보낸다(200 MB 파일을 받는 동안 엔진 메모리 49 MB, 다른 요청 응답 2 ms). 녹화 중인 세그먼트는 409 `recording_in_progress`, 파일이 지워졌으면 410 `file_missing`. 클라이언트: `EngineClient::downloadRecording`, Playback 탭의 "클립 저장..." 버튼(현재 위치의 세그먼트를 이 PC 에 저장, 받는 중에는 같은 버튼이 취소). 확인: `curl`과 `VMS.exe --playback <카메라>@<시각> --export <파일>`로 받은 파일이 원본과 같음(md5). **구간 클립(2026‑12‑12)**: `GET /recordings/export?cameraId=&from=&to=`(운영자 이상, 최대 1시간, 동시에 2개)가 구간에 걸친 닫힌 세그먼트들을 재인코딩 없이 MKV 하나로 묶어 내려보낸다(`libs/playback`의 `ClipExporter`, 작업 스레드). 시작은 요청 시각 바로 앞의 키프레임, 끝은 요청 시각이고, 이어진 세그먼트는 시각을 이어 붙이며 실제로 비어 있던 구간은 그만큼 건너뛴 시각으로 남긴다. 녹화 중인 세그먼트는 넣지 않고, 중간에 코덱이 바뀌면 거기서 끝낸다. 엔진 PC의 임시 폴더(`%TEMP%/vms_engine_export`)에 만든 뒤 보내고 지운다(엔진 시작 때 남은 것 정리). 실제로 담긴 구간은 응답의 `X-Clip-Start`/`X-Clip-End` 헤더. 오류: `invalid_time_range`, `range_too_long`, `no_recording`(404), `recording_in_progress`(409), `export_busy`(503), `export_failed`. 클라이언트: `EngineClient::downloadClip`, Playback 탭의 "클립 저장..."이 시작 시각(기본: 현재 위치)과 길이(10초~60분)를 묻고 그 구간을 받는다. 확인(세그먼트 4개, 가운데 15초 빈 구간이 있는 녹화): 두 세그먼트에 걸친 20초·빈 구간을 낀 30초·전체 구간의 길이와 패킷 수, `ffmpeg`로 끝까지 디코드해 오류 없음, 오류 응답 4종, 임시 파일이 남지 않음, `VMS.exe --playback ... --export <파일> --export-seconds 30`으로 저장(구간 없음일 때 빈 파일을 남기지 않음). 만드는 데 걸린 시간은 30 MB에 0.3초. **확인하지 못한 것**: 수백 MB~GB 크기의 구간(걸리는 시간, 임시 폴더의 여유 공간), 오디오가 있는 녹화, H.265, 대화상자를 직접 눌러 보는 확인, 받는 도중 취소했을 때 엔진 쪽 작업이 끝까지 도는 것(멈추게 하지 않았다). **`?token=`과 이어 받기(2026‑12‑12)**: 두 내려받기 경로(`/file`, `/export`)는 `Authorization` 헤더가 없으면 주소의 `?token=`을 받는다(브라우저의 링크용. 다른 REST 경로는 헤더만 받는다). `/recordings/{id}/file`은 `Range` 하나(`bytes=a-b`, `a-`, `-n`)를 받아 206으로 답하고, 범위가 파일 밖이면 416, 범위가 여럿이면 전체를 보낸다. 확인: `curl`로 받은 조각이 원본의 같은 위치와 같음, 3 MB까지 받다 만 파일을 `curl -C -`로 이어 받아 원본과 같음, 토큰 없음·틀린 토큰 401, `/auth/me?token=`은 401. **남은 것**: 만드는 동안의 진행률, MP4 로 내보내기, `/export`의 이어 받기 |
| 5‑1 | **구현(형태 다름)** | `GET·PUT /settings`(6.4절의 Settings 형식, 보낸 항목만 변경, 하나라도 틀리면 아무것도 바꾸지 않음)와 이벤트 `settings.changed`. 응답과 이벤트는 `{ settings, changed, restartRequired }`이고, 녹화 폴더·세그먼트 길이·API 포트·원격 허용은 엔진이 시작할 때만 읽으므로 `restartRequired`가 켜진다. **명세와 다른 점**: `AppSettings`를 두 클래스로 나누지 않았다. 대신 엔진 항목의 JSON 변환(`engineJson`/`applyEngineJson`)과, 파일을 건드리지 않는 메모리 사본(`AppSettings::Detached`)을 넣었다. 설정 파일 위치도 그대로다(0‑2) |
| 5‑2 | **구현** | `GET·POST /users`, `PUT·DELETE /users/{id}`, `PUT /auth/password`. 이름 중복(`user_exists`), 비밀번호 8자 미만(`password_too_short`), 자기 삭제(`cannot_delete_self`), 로그인을 요구하는 동안 마지막 관리자 끄기·강등·삭제(`last_admin`), 관리자 없이 로그인 켜기(`no_administrator`)를 엔진이 막는다. 사용자를 고치거나 지우면 그 사용자의 세션을 닫는다. 명세에 없던 `GET /system/storage`(엔진 PC의 드라이브와 녹화 합계)를 추가했다 |
| 5‑3 | **일부** | 설정 화면(`SystemSettingsWidget`, VMS.exe의 탭과 `system_settings.exe`)이 엔진에서 읽고 엔진에 저장한다. 사용자 페이지는 `/users`, 저장 공간 페이지의 드라이브 표는 `/system/storage`를 쓴다. 엔진에 붙어 있지 않으면 화면이 잠기고, 다른 화면이 바꾼 설정은 `settings.changed`로 바로 반영된다. 이 PC의 `settings.ini`에 쓰는 것은 언어와 "시작 시 최대화"뿐이다. 확인: 임시 설정 파일(`--settings`)과 임시 DB로 띄운 엔진에 `system_settings.exe --apply-once`와 VMS.exe를 붙여 로그로 확인. **남은 것**: 로그인 대화상자(아직 로컬 DB), 화면을 직접 눌러 보는 확인(사용자 추가·수정 대화상자), 녹화 폴더 "찾아보기"가 이 PC의 폴더를 보여 주는 것. **엔진 상태 화면**을 추가했다(`EngineStatusPage`, 설정 화면의 마지막 페이지): 보이는 동안 2초마다 `GET /system/status`를 읽어 버전, 가동 시간, 실행 방식(콘솔/서비스), 포트와 원격 허용, 카메라·녹화·라이브·재생·클라이언트 수, 엔진 PC의 녹화 폴더·DB·로그 경로를 보여 준다 |
| 6‑1 | **일부** | VMS.exe와 `device_manager.exe`에서 로컬 `DeviceRegistry`/DB와 직접 RTSP 라이브·헬스 체크를 없앴다. `StreamManager`는 중계 전용(`CameraDirectory` + `EngineClient`)이고, `DeviceManageWidget`은 인터페이스 네 개만 쓴다(직접 DB 쓰기 대체 경로 삭제). `device_manager.exe`도 엔진 클라이언트가 되어 VMS.exe와 같이 띄울 수 있다. 화면은 저장된 카메라 비밀번호를 모른다: 수정 대화상자는 비밀번호 칸을 비워 두면 엔진에 등록된 계정으로 ONVIF를 부르고(`cameraId`), 미리보기는 엔진 중계로 받고, 저장할 때 `password`를 보내지 않는다. `vms_stream`, `vms_device_ui`의 `vms_device` 링크를 제거했다. 확인: 임시 엔진에 `device_manager.exe`(목록 7대 수신)와 `VMS.exe --live`(중계 첫 그림), `cameraId`만 준 ONVIF 호출. **남은 것**: VMS.exe와 `system_settings.exe`는 로그인 대화상자 때문에 아직 `vms_device`(Qt Sql)를 링크한다(인증을 엔진으로 옮길 때 제거). 비밀번호를 입력했을 때의 미리보기는 카메라에 직접 붙는다. 화면을 직접 눌러 보는 확인(수정 대화상자). 안 쓰는 `PlaybackController`/`VideoDecoder`는 지웠다(2026‑12‑11) |
| 6‑2 | **구현(설치는 미확인)** | `apps/engine/engine_service.cpp`: `--install`(LocalSystem, 자동 시작, 죽으면 5초 뒤 재시작), `--uninstall`, `--service`, `--service-name`. 서비스 계정의 `%APPDATA%`가 달라서 등록할 때의 데이터 폴더를 `--data-dir`로 명령줄에 넣고, 녹화 폴더 기본값도 설정에 적어 둔다. 중지·시스템 종료 요청을 받으면 세그먼트를 닫고 끝낸다. 엔진 로그에 시각을 붙이고 지난 실행의 로그를 남기며 10 MB마다 회전한다(5개). 확인: `--data-dir`, 로그 회전, 콘솔에서 `--service`를 쳤을 때의 거절, 관리자 권한 없는 `--install`의 거절. **확인하지 못한 것**: 실제 서비스 등록·시작·중지·강제 종료 후 재시작·재부팅(개발 PC에 서비스를 설치하지 않았다) |
| 6‑3 | **구현(규칙 추가는 미확인)** | 설정 화면(네트워크 / ONVIF → 엔진 접속)에 API 포트와 "다른 PC의 접속 허용"을 넣었다(둘 다 엔진을 다시 시작해야 반영). `apps/engine/engine_firewall.cpp`: 엔진이 시작할 때 포트별 규칙 `VMS Engine (TCP <포트>)`(실행 파일 지정, 도메인·개인 네트워크)을 `netsh`로 넣거나 뺀다. 관리자 권한(서비스)일 때만 바꾸고, 아니면 있는지 확인만 하고 직접 넣을 명령을 로그에 남긴다. 엔진이 넣은 규칙의 포트를 `settings.ini`(`api/firewallRulePort`)에 적어 두어 포트 변경·허용 끄기·`--uninstall` 때 그 규칙만 지운다. `GET /system/status`에 `api: { port, allowRemote, requireAuth, firewall }`(지금 돌고 있는 값, `firewall`은 `local`/`open`/`missing`/`unknown`)를 추가했고 설정 화면이 이를 보여 준다. 확인: 일반 권한에서 `missing` 판정과 로그, 화면의 상태 표시, 설정 저장. **확인하지 못한 것**: 관리자 권한에서 규칙 추가·제거, 다른 PC에서의 실제 접속. 규칙 이름으로만 확인하므로 Windows의 "액세스 허용" 창으로 생긴 프로그램 규칙이 있어도 `missing`으로 나온다 |
| 6‑4 | **일부** | `deploy.bat`이 엔진·도구 실행 파일을 모두 `windeployqt`에 넘긴다(HttpServer, WebSockets, Sql, tls·sqldrivers 플러그인). Release 빌드로 실제 배포 폴더를 만들어 다른 PC에서 실행해 보지는 않았다 |
| 7 | **시작(정적 파일 제공)** | 웹 화면은 `frontend/`의 Vue 3 + Vite + TypeScript 프로젝트로 따로 만들고 있다(미결정 O5는 이것으로 정해짐). 엔진 쪽: `/api/` 밖의 GET을 실행 파일 옆 `web/` 폴더의 파일로 답한다(`ApiServer::handleOther`, 옵션 `--web-dir <폴더|none>`). 확장자 없는 경로(`/playback` 등 화면 안의 경로)는 `index.html`로 답하고, 폴더 밖으로 나가는 경로는 거절한다. `/assets/`는 오래 캐시, 나머지는 매번 확인. 빌드할 때 `frontend/dist`가 있으면 `build/web/`으로 복사하고(`copy_web`, npm은 돌리지 않는다) `deploy.bat`도 `deploy/web/`으로 복사한다. 확인: `curl`로 파일·화면 경로·없는 파일·폴더 탈출 시도·캐시 헤더. **확인하지 못한 것**: 브라우저에서 화면이 실제로 뜨고 영상이 나오는지. **HTTPS(2026‑12‑11)**: `--tls-cert <파일>`(PEM 인증서 + `--tls-key <PEM 키>`, 또는 키가 든 `.pfx`/`.p12`. 키 암호는 환경 변수 `VMS_TLS_KEY_PASSWORD`)을 주면 `--tls-port`(기본 8643)에 같은 API·웹 화면·WebSocket을 HTTPS/WSS로도 연다(`ApiServer::startTls`, `QSslServer`를 같은 `QHttpServer`에 하나 더 붙임). HTTP 포트는 그대로다. 인증서나 키를 읽지 못하면 HTTPS만 꺼지고 엔진은 계속 돈다. `/system/status`의 `api.tlsPort`(0이면 꺼짐). 확인(자체 서명 인증서, 같은 PC): `curl`로 REST·웹 파일·화면 경로·녹화 내려받기(md5 동일), WSS로 이벤트 채널 접속과 재생 프레임 수신(TLS 1.3), RSA·EC 키와 `.pfx`, 틀린 암호·없는 파일·키 누락·맞지 않는 키일 때의 로그와 HTTP 유지. **확인하지 못한 것**: 브라우저에서의 동작(자체 서명 인증서 경고를 넘긴 뒤 WebCodecs가 켜지는지 포함), 다른 PC에서의 접속. **남은 것**: 인증서를 엔진이 만들어 주지 않는다, 설정 화면 항목 없음(명령줄만), HTTPS 포트의 방화벽 규칙은 확인만 하고 넣지 않는다, VMS.exe(`EngineClient`)는 자체 서명 인증서를 믿는 옵션이 없어 `https://` 주소로는 붙지 못한다, HTTP 포트를 닫는 옵션 없음, 로그인 |
| 1‑6 | **일부(클래스·파일 분할)** | `Database`를 테이블별 저장 계층 `CameraStore`·`UserStore`·`RecordingStore`·`EventStore`(`libs/device/*_store.*`)로 나눴다. SQL은 저장 계층에만 있고, `Database`는 파일을 열고 테이블을 만든 뒤 `cameras()`/`users()`/`recordings()`/`events()`로 내어 준다. 쓰는 쪽은 필요한 계층만 받는다(`AuthManager`·`LoginDialog`는 `UserStore`, `PlaybackService`·`StorageCleaner`는 `RecordingStore`). 동작과 파일·스키마는 그대로다(네 계층이 같은 연결을 쓴다). 확인: 임시 DB로 카메라 추가·수정·삭제, 사용자 추가·중복 거절·수정·로그인·삭제, 녹화·타임라인·이벤트 조회, 파일 내려받기, 재생, 실제 카메라 1대 녹화(세그먼트 행 생성·마감). **파일 분할(2026‑12‑11)**: `config.db`(cameras, users)와 `index.db`(recordings, camera_events)로 나눴다. 연결도 둘이고 각 파일에 `PRAGMA user_version`(지금 1)을 둔다. `Database::open()`은 예전 경로(`vms.db`)를 그대로 받아 같은 폴더의 두 파일 이름을 정한다(다른 이름의 `--db x.db`는 `x.config.db`/`x.index.db`). 새 파일이 비어 있고 예전 파일이 있으면 처음 열 때 한 트랜잭션으로 복사한다. 예전 파일은 고치거나 지우지 않고 그 뒤로 쓰지 않는다. 복사에 실패하면 새 파일을 남기지 않고 엔진이 뜨지 않는다(빈 DB 로 뜨지 않게). 로그인 대화상자는 `config.db`만 연다. `/system/status`에 `indexDatabase`를 추가했다. 확인(임시 파일): 복사 뒤 행 수 일치(카메라 7, 사용자 1, 녹화 8, 이벤트 5)와 예전 파일의 md5 불변, 두 번째 실행에서 다시 복사하지 않음, 복사 뒤 추가한 카메라와 실제 카메라 녹화 행이 새 파일에만 들어감, 깨진 예전 파일일 때 엔진이 오류로 끝나고 새 파일이 남지 않음, 예전 파일이 없을 때 빈 파일 생성. **되돌리기**: `config.db`·`index.db`를 지우면 다음 실행 때 `vms.db`에서 다시 복사한다(그사이 바뀐 것은 잃는다). **스키마 올리기와 `camera_events`(2026‑12‑12)**: 파일마다 버전을 따로 세고(`config.db` 1, `index.db` 2) 열 때 한 단계씩 올린다. 단계 하나가 한 트랜잭션이라 실패하면 예전 버전 그대로 남고 엔진은 뜨지 않는다. 프로그램이 아는 것보다 높은 버전의 파일은 열지 않는다. `index.db` 2에서 `camera_events`를 정수 키(`id INTEGER PRIMARY KEY`)와 UTC 밀리초 정수 시각(`time_ms`, `device_time_ms`)으로 바꿨다. 있던 행은 시각 순으로 옮긴다. API의 이벤트 `id`는 여전히 문자열이고 값만 UUID에서 숫자로 바뀐다. 확인(임시 파일): 버전 1 파일의 변환(5행, `GET /events` 결과의 시각·순서 동일), 두 번째 실행에서 다시 하지 않음, 예전 단일 파일에서 복사 → 변환이 한 번에 이어짐, 새 행 저장과 구간 조회(임시 시험 프로그램), 더 높은 버전의 파일 거절, 표가 없어 변환이 실패할 때 버전 1 그대로 남음. **확인하지 못한 것**: 실제 카메라 이벤트의 저장(시험 카메라가 ONVIF 이벤트를 보내지 않는다), 수백만 행일 때 변환에 걸리는 시간. **남은 것**: `analysis.db`, DB 쓰기 스레드와 묶음 트랜잭션 |
| 분석 1 | **구현(주기 캡처까지)** | 지능형 검색([intelligent-vms-concept.md](intelligent-vms-concept.md))의 첫 단계(2026‑12‑12). `libs/analysis`의 `CaptureScheduler`가 채널마다 설정한 간격(기본 30초, **기본은 꺼짐**)으로 프레임 한 장을 남긴다. 녹화 중인 카메라는 이미 받고 있는 메인 스트림에서 허브가 보관한 최근 키프레임 한 장만 디코드하므로 카메라 접속이 늘지 않는다. 녹화하지 않는 카메라는 서브 스트림을 잠깐 연다. 분석용 JPEG(긴 변 1280 이하)와 320px 썸네일을 `analysis.db` 옆 `captures/` 폴더에 쓰고, 행은 세 번째 DB 파일 `analysis.db`의 `captures`에 넣는다(상태 `queued`, 분석 결과 열은 비어 있음). 보존 기간(기본 90일)이 지나면 지우고, 분석용 이미지는 24시간 뒤 지운다(썸네일은 남김). API: `GET /captures`, `GET /captures/{id}/thumbnail·image`, 이벤트 `capture.created`, `/system/status`의 `capture`, 설정 `analysis.captureEnabled·captureIntervalSeconds·retentionDays`(바꾸면 10초 안에 반영, 재시작 불필요). 확인(실제 카메라 7대, 임시 DB): 녹화 없이 10초 간격으로 서브 스트림 캡처(30초에 20장, 실패 0, 800×450), 1대를 녹화하면서 그 카메라는 메인에서(1280×720) 나머지는 서브에서 캡처하고 녹화 세그먼트는 끊기지 않음, 그림을 직접 열어 확인, 목록·그림 API와 오류(401/404/410), `capture.created` 수신, 설정으로 켜고 끄기, 보존 기간이 지난 행과 하루 지난 이미지 정리, 메인 루프 최대 지연 58 ms. **확인하지 못한 것**: 16채널, 몇 시간 이상 돌렸을 때의 디스크 사용량, H.265 카메라, 카메라가 끊겼을 때의 경고와 회복. **남은 것**: Analyzer 호출과 결과 저장(개발 PC에 Ollama 가 없다), 채널별 켜기·간격, 변화 없는 장면 건너뛰기, 설정 화면 항목, 검색 |
| 분석 2 | **구현(가짜 Analyzer 로만 확인)** | Analyzer 호출(2026‑12‑12). `AnalysisQueue`가 분석 전(`queued`)인 캡처를 오래된 것부터 한 장씩 `POST <analysis.analyzerUrl>/v1/analyze`로 보낸다(주소가 비어 있으면 쉰다, 기본값). 응답은 엔진이 다시 검사하고(`AnalysisResult`: 스키마 버전, `frame`이 보낸 이미지와 같은지, 요약, 객체 종류. 이미지 밖의 `bbox`는 버리고 `region`은 `bbox` 중심으로 다시 계산) `captures`의 분석 열과 `objects` 표(`analysis.db` 버전 2)에 저장한 뒤 분석용 이미지를 지운다. 접속 실패·시간 초과·429·5xx 는 캡처를 그대로 두고 2초→60초로 늘려 가며 다시 시도하고, 틀린 답은 3번 해 보고 `failed`로 넘어간다. API: `GET /captures/{id}`(분석 결과 전체 포함), 이벤트 `capture.analyzed`, `/system/status`의 `analyzer`. 시험 도구 `tools/fake_analyzer.py`(계약대로 지어낸 장면을 답한다). 확인(실제 카메라 7대의 캡처, 가짜 Analyzer): Analyzer 가 꺼져 있을 때 `unreachable`과 대기, 켠 뒤 밀린 92장을 약 30초에 처리(장당 300 ms 지연을 준 상태), 저장된 행과 객체(틀리게 온 `region` 보정, `bbox` 없는 객체), 503 일 때 대기 유지, `frame`이 틀린 답은 3번 뒤 `failed`, 처리 뒤 분석용 이미지 삭제(410). 함께 고친 것: 키프레임 간격이 캡처 간격보다 긴 카메라에서 같은 프레임이 두 번 캡처되던 것. **확인하지 못한 것**: 실제 VLM(Gemma)과의 연동 전부(응답 형식, 걸리는 시간, 처리량). **실제 Analyzer 가 생기면 손볼 곳은 코드의 `TODO(analyzer)`**(동시 요청 수, 시간 제한, 프롬프트 버전, 밀렸을 때의 순서, 임베딩, 상태 조회, enum 어휘 검사, 인증)와 `tools/fake_analyzer.py` 머리말의 메모. **남은 것**: Analyzer 서비스 자체, 임베딩과 검색(`TODO(search)`), 설정 화면 항목, 화면 |
| 분석 3 | **구현(구조화 검색)** | `POST /search`(운영자 이상, 2026‑12‑12): 분석된 캡처를 시간 범위, 카메라, 객체 조건(종류·행동·방향·위치·속성), 키워드, 장면 조건으로 찾고, 같은 카메라에서 시간이 이어지는 매치(기본 90초 이내)를 이벤트 하나로 묶어 최근 것부터 돌려준다. 이벤트마다 대표 캡처(가장 이른 것)와 그 객체들(`bbox` 포함)이 실린다. 객체 조건은 조건마다 그것을 만족하는 객체가 그 캡처에 있어야 하고, `attributes.color`는 차량 색과 상·하의 색 어디에든 맞으면 된다. 요청의 모양은 Analyzer 의 `/v1/parse_query` 응답을 따랐으므로, 자연어 검색은 그 호출을 앞에 붙이면 된다(`TODO(analyzer)`). 점수는 아직 없고 시간 순이다(`TODO(search)`: FTS5, 벡터, RRF). 확인(가짜 Analyzer 로 분석한 176장): 조건 13가지의 결과 수가 DB 를 직접 센 값과 일치(색, 종류+속성, 두 객체 동시, 행동+위치, 키워드, 카메라, 장면), 묶기(176장 → 14개 이벤트, 합계 일치), 틀린 조건·범위의 400, 토큰 없음 401. **확인하지 못한 것**: 수십만 행에서의 응답 시간(N‑03: 30일치에서 2초), 실제 모델의 결과로 한 검색 품질. **남은 것**: 자연어 질의, 임베딩·재검증, `EngineClient`와 화면(AI Search 탭) |
| 분석 4 | **구현(검색 화면)** | VMS.exe의 "AI 검색" 탭(`AiSearchView`, 2026‑12‑12): 기간·카메라·대상·색·행동·키워드를 골라 `POST /search`를 부르고(`EngineClient::searchCaptures`), 이벤트마다 썸네일(객체 상자 표시)·카메라·시각·요약을 보여 준다. 결과를 두 번 누르면 재생 탭이 그 시각부터 재생한다. 시스템 설정에 "AI 분석" 페이지(`AnalysisSettingsPage`: 캡처 켜기·간격·보관 기간·Analyzer 주소, 현재 상태 표시)를 넣었다. 실행 옵션 `VMS.exe --ai-search <키워드>`, `system_settings.exe --screenshot`. 가짜 Analyzer 결과가 든 임시 DB로 화면을 찍어 확인했다. 자연어 입력 칸은 아직 없다(`TODO(analyzer)`: `/v1/parse_query`). 결과 누르기와 설정 값 손으로 바꾸기는 눌러 보지 못했다. |
| 분석 5 | **구현(자연어 검색, 가짜 해석기)** | `POST /search/query`(2026‑12‑12): 문장을 `QueryParser`(`libs/analysis`)가 Analyzer의 `/v1/parse_query`로 보내 조건으로 바꾸고 같은 검색을 돌린다. 답은 그대로 믿지 않고 고쳐 쓴다(기간 없으면 최근 30일, 모르는 카메라·속성은 뺌). VMS.exe AI 검색 탭 맨 위에 질문 칸을 넣었고, 엔진이 이해한 조건을 한 줄로 보여 주며 아래 조건 칸에도 채운다. 실행 옵션 `VMS.exe --ai-query <문장>`. **해석은 `tools/fake_analyzer.py`의 단어표 흉내로만 확인했다**(LLM 아님). 실제 LLM이 붙으면 할 일은 `TODO(analyzer)`: 응답 시간, 어휘 검사, `free_text` 임베딩 검색, 0건일 때 조건 완화, `/v1/verify`. |
| 분석 6 | **구현(변화 없는 장면 건너뛰기)** | 주기 캡처가 장면을 그 카메라의 마지막으로 남긴 캡처와 견주어(64×36 칸의 밝기, 3칸 이상 달라져야 "변화") 같으면 파일도 행도 만들지 않는다(2026‑12‑12). 설정 `analysis.skipUnchanged`(기본 켜짐), `analysis.unchangedKeepSeconds`(기본 600: 그래도 남기는 간격), 상태 `capture.unchanged`. 화면에 박힌 시계 글자는 카메라마다 "자주 바뀌는 칸"으로 익혀 비교에서 뺀다. 실제 카메라 7대(새벽)로 확인: 정적인 5대는 학습 뒤 모두 건너뛰고, 사람이 있는 2대는 움직일 때만 남겼다. 놓치는 장면(작은 객체, 어두운 곳)은 재지 못했다: 평가셋이 생기면 임계값을 다시 맞춘다. |
| 분석 7 | **구현(키워드 색인)** | 키워드 검색을 `LIKE`에서 FTS5로 바꿨다(2026‑12‑12, `analysis.db` 스키마 3: `captures_fts(summary, tags)`, 기존 분석 결과도 변환 때 색인한다). 낱말 단위이고 영어 어형을 줄여 맞춘다(`walking`으로 "walks"를 찾는다), 여러 낱말은 구로 찾는다. 키워드가 있으면 이벤트에 `score`(BM25)가 붙고 `POST /search`의 `"sort": "relevance"`로 점수 순 정렬을 고를 수 있다(기본은 최근 순). 확인: 기존 176장 변환, 새로 분석한 309장 색인, 검색 13가지. 점수의 품질은 가짜 Analyzer의 네 가지 장면뿐이라 볼 수 없었다. 벡터 검색과 RRF는 남아 있다(`TODO(search)`). |
| 분석 8 | **구현(카메라별 분석 켜기)** | 카메라마다 AI 분석(주기 캡처) 대상에서 뺄 수 있다(2026‑12‑12): `cameras.analysis`(`config.db` 스키마 2, 기본 켜짐), 카메라 JSON의 `analysis`(GET, POST/PUT), 카메라 추가·수정 창의 "AI 분석에 포함" 체크. 끄면 그 카메라는 캡처하지 않고 녹화·라이브는 그대로다(녹화 세션을 다시 만들지 않는다). API로 끄기·켜기·재시작 뒤 유지를 실제 카메라로 확인했다. 수정 창의 체크는 눌러 보지 못했다. |
| 분석 9 | **코드만(실제 Analyzer 서비스)** | `analyzer/analyzer_service.py`(2026‑12‑12): Ollama의 그림 모델을 불러 계약(concept 7절)의 `/v1/analyze`, `/v1/parse_query`, `/v1/health`를 구현한 파이썬 파일 하나(표준 라이브러리만, 설치 없음). 출력은 Ollama의 `format`(JSON 스키마)으로 강제하고, 모델의 0~1000 좌표를 보낸 이미지의 픽셀 `bbox`로 바꾸며, 어휘 밖의 값은 `unknown`으로 정리한다. **개발 PC에 Ollama가 없어 실제 모델로는 한 번도 돌리지 못했다.** `tools/fake_ollama.py`(정해진 답)를 상대로 단독 시험과 엔진 왕복(23장 분석·저장, 문장 해석)만 확인했다. 처음 실제로 돌릴 때 볼 것은 파일 맨 위의 `TODO(analyzer)` 목록에 있다. `/v1/embed`, `/v1/verify`는 501. |
| 분석 10 | **구현(Analyzer 상태 점검)** | 엔진이 Analyzer의 `GET /v1/health`를 30초마다(주소를 바꾸면 바로) 읽어 `GET /system/status`의 `analyzer.health`로 내어 주고, 시스템 설정 > AI 분석의 "서비스" 줄에 보여 준다(2026‑12‑12): 준비됨(모델 이름) / 모델이 Ollama에 없음(`ollama pull` 안내) / Analyzer가 Ollama에 못 닿음 / Analyzer가 응답 없음. 보낼 캡처가 없어도 상태를 알 수 있다. 가짜 Ollama로 네 상태를 모두 확인했다. |
| 분석 11 | **구현(Analyzer 평가 도구)** | `tools/analyzer_eval.py`(2026‑12‑12, 표준 라이브러리만): VMS 없이 그림들(`--images` 폴더/글롭, `--limit`으로 고르게 뽑음)과 질문들(`--queries`, 기본 11개: 한·영·중)을 Analyzer에 보내 HTML 보고서 한 장을 만든다. 요약(성공/실패, 한 장의 시간 평균·중앙값·95 %·최대, 그 속도로 감당되는 채널 수, 객체 종류, 상자 없는 객체, `unknown` 비율), 그림마다 상자를 겹쳐 그린 결과, 질문마다 해석된 기간·객체·키워드. `--labels`(파일 이름 → 있어야 할 종류·색·조명)를 주면 맞은 비율도 낸다. 종료 코드: 0 전부 성공, 1 실패한 그림 있음, 2 Analyzer에 못 닿음. 실제 모델을 처음 붙이는 날과 모델·프롬프트를 바꿀 때 쓰는 도구이며, **가짜 Ollama를 상대로만 돌려 봤다**(6장 성공, 채점 4/5, 422 실패 모드). 객체 단위 채점(상자 IoU 등)은 `TODO(analyzer)`. |
| 분석 12 | **구현(AI 검색 탭의 정렬)** | AI 검색 탭의 키워드 칸 옆에 정렬 선택(최근 순 / 관련도 순)을 두었다(2026‑12‑12). 관련도 순은 `POST /search`의 `sort: relevance`를 보내고 결과 줄에 "일치도"(이벤트의 `score`)를 보여 준다. 키워드가 없으면 엔진이 점수를 내지 않으므로 최근 순 그대로다. `POST /search/query`도 `sort`를 받는다(질문으로 검색할 때 같은 선택이 쓰인다). 시험용 실행 옵션 `--ai-sort relevance`. 스크래치 DB에서 캡처 3장의 설명을 바꿔 순서가 뒤집히는 것을 API와 스크린샷으로 확인했다(가짜 분석기의 장면은 네 종류뿐이라 그대로는 점수가 같다). 순서가 실제로 "더 잘 맞는" 순인지는 실제 모델의 설명이 쌓여야 볼 수 있다. |
| 분석 13 | **구현(카메라별 캡처 간격)** | `cameras.capture_interval`(config.db 스키마 3, 초, 0 = 시스템 설정의 간격; 2026‑12‑12). 카메라 JSON의 `captureIntervalSeconds`(GET, POST/PUT; 0 또는 5~3600, 그 밖은 400), 카메라 추가·수정 창의 "캡처 간격" 칸. `CaptureScheduler`가 카메라마다 자기 간격으로 돌고, 바뀌면 재시작 없이 바로 따른다(녹화 세션은 끊지 않는다). 실행 옵션 `--capture`는 시험용이라 모든 카메라를 덮는다. 실제 카메라 6대로 확인: 5초로 둔 한 대만 75초에 13장, 나머지는 2장(30초), 잘못된 값 거절, 재시작 뒤 값 유지, 스키마 2 → 3 이행. 창의 칸을 손으로 눌러 보지는 않았다. |
| 분석 14 | **구현(AI 검색 결과의 상세 보기)** | AI 검색 탭의 결과 목록 오른쪽에 상세 칸을 두었다(2026‑12‑12). 결과를 고르면(검색 뒤에는 첫 결과가 자동으로 골라진다) `GET /captures/{id}`로 저장된 분석 문서를 받아 썸네일(객체 상자에 번호), 요약, 장면(장소·밝기·날씨·혼잡도), 객체마다의 행동·방향·위치와 모든 속성(성별, 연령, 상·하의 색과 종류, 소지품, 차종...), 이벤트, 이상 상황, 모델·프롬프트 버전을 보여 주고 "이 시각부터 재생" 버튼을 둔다. 번역이 있는 값(종류·색·행동)만 화면 말로 바뀌고 나머지는 어휘의 영어 그대로다. 묶인 이벤트는 가장 이른 캡처 한 장만 보여 준다. 가짜 분석기의 결과로 스크린샷 확인(결과 있음 / 없음). 다른 결과를 눌러 바꾸는 것과 재생 버튼은 눌러 보지 않았다. |
| 분석 15 | **구현(분석 결과 → 카메라 이벤트)** | 분석 문서의 `events[]`와 `anomaly`를 `camera_events`에 넣는다(`AnalysisQueue::storeEvents`, 2026‑12‑12): topic `ai:Analysis/Event/<이름>`, `ai:Analysis/Anomaly`, 시각 = 캡처 시각, source `capture=<id>`, data = 이상 상황의 이유 또는 장면 요약. 카메라가 보낸 이벤트와 같은 표라서 `GET /events`(`topic=ai:`로 AI 것만), `event.camera` 푸시, 재생 탭의 타임라인 표시·이전/다음 이벤트·종류 필터가 그대로 쓰인다. 가짜 분석기(`--anomaly-every 5`)로 75장을 분석해 이상 상황 15건·person_passing 20건이 저장되고 `GET /events`의 topic 필터로 나오는 것, VMS.exe의 타임라인이 그 12건을 읽는 것(로그)을 확인했다. 그 시각에 녹화가 없어 타임라인 표시를 화면으로 보지는 못했다(표시 그리기 자체는 6‑이벤트 단계에서 확인). 실제 모델이 같은 이벤트를 캡처마다 되풀이하면 표시가 너무 많아질 수 있다: `TODO(analyzer)`(N초 안 중복 제거, 남길 이름 고르기). |
| 분석 16 | **확인(녹화 중인 카메라의 전체 경로)** | 코드 변경 없음(2026‑12‑12). 실제 카메라 한 대를 스크래치 저장소에 30초 세그먼트로 녹화하면서 캡처(5초) → 가짜 분석기 → 이벤트 → 재생까지 한 번에 돌렸다. 녹화 중인 카메라의 캡처는 **메인 스트림**에서 나왔고(`source = main`, 85초에 17장, 카메라에 추가 접속 없음), 나머지 다섯 대는 서브 스트림. 분석 98장 실패 0, 메인 루프 최대 지연 16 ms, 녹화 세그먼트는 끊김 없이 이어졌다. VMS.exe `--playback`으로 AI 이벤트 시각의 녹화가 재생되고 타임라인이 이벤트 5건을 읽어 이벤트 버튼·종류 필터가 켜졌다. **남은 문제:** 타임라인이 하루 전체(1픽셀 ≈ 1분)라서 몇 분 안에 몰린 이벤트 표시는 재생 위치 선에 가려 구별되지 않는다. 타임라인 확대가 필요하다. 게이팅(바뀌지 않은 장면 건너뛰기)을 메인 스트림 경로에서 돌려 보지는 않았다. |
| 분석 17 | **구현(타임라인 범위)** | 재생 탭 타임라인의 보이는 범위를 좁힐 수 있게 했다(2026‑12‑12). 휠 확대는 전부터 있었지만 최대 10배(2.4시간)까지였고 화면 가운데 기준이었으며 축소하면 하루보다 넓어졌다. 이제 1분까지 좁혀지고(`TimelineWidget::setViewSpan` / `showSpanAround`, `MIN_VIEW_MS`), 휠은 마우스가 가리키는 시각을 그 자리에 둔 채 넓히거나 좁히며, 하루를 넘지 않는다. 버튼 줄에 "범위" 콤보(하루 / 6시간 / 1시간 / 10분 / 2분: 재생 위치를 가운데에)를 두었고 휠로 바꾼 길이도 거기에 보인다. 재생 위치가 화면을 벗어나면 따라간다. 시험용 실행 옵션 `--timeline-minutes <n>`. 분석 16의 녹화·이벤트로 10분·3분 범위 스크린샷을 확인했다(이벤트 표시 5개가 따로 보인다). 휠과 Shift+드래그는 마우스가 없어 돌려 보지 못했다. |
| 분석 18 | **구현(AI 이벤트 되풀이 억제)** | 같은 카메라의 같은 AI 이벤트(topic)가 `analysis/eventRepeatSeconds`(기본 120초, 0 = 모두 남김, 최대 3600) 안에 다시 나오면 이어지는 한 상황으로 보고 `camera_events`에 넣지 않는다(2026‑12‑12, `AnalysisQueue::storeEvents`). 기준은 마지막으로 "나온" 캡처의 시각이라 상황이 이어지는 동안은 시작할 때의 한 건만 남는다. 설정은 `GET/PUT /settings`의 `analysis.eventRepeatSeconds`와 AI 분석 설정 페이지에 있고 10초 안에 반영된다. `GET /system/status`의 `analyzer.eventsStored` / `eventsRepeated` / `eventRepeatSeconds`. 확인: 가짜 Analyzer(`--anomaly-every 1`), 카메라 6대, 5초 캡처에서 기본값이면 카메라마다 이상 상황 1건(63장 분석, 10건 저장, 69건 억제), 3초로 바꾸면 다시 캡처마다 저장, 4000은 400으로 거절. 한계: 기억이 메모리에만 있어 엔진 재시작 뒤 첫 건은 다시 남는다. 캡처 간격이 이 값보다 긴 카메라에서는 억제되지 않는다. 실제 모델이 이벤트 이름을 장면마다 다르게 내면 갈라진다(`TODO(analyzer)`) |
| DB 읽기 전용 | **구현(클라이언트는 DB 를 고치지 않는다)** | 로그인 대화상자가 `config.db`를 읽기 전용으로 연다(`Database::openReadOnly`, 2026‑12‑12). 전에는 `system_settings.exe`가 뜰 때마다(로그인을 묻지 않아도) DB 를 일반 방식으로 열어서, 새 빌드의 클라이언트를 한 번 실행하면 실제 `config.db`의 스키마가 올라갔다. 이제 클라이언트는 파일을 만들지도, 스키마를 올리지도, 예전 단일 파일에서 복사하지도 않는다: 파일이 없거나 더 새 스키마면 실패하고, 예전 스키마는 그대로 연다(이때는 `users`처럼 버전 1 부터 바뀌지 않은 표만 읽는다). `system_settings.exe`는 로그인을 물을 때만 DB 를 연다. `LoginDialog`는 마지막 로그인 시각을 적지 않는다(로그인이 엔진으로 옮겨 가면 엔진이 적는다). 확인: 시험 프로그램으로 스키마 2 / 3 / 99 / 없는 파일, 엔진이 열고 있는 파일을 열어 보았다(읽기 됨, 쓰기 실패, 파일 md5 와 버전 그대로, 새 파일 안 생김). 로그인 대화상자 자체는 띄워 보지 않았다(실제 설정의 `requireLogin`이 꺼져 있다) |
| 분석 19 | **구현(묶인 이벤트의 캡처 넘겨 보기)** | `POST /search`(와 `/search/query`)의 이벤트마다 `captureIds`(묶인 캡처의 id, 이른 것부터, 최대 200개; `count`는 전체 수)를 싣고, AI 검색 탭의 상세 창이 그림 아래의 ◀ n / N ▶ 로 한 장씩 넘겨 본다(2026‑12‑12). 넘길 때마다 그 캡처의 분석(`GET /captures/{id}`)과 썸네일을 받아 시각, 요약, 객체, 상자를 바꾸고, "이 시각부터 재생"은 보고 있는 캡처의 시각에서 시작한다. 한 장짜리 이벤트에는 버튼이 나오지 않는다. 시험용 실행 옵션 `--ai-capture <n>`. 확인: API 로 21개 이벤트 모두 `captureIds`의 길이 = `count`, 첫 id = 대표 캡처, 오름차순; 스크린샷으로 6장 묶음의 1/6, 3/6, 6/6(범위를 넘는 99 는 마지막 장). 버튼을 마우스로 누르는 것과 넘긴 뒤의 재생은 해 보지 않았다 |
| 이벤트 정리 | **구현(오래된 이벤트 삭제)** | `camera_events`는 지우는 곳이 없어 끝없이 쌓였다. `StorageCleaner`가 시작할 때와 그 뒤로 한 시간마다 정리한다(2026‑12‑12, `purgeEvents`): AI 분석이 만든 이벤트(topic `ai:`)는 캡처와 같은 `analysis/retentionDays`(기본 90일)가 지나면, 카메라가 보낸 이벤트는 남아 있는 가장 오래된 녹화보다 오래되면 지운다(녹화가 하나도 없으면 AI 이벤트와 같은 기간). 한 번에 5000건까지 지우고 남았으면 1분 뒤에 잇는다. 확인: 스크래치 DB 에 100일 된 AI 이벤트 6200건, 80일 된 것 7건, 녹화보다 오래된 카메라 이벤트 16건, 방금 것 3건을 넣고 엔진을 돌렸다: 5000 + 1200건과 16건이 지워지고 나머지와 녹화 9건은 그대로, 메인 루프 지연 경고 없음. 녹화가 하나도 없을 때의 경로는 돌려 보지 않았다 |
| 분석 20 | **검증(녹화 중 건너뛰기, 이벤트 푸시)** | 코드 변경 없이 남겨 둔 두 경로를 실제 카메라 6대로 돌려 보았다(2026‑12‑12, 150초, 캡처 5초, 한 대는 녹화). ① 녹화 중인 카메라는 `main` 스트림에서 캡처하면서도 변화 없는 장면을 건너뛴다: 30번 가운데 7장 저장, 23번 건너뜀, 화면 시계 영역(78칸)을 20초쯤 뒤에 배워서 뺐다. 전체로는 177번 가운데 63장 저장(모두 분석됨), 114번 건너뜀. 녹화는 30초 세그먼트 5개가 끊김 없이 닫혔고 메인 루프 지연 경고는 없었다. ② AI 이벤트의 `event.camera` 푸시: `event_monitor`가 DB 에 들어간 10건(이상 상황 5, person_passing 5)을 모두, 캡처 뒤 1초 안에 받았다. 건너뛰기가 놓친 장면이 있는지는 보지 않았다(사람이 판정해야 한다) |
| 분석 21 | **구현(이상 상황 알림)** | AI 분석이 이상 상황을 찾으면 VMS.exe 의 상태 표시줄(엔진 상태 왼쪽)에 "⚠ 카메라  시각  이유 (외 N건)"이 뜨고, 누르면 그 시각 3초 앞부터 재생 탭에서 재생한다(2026‑12‑12, `MainWindow::onAiAlert` / `onAiAlertClicked`). 엔진이 보내는 `event.camera`(topic `ai:Analysis/Anomaly`)를 그대로 쓴다. **같이 고친 버그:** VMS.exe 가 `event.*` 알림을 구독하지 않아서 재생 탭이 새 이벤트를 타임라인에 바로 표시하는 코드가 불린 적이 없었다(구독 목록에 추가). 확인: 실제 카메라 6대 + 가짜 Analyzer(둘에 한 번 이상 상황)로 로그에 알림 5건, 스크린샷에 마지막 알림과 "외 4건". 알림을 눌러 재생으로 가는 것, 재생 탭의 실시간 표시는 눌러 보지 않았다. 접속해 있는 동안 온 것만 보이고, 소리·목록·카메라별 끄기는 없다(`TODO(analyzer)`) |
| 알려진 이슈 점검 | **점검(코드 변경 없음)** | `doc/known-issues.md` 의 "남은 이슈"를 지금 코드와 대조해 다시 적었다(2026‑12‑12). R1~R3(GUI 스레드에서 RTSP 접속, 레이아웃 전환마다 재접속, 자동 재접속 없음)은 라이브가 엔진 중계로 바뀌면서 해소됐고, 남은 것은 카메라 추가 미리보기(비밀번호를 직접 넣었을 때)뿐이다. R4(GUI 스레드의 영상 축소)는 재 보니 작았다: 1440p → 1600×900 이 1.9 ms, 서브 스트림 한 칸이 0.25 ms 로, 16분할 30 fps 에서 GUI 스레드의 10 % 쯤이다. 그래서 고치지 않았다. 측정은 `QImage::scaled` 만 따로 돌린 것이고 16채널을 실제로 띄워 잰 것은 아니다 |
| 게이트웨이 조회 | **구현(known-issues R6)** | `POST /onvif/call` 의 `getNetworkDefaultGateway` 가 `{ gateway }`(첫 IPv4 주소, 없으면 빈 글자)로 답한다(2026‑12‑12). 전에는 요청만 보내고 응답을 읽는 곳이 없었다. `OnvifGateway::networkGatewayReceived` 시그널, `OnvifClient::parseNetworkGatewayResponse`, 네트워크 설정 대화상자는 인터페이스 목록을 받은 뒤에 이어서 묻고 칸에 채운다(DHCP 일 때도 지금 값을 보여 준다). 카메라가 이 요청을 구현하지 않으면 오류가 아니라 `{ gateway: "", unavailable: <이유> }` 로 답하고 화면은 로그 한 줄만 남긴다. 확인: 흉내 서버로 주소 하나 / 둘(첫째를 쓴다) / 없음, 실제 카메라는 6대 모두 "not implemented" 라서 `unavailable` 경로만. 대화상자 화면은 띄워 보지 않았다 |
| 미리보기 접속 | **구현(known-issues R1)** | 카메라 추가 대화상자에서 비밀번호를 직접 넣었을 때의 미리보기가 GUI 스레드에서 RTSP 에 접속해, 닿지 않는 주소면 창이 최대 5초 멈췄다. `StreamReceiver::open(url)` 이 주소만 기억하고 접속은 리시버 스레드가 하도록 바꿨다(2026‑12‑12). 대화상자는 `connected` / `error` / `disconnected` 시그널로 로그를 남기고, 접속하지 못했거나 끊기면 미리보기를 치운다. 확인(시험 프로그램): 닿지 않는 주소에서 `open()` + `start()` 0 ms 에 돌아오고 5초 뒤 오류, 접속 도중의 `stop()` 25 ms, 거절되는 포트 5.4초 뒤 오류, 실제 카메라의 서브 스트림은 1초 뒤 접속해 4초 동안 98프레임. 대화상자 화면에서는 눌러 보지 않았다 |
| 분석 22 | **구현(이상 상황 알림 목록)** | `GET /events`에서 `cameraId`를 빼면 모든 카메라의 이벤트를 최근 것부터 `limit`개(기본 100, 최대 1000) 준다(`EventStore::recentEvents`, `topic`은 앞부분 일치). VMS.exe는 엔진에 붙을 때마다 최근 24시간의 `ai:Analysis/Anomaly`를 50개까지 읽어 두고(`MainWindow::loadAiAlerts`), 상태 표시줄의 알림 단추를 누르면 그 목록이 상태 표시줄 위에 펼쳐진다. 줄을 누르면 그 시각 3초 앞부터 재생한다. 새 알림이 없을 때 단추는 회색 "AI 알림 N"이고, 다시 붙었을 때 끊겨 있던 동안 생긴 것은 새 알림으로 센다. 확인: 스크래치 DB로 API(전체 19건, 이상 상황 11건, `limit`, 잘못된 범위 400, `cameraId`가 있는 기존 호출)와 `--ai-alerts --screenshot`(지난 목록, 새 알림이 오는 동안의 단추와 목록). 목록의 줄을 눌러 재생으로 가는 것과 재접속 때의 새 알림 수는 눌러 보거나 돌려 보지 못했다 |
| 분석 23 | **구현(상세 창의 값 번역)** | AI 검색 상세 창에서 정해진 어휘의 값(방향, 화면 위치, 성별, 나이, 차종, 조명, 날씨, 혼잡도)을 화면 언어로 보인다(`ai_search_view.direction_*`, `region_*`, `gender_*`, `age_*`, `vehicle_*`, `lighting_*`, `weather_*`, `crowd_*`, 세 언어에 35개씩 추가. `gender_*`는 이미 있던 것을 쓴다). 모델이 자유롭게 쓰는 낱말(장소, 옷 종류, 소지품, 이벤트 이름, 요약)과 어휘에 없는 값은 받은 그대로다. 확인: 가짜 분석기의 결과를 `--ai-search --screenshot`으로(한국어). 영어·중국어 화면과 차종 값은 보지 못했다 |
| Media2 폴백 | **구현(known-issues R7)** | `OnvifClient`의 `GetProfiles` / `GetStreamUri`가 ver10 Media 로 실패하거나(오류 응답) 프로파일이 0개면 같은 주소에 Media2(ver20) 형식으로 한 번 더 묻는다(`sendGetProfiles` / `sendGetStreamUri`, 상태를 두지 않아 요청마다 새 객체를 쓰는 `OnvifService`에서도 된다). 둘 다 실패하면 ver10 의 오류를 알린다. "모르는 요청" 오류(ActionNotSupported 등)는 500 이어도 기다렸다 다시 묻지 않는다. 프로파일 이름은 이제 `Profiles` 바로 아래의 `Name`만 읽는다(전에는 안쪽 설정의 `Name`이 덮어썼다). 확인: 가짜 서버 6가지(Media2 만 있고 ver10 에 500 / 400, ver10 만, ver10 이 빈 목록, 둘 다 실패, 바쁨 500 뒤 성공)와 실제 카메라 3대(ver10 그대로, 요청 수 변화 없음). Media2 만 있는 실제 카메라는 없다 |
| 카메라별 녹화 | **구현(녹화 일정의 첫 단계)** | `cameras.record`(config 스키마 4, 기본 켜짐, JSON `record`)가 꺼진 카메라는 `RecordManager`가 세션을 만들지 않는다. PUT 으로 바꾸면 그 카메라의 세션만 시작하거나 멈춘다. 녹화하지 않는 카메라의 라이브는 `LiveSessionManager`가 필요할 때 메인/서브를 열고, 그 메인을 누가 보고 있는 중에 녹화를 켜면 `RecordManager::sessionStarting` 을 받아 먼저 닫는다(카메라 접속이 둘이 되지 않게). 화면: 카메라 대화상자의 "이 카메라를 녹화" 체크 상자, 녹화 일정 탭의 표(`RecordScheduleView`). 확인(실제 카메라 2대): 스키마 3→4, 끄면 세션 종료와 세그먼트 닫힘, 꺼진 카메라의 메인 라이브(205프레임), 보는 중에 켜면 `stream_closed Recording started` 뒤 녹화 세션 하나만 접속, 다시 본 라이브 30fps(중복 없음), 엔진 재시작 뒤 유지, 잘못된 값 400, `--record-schedule --screenshot`. 표의 체크 상자를 눌러 보는 것과 대화상자의 체크 상자는 눌러 보지 못했다 |
| 주간 녹화 일정 | **구현** | `cameras.record_schedule`(config 스키마 5, JSON `recordSchedule`): 빈 글자(항상) 또는 0/1 글자 168개(요일 7 × 시간 24, 월요일 0시부터, 엔진 PC 의 지역 시각). `RecordManager`가 카메라가 바뀔 때와 20초마다 일정을 보고 그 카메라의 세션을 시작하거나 멈춘다. 화면: 녹화 일정 탭의 "일정" 열과 주간 격자(끌어서 칠하기, 항상 / 평일 9~18시 / 모두 지우기 / 되돌리기 / 적용 / 모든 카메라에 적용). 확인(실제 카메라 2대): 스키마 4→5, 지금 시간을 뺀 일정을 주면 세션 종료, 넣으면 시작, 모두 1 은 빈 글자로 저장, 잘못된 값 400, 시계를 정각 35초 전으로 밀어(`VMS_RECORD_SCHEDULE_OFFSET`) 경계에서 한 대는 끝나고 다른 한 대는 시작, `--record-schedule --screenshot`. 격자를 끌어 칠하는 것과 적용 단추는 눌러 보지 못했다 |
| 녹화 중 상태 | **구현** | 카메라 JSON 과 `camera.status` 의 `recording` 이 이제 "지금 녹화 세션이 있다"는 뜻이다(전에는 쓰이지 않고 늘 false 였다). `RecordManager` 가 세션을 시작·종료할 때 `DeviceRegistry::setRecording` 으로 써 넣고 저장하지는 않는다. 녹화 일정 탭의 상태와 "N대 녹화 중"은 이 값으로 정한다(클라이언트 시계로 일정을 계산하지 않는다). 확인(실제 카메라 2대): 일정 밖인 카메라 false / 항상인 카메라 true, 이름만 바꿔도 true 유지, 녹화를 끄면 false, 일정을 항상으로 바꾸면 true, 그때마다 `camera.status` 푸시(`event_monitor`), 화면 스크린샷 |
| PTZ | **구현(가짜 카메라로만 확인)** | `GET/POST /cameras/{id}/ptz`(2026‑12‑12, `PtzService`): 카메라 id 만으로 PTZ 를 움직인다. 엔진이 PTZ 서비스 주소와 PTZ 설정이 붙은 프로파일을 카메라에 물어 기억하고(카메라가 수정·삭제되면 버린다) 저장된 계정으로 `ContinuousMove` / `Stop` 을 보낸다. 움직이라는 명령 뒤 8초 동안 다음 명령이 없으면 엔진이 멈춘다. VMS.exe: 라이브 칸의 오른쪽 클릭 메뉴 "PTZ 조작" → 라이브 화면 오른쪽 아래의 패널(`PtzControl`: 방향 8개, 줌, 속도; 누르는 동안 3초마다 다시 보내고 떼면 정지). 실행 옵션 `--ptz <카메라>` `--ptz-hold <초>`. **시험 카메라 7대는 모두 PTZ 서비스가 없어(`no_ptz_service`) 실제로 움직여 보지 못했다**: PTZ 카메라 흉내 서버로 확인했다(ver10 / Media2 프로파일, 고정 카메라, 묻는 중의 명령, 자동 정지, 수정·삭제 중 정지). 프리셋, 절대 위치 이동, 초점·조리개는 없다. |
| 라이브 배치 기억, 트리 검색 | **구현(VMS.exe 만)** | 2026‑12‑12. 라이브 화면의 배치(칸 → 카메라, 페이지)를 엔진 주소별로 `QSettings` 의 `liveView/<주소>` 에 저장하고, 카메라 목록을 받으면 되살린다(배치가 바뀔 때마다 저장, 지워진 카메라는 뺀다). 카메라 트리의 검색 상자는 이름·IP 로 거른다. 확인: 저장 → 다시 실행해 같은 칸에 복원 → 카메라 삭제 뒤 그 칸만 빠짐, 필터 두 가지(스크린샷). 페이지 복원과 엔진을 바꿨을 때는 돌려 보지 못했다. 엔진 API 는 바뀌지 않았다. |
| 카메라 그룹 | **구현** | 2026‑12‑13. `cameras.group_name`(config 스키마 6, JSON `group`, 빈 글자 = 기본 그룹, 64자까지, 앞뒤·겹친 공백은 정리). 그룹 표는 없다: 그룹은 그 이름을 가진 카메라가 있는 동안만 있고, 이름 바꾸기는 클라이언트가 그 그룹의 카메라를 하나씩 PUT 한다. 바꿔도 녹화 세션은 다시 시작하지 않는다(접속 정보가 그대로다). VMS.exe 의 `CameraTree` 가 그룹별로 그리고(기본이 맨 위, 나머지 이름순), 카메라 메뉴 "그룹으로 이동", 그룹 메뉴 "그룹 이름 바꾸기", `AddCameraDialog` 의 "그룹" 칸으로 정한다. 스크래치 엔진으로 확인: 5 → 6 변환, PUT/POST 의 값·오류(65자, 숫자 → 400), 재시작 뒤 유지, 트리 화면(그룹별 표시, 그룹 이름·IP 검색, 빈 기본 그룹 숨김). 메뉴와 대화상자는 눌러 보지 못했다 |
| 스냅샷 | **구현(VMS.exe 만)** | 2026‑12‑13. 화면에 디코드되어 있는 그림을 JPEG 로 남긴다(엔진 API 는 쓰지 않는다): 라이브 칸 메뉴 "스냅샷 저장" / "스냅샷 폴더 열기", 재생 탭의 "스냅샷" 버튼. 사진 폴더의 `VMS` 아래 `<카메라 이름>_<yyyyMMdd_HHmmss_zzz>.jpg`, 시각은 그 프레임의 시각(라이브는 엔진 수신 시각, 재생은 녹화 시각). 실제 카메라로 확인(`--snapshot-dir` + `--snapshot-at`): 라이브 두 칸 800×450 두 장, 재생 2560×1440 한 장(파일 이름이 재생 위치의 시각). 메뉴와 버튼은 눌러 보지 못했고, 폴더를 고르는 설정은 없다 |
| 그룹을 라이브에 | **구현(VMS.exe 만)** | 2026‑12‑13. 트리의 그룹 줄 메뉴 "라이브에 표시"(`CameraTree::groupLiveRequested` → `MainWindow::showGroupInLive`): 라이브 화면을 비우고 그 그룹의 카메라를 0번 칸부터 놓고, 분할을 대수에 맞춘다(1 / 4 / 9 / 16, 16대 초과는 앞의 16대). 실제 카메라로 확인(`--live-group`): 2대 → 4분할, 5대 → 9분할(앞의 2대는 내려감), 없는 그룹 → 그대로, 18대 → 16분할에 16대. 메뉴는 눌러 보지 못했다 |
| 순환 보기 | **됨**(2026‑12‑13, 클라이언트만) | 라이브 화면 아래 레이아웃 줄의 "순환" 버튼과 시간(5~60초)으로 카메라가 있는 페이지를 차례로 넘긴다(`MainWindow::setLiveSequence`, `VideoGrid::nextOccupiedPage`). 빈 페이지는 건너뛰고, 한 칸을 크게 보는 중·PTZ 패널이 열린 동안·다른 탭·마우스를 누르는 동안에는 쉰다. 켜짐과 시간은 이 PC 에 기억한다. 실제 카메라 7대, 4분할에서 1↔2쪽을 오가는 것과 9분할(한 쪽뿐)에서 넘기지 않는 것을 `--live-sequence` 와 로그·화면으로 확인. 버튼은 눌러 보지 못했다. 엔진은 바뀌지 않았다 |
| 전체 화면 | **됨**(2026‑12‑13, 클라이언트만) | F11 이나 레이아웃 줄 오른쪽의 "전체 화면" 버튼으로 머리 줄·카메라 트리·레이아웃 줄·상태 표시줄을 숨기고 보던 탭만 화면 가득 보여 준다(`MainWindow::setFullScreenView`), Esc / F11 로 돌아온다. 전체 화면인 채로 끝내도 다음 실행은 보통 창이다. `--fullscreen --screenshot` 으로 실제 카메라 7대의 9분할이 화면 전체를 채우는 것을 확인. 키와 버튼은 눌러 보지 못했다 |
| 알림을 라이브 칸에 | **됨**(2026‑12‑13, 클라이언트만) | AI 이상 상황 알림이 오면 그 카메라의 라이브 칸에 30초 동안 빨간 테두리와 "⚠ 시각 이유" 띠를 그린다(`VideoGrid::setAlert` → `VideoWidget::setAlertText`). 상태 표시줄이 없는 전체 화면에서도 보인다. 5분보다 오래된 알림은 칸에 그리지 않는다. 가짜 Analyzer(`--anomaly-every 2`)와 실제 카메라 7대로 보통 창·전체 화면의 화면을 확인. 30초 뒤에 사라지는 것과 다른 페이지의 카메라는 따로 확인하지 못했다. 알림이 난 페이지로 넘기지는 않는다 |
| 알림 난 페이지로 | **됨**(2026‑12‑13, 클라이언트만) | 순환 보기가 켜져 있을 때 다른 페이지의 카메라에 AI 이상 상황 알림이 오면 그 페이지로 바로 넘긴다(10초에 한 번까지; 그사이의 알림은 칸 표시만). 순환이 꺼져 있으면 넘기지 않는다. 가짜 Analyzer 와 실제 카메라 7대(4분할 두 쪽)로 넘어가는 것, 30초 뒤 칸 표시가 사라지는 것을 로그와 화면으로 확인 |
| 여러 카메라 동시 재생 | **됨**(2026‑12‑13, 클라이언트만) | 재생 탭의 "함께 보기..."로 고른 카메라 옆에 3대까지 같은 시각으로 재생한다(`PlaybackView::setCompanions`, 카메라마다 재생 연결과 디코더가 따로). 재생·탐색·배속·일시 정지·정지를 모두 따라 하고, 1초마다 위치를 견주어 앞서 간 화면(녹화가 비어 건너뜀)은 세워 두었다가 다시 재생하고 뒤처진 화면은 주 화면의 위치로 옮긴다. 타임라인·이벤트·스냅샷·클립은 고른 카메라 것이다. 실제 카메라 2대를 스크래치에 녹화해 나란히 재생, 대기 후 재개, 따라 이동을 로그와 화면으로 확인. 메뉴, 3대, 일시 정지·배속은 해 보지 못했고 화면 사이의 시각 차는 재지 못했다. 엔진은 바뀌지 않았다 |
| 함께 보는 카메라의 타임라인 | **됨**(2026‑12‑13, 클라이언트만) | 함께 재생하는 카메라들의 녹화 구간을 타임라인의 주 구간 아래에 카메라마다 초록 띠 한 줄로 그린다(`TimelineWidget::setExtraRows`). 화면 순서대로이고 이름표는 없다. 녹화가 중간에 빈 카메라의 띠가 끊겨 보이는 것과 4화면(2×2) 배치를 `--screenshot` 으로 확인 |
| 16채널 클라이언트 실측 | **잼**(2026‑12‑14) | 가상 카메라 16대(서브 800×450 30 fps)를 16분할로 볼 때 VMS.exe 는 코어 1.5~2개분, GUI 스레드 20~22 %, 엔진 10~20 % (20코어 PC, Debug 빌드). 화면이 밀릴 수준이 아니어서 스케일링을 옮기는 일(R4)은 하지 않았다. 재는 방법은 `doc/development.md`. 함께 고친 것: 카메라 목록이 실행할 때마다 다른 순서로 나오던 것을 이름순으로(`RemoteDeviceRegistry::getAllCameras`) |
| 디지털 확대 | **됨**(2026‑12‑14, 클라이언트만) | 라이브·재생 칸의 그림 위에서 휠을 굴리면 커서 자리를 중심으로 8배까지 확대하고, 확대된 동안 끌면 보이는 곳이 옮겨진다(`VideoWidget::setZoom`). 가운데 버튼이나 1배로 줄이면 풀린다. 원본 해상도에서 잘라 내므로 메인 스트림에서는 실제로 더 자세히 보인다. 합성한 휠 이벤트(`--live-zoom`)와 화면으로 1분할 2.4배·8배, 9분할 2배를 확인. 실제 휠, 끌어 옮기기, 가운데 버튼은 해 보지 못했다 |
| 북마크 | **됨**(2026‑12‑14) | `POST /events { cameraId, time, text }` 가 사용자의 메모를 `camera_events` 에 topic `user:Bookmark` 로 남기고 `event.camera` 로 알린다. `DELETE /events/{id}` 는 북마크만 지우고 `event.removed` 로 알린다(둘 다 운영자 이상). 재생 탭의 "북마크" 버튼: 보고 있는 시각에 남기기, 그날의 북마크로 가기 / 지우기. 타임라인 표시·이벤트 버튼·종류 필터에는 다른 이벤트처럼 나온다. API(만들기, 잘못된 요청 4가지, 목록, 지우기)와 `--bookmark` 로 화면의 표시를 확인. 메뉴와 입력 창은 눌러 보지 못했다 |
| 이벤트 탭 | 됨 (2026‑12‑14) | VMS.exe 의 "이벤트" 탭(`EventLogView`): 모든 카메라의 이벤트(북마크, AI 이상 상황, AI 이벤트, 카메라 이벤트)를 최신순 표로 보여 준다. 기간·종류·카메라·글자 필터, 최대 1000건, 더블클릭하면 그 3초 전부터 재생. 고른 줄은 오른쪽에 내용 전체와, AI 이벤트이면 그 캡처의 썸네일로 보인다. 엔진 변경 없음(`GET /events`, `GET /captures/{id}/thumbnail`). 화면은 `--events` + `--screenshot` 으로만 확인(필터와 더블클릭은 눌러 보지 않음) |
| 여러 카메라 클립 저장 | 됨 (2026‑12‑14) | 재생 탭의 "클립 저장"이 함께 재생 중인 카메라의 같은 구간도 받는다(대화상자의 체크, 기본 켜짐). 클라이언트가 `GET /recordings/export` 를 카메라마다 차례로 부르고 첫 파일 옆에 `<이름>_<카메라 이름>.mkv` 로 저장한다. 녹화가 없는 카메라는 건너뛴다. 엔진 변경 없음. 실행 옵션으로 확인(대화상자는 눌러 보지 않음) |
| 이벤트 목록 CSV 저장 | 됨 (2026‑12‑14) | 이벤트 탭의 "CSV 저장...": 표에 보이는 줄(거른 결과)을 시각·카메라·종류·내용의 CSV(UTF-8 BOM, CRLF)로 저장한다. 클라이언트만의 기능. `--events-csv` 로 저장한 파일을 읽어 확인(버튼과 파일 대화상자는 눌러 보지 않음) |
| 화면 시험 스크립트 | 됨 (2026‑12‑14) | `VMS.exe --ui-script <파일>`: 버튼·콤보·목록·메뉴·단축키·휠을 한 줄에 하나씩 적어 실행하고 로그에 남기는 시험 도구(`apps/vms/test_script.*`, 제품 기능 아님). 이것으로 이벤트 탭, 라이브(분할·순환·전체 화면·메뉴·스냅샷·줌), 재생(함께 보기·북마크·일시 정지·한 프레임·클립 저장 대화상자)을 실제로 눌러 확인했고, 이벤트 표의 더블클릭이 재생을 두 번 요청하던 것을 고쳤다. 파일 대화상자와 드래그 앤 드롭은 다루지 못한다. 같은 날 두 번째로 AI 검색, AI 알림 목록, 카메라 트리 메뉴(그룹 이름 바꾸기 포함), 녹화 일정, 장치 관리(수정 대화상자의 접속 테스트·미리보기), 시스템 설정(적용)을 눌러 확인했고, 카메라 추가/수정 대화상자의 위쪽 칸이 눌려 글자가 잘리던 것과 분할·순환 버튼 줄이 모든 탭에 보이던 것을 고쳤다. 세 번째로 카메라 수동 추가·삭제, 사용자 추가·삭제, 그룹 "라이브에 표시", 셀 메뉴 "녹화 재생"을 끝까지 눌러 확인했다(문제 없음) |
| 접속 끊김 이벤트 | 됨 (2026‑12‑14) | 녹화 세션이 카메라와 끊기면 `sys:Camera/Disconnected`(사유), 다시 붙으면 `sys:Camera/Connected`("Reconnected after N s")를 `camera_events` 에 남기고 `event.camera` 로 알린다. 상태가 바뀔 때만 남긴다(5초마다의 재시도 실패는 남기지 않음). 이벤트 탭의 종류 "시스템", 재생 타임라인 표시, 상태 표시줄 알림. 가상 카메라로 확인. 같은 날 `LinkEventLogger`(`libs/record`)로 옮겨 카메라 등록부의 상태를 보게 했으므로 녹화하지 않는 카메라(주기 검사가 알아챔)도 남는다. 서브 스트림은 남기지 않는다 |
| 저장 공간 이벤트 | 됨 (2026‑12‑14) | 저장 한도(최대 용량 / 남길 여유)를 넘었는데 지울 수 없으면 `sys:Storage/Full`(사유), 다시 한도 안이면 `sys:Storage/Recovered` 를 카메라 없이(`cameraId` = "") `camera_events` 에 남기고 `event.camera` 로 알린다. 이벤트 탭에서는 카메라 칸이 "(시스템)". 설정을 바꿔 가며 시험용 엔진으로 확인 |
| 이벤트 종류별 색 | 됨 (2026‑12‑14) | 클라이언트만: 이벤트 탭의 종류 칸과 재생 타임라인의 표시가 같은 이름·색을 쓴다(`EventKind`: 북마크 노랑, AI 이상 상황 빨강, AI 이벤트 주황, 시스템 문제 보라, 회복 초록, 카메라 이벤트 하늘색). 재생 탭의 종류 필터도 topic 대신 이름을 보여 준다. 스크린샷으로 확인 |
| 이벤트 웹훅 | 됨 (2026‑12‑14) | `WebhookNotifier`(`libs/engine_api`): 엔진이 저장한 이벤트를 `notify/webhookUrl`(비우면 끔, 기본)로 이벤트 하나당 HTTP POST 한 번. `notify/webhookLevel` = `alerts`(AI 이상 상황 + `sys:` 이벤트, 기본) / `all`(엔진이 저장하는 전부, 북마크 제외). 본문 `{ type: "vms.event", system, sentAt, event{...GET /events 항목, cameraName} }`. 10초 안에 2xx 가 아니면 실패로 세고 다시 보내지 않는다. 동시 4건, 대기 100건. 설정은 `GET/PUT /settings` 의 `notify`, 화면은 Network / ONVIF 페이지 맨 아래. `GET /system/status` → `webhook { enabled, host, level, sent, failed, dropped, queued, lastError, lastSentAt }`(주소에 토큰이 들어갈 수 있어 호스트만). 모의 카메라 + 가짜 분석기 + 로컬 수신기로 확인. **시험 전송:** `POST /notify/test { url? }`(관리자)는 그 주소(없으면 저장된 주소)로 `{ type: "vms.test", system, sentAt }` 를 한 번 보내고 `{ ok, httpStatus, error }` 로 답한다(전송 실패도 200 + `ok: false`, 통계에는 넣지 않음). 설정 화면의 "시험 전송" 버튼이 저장 전의 입력 주소로 이것을 부르고, "지금까지" 줄에 보낸 수·실패 수·마지막 오류를 보여 준다(화면 스크립트로 눌러 확인). 안 한 것: 재시도, 서명, 카메라·종류별 선택 |
| 녹화 쓰기 실패 이벤트 | 됨 (2026‑12‑14) | 세그먼트를 열거나 쓰지 못해도(폴더 생성 실패, 디스크 가득 참) 카메라 접속을 끊지 않는다(전에는 끊김으로 처리해 5초마다 재접속했고 라이브도 같이 끊겼다). `RecordSession` 이 `recordingFailed` 를 한 번 내고 15초마다 다음 키프레임에서 다시 열어 보며, 10초 동안 다시 잘 쓰면 `recordingResumed`. `RecordManager` 가 `sys:Recording/Failed`(data = 오류) / `sys:Recording/Resumed` 를 `camera_events` 에 남기고(`event.camera`, 웹훅) 그동안 카메라의 `recording` 을 false 로 둔다. 녹화 폴더 자리를 파일로 막아 확인(실패 1건, 라이브 유지, 풀면 재개). 사유는 카메라의 `recordError`(`GET /cameras`, `camera.status`)로도 나가 녹화 일정 탭이 "저장 실패: 사유"로 보여 준다. 패킷을 하나도 쓰지 못한 세그먼트는 파일과 색인 행을 지운다(재시도마다 빈 녹화가 쌓이지 않게). 세그먼트 중간의 실패는 시험용 환경 변수 `VMS_TEST_WRITE_FAIL_FILE` 로 확인, 실제로 가득 찬 디스크는 만들어 보지 않음 |
| 웹훅 다시 보내기 · 서명 | 됨 (2026‑12‑14) | 닿지 않았거나(연결 오류, 10초 시간 초과) 408 / 429 / 5xx 로 답한 알림은 5초, 30초, 120초 뒤에 다시 보내고(모두 4번) 그래도 안 되면 실패로 센다. 그 밖의 4xx 는 바로 실패. 다시 보낼 때는 그때의 설정을 쓴다(주소를 고치면 새 주소로, 비우면 버림). 기다리는 것은 메모리에만 있다. 헤더 `X-VMS-Event-Id`, `X-VMS-Attempt`(1부터)로 받는 쪽이 중복을 거른다. `notify/webhookSecret` 을 넣으면 모든 요청에 `X-VMS-Signature: sha256=<본문의 HMAC-SHA256>`. `POST /notify/test` 는 `secret` 도 받는다. `GET /system/status` 의 `webhook` 에 `signed`, `retried`, `waiting` 추가. 로컬 수신기로 확인(503·503·204, 400, 주소 수정, 끔, 계속 500 → 4번). 엔진 재시작 뒤까지 보관하는 것은 하지 않았다 |
| 그 밖 | 아직 | 데이터 위치 이동(0‑2), 미디어 전송 스레드는 시작하지 않았다 |

전환기의 동작: 카메라 추가·수정·삭제, 장치 검색, ONVIF 조회·설정은 엔진 API로 간다. 스트림 헬스 체크도 엔진이 하고 VMS.exe는 결과만 받는다. 라이브 화면도 엔진의 중계를 받는다(**엔진이 떠 있지 않으면 라이브가 나오지 않는다**). 장치 추가 대화상자의 미리보기와 설정은 아직 VMS.exe가 카메라와 DB에 직접 한다. 라이브와 수정 대화상자가 쓰는 로컬 목록은 엔진이 바뀌었다고 알릴 때마다 DB에서 다시 읽어 맞춘다. 수정 대화상자는 저장된 비밀번호를 그 로컬 목록에서 가져온다(엔진은 비밀번호를 내보내지 않는다). **엔진이 떠 있지 않으면 카메라 트리는 비어 있고 카메라를 추가·수정·삭제할 수 없다.**

시험할 때는 실제 DB를 건드리지 않도록 `vms_engine.exe --db <임시 파일> --port 8601 --no-record`로 띄운다.

지금의 차이: `GET /recordings`와 `GET /events`는 `cameraId`, `from`, `to`가 모두 필수이고 한 번에 전부 돌려준다(`nextCursor`는 항상 `null`). `/system/status`는 6.4절의 형식이 아니라 개수만 담은 간단한 형태다. 엔진 실행 옵션은 `--port`, `--allow-remote`, `--require-auth`, `--no-api`, `--no-record`, `--db`, `--settings`, `--data-dir`, `--health`, `--web-dir`, `--tls-cert`, `--tls-key`, `--tls-port`, 서비스용 `--install`, `--uninstall`, `--service`, `--service-name`.

### 0단계. 기반 정리와 위험 확인 (M)

| 작업 | 내용 |
|------|------|
| 0‑1 | `libs/model` 신설. 값 타입을 옮기고 JSON 변환(`toJson`/`fromJson`)을 추가 |
| 0‑2 | 엔진 데이터 위치를 `%ProgramData%\VMS\`로 이동, 기존 파일 이전, `--data-dir` 옵션 |
| 0‑3 | **중계 시제품**: 엔진의 기존 `RecordSession`에서 패킷을 WebSocket으로 내보내고, 작은 시험 프로그램(`stream_tester.exe`)이 받아 디코드·표시. 미디어 프레임 형식(6.6절)을 여기서 검증 |
| 0‑4 | `QHttpServer`가 같은 포트에서 WebSocket 업그레이드를 받는지 확인(Qt 6.8 이상의 기능). 안 되면 WebSocket은 `port + 1`을 쓰도록 스펙을 고친다 |

완료 기준: 카메라 1대의 메인 스트림을 녹화하면서 동시에 시험 프로그램으로 본다. 직접 RTSP 접속과 비교해 추가 지연이 100 ms 이내이고, 시험 프로그램을 강제로 멈춰도 녹화 파일에 끊김이 없다.

### 1단계. API 뼈대와 접속 (M)

| 작업 | 내용 |
|------|------|
| 1‑1 | `libs/engine_api`: `HttpApi`, 오류 형식, `AuthManager`, `/system/info`, `/auth/*` |
| 1‑2 | `EventBus`와 `EventChannel`(`/ws/events`) |
| 1‑3 | `GET /cameras`, `GET /system/status`와 `camera.*` 이벤트 |
| 1‑4 | `libs/engine_client`: `EngineClient`(접속, 로그인, 재접속), `RemoteDeviceRegistry` |
| 1‑5 | VMS.exe 시작 흐름: 접속 화면, 로그인(`LoginDialog`를 엔진 인증으로), 끊김 표시 |
| 1‑6 | `Database`를 저장 계층으로 분할, DB 쓰기 스레드, 스키마 버전 |

완료 기준: VMS.exe가 엔진에 로그인해 카메라 트리를 엔진에서 받은 목록으로 그리고, 엔진을 재시작하면 자동으로 다시 붙는다. `curl`로 모든 엔드포인트를 확인할 수 있다.

### 2단계. 장치 기능 이전 (L)

| 작업 | 내용 |
|------|------|
| 2‑1 | 카메라 추가·수정·삭제 API. 엔진의 `DeviceRegistry::reload()` 폴링 제거 |
| 2‑2 | `OnvifService`(요청별 `OnvifClient`), `/onvif/probe`, PTZ, 네트워크 설정, 재시작 |
| 2‑3 | `DiscoveryService`와 `/discovery`, `discovery.*` 이벤트 |
| 2‑4 | `StreamHealthChecker`를 엔진으로 옮기고 결과를 `camera.status`로 알림 |
| 2‑5 | `DeviceManageWidget`, `AddCameraDialog`, `NetworkSettingsDialog`, `PtzControl`, `CameraTree`를 `EngineClient` 경유로 교체 |

완료 기준: VMS.exe와 `device_manager.exe`를 동시에 띄우고 한쪽에서 카메라를 추가하면 다른 쪽 목록에 바로 나타난다. 클라이언트 코드에 `OnvifClient`, `DeviceDiscovery`, `Database` 참조가 없다.

### 3단계. 라이브 중계 (L)

| 작업 | 내용 |
|------|------|
| 3‑1 | `RecordSession`을 `CameraSession`으로 일반화(녹화 없는 서브 스트림 세션 포함) |
| 3‑2 | `StreamHub`: 구독 관리, GOP 보관, 서브 세션의 지연 종료 |
| 3‑3 | `MediaServer`: `/ws/live`, 미디어 전송 스레드, 구독자별 대기열과 건너뛰기 |
| 3‑4 | 클라이언트 `MediaStream`, `StreamReceiver`를 패킷 입력으로 변경, 따라잡기 |
| 3‑5 | `MainWindow::syncLiveStreams()`와 `StreamManager`를 새 경로로 전환, 스트림 상태 표시 |

완료 기준: 16분할(서브 16개)과 1분할(메인) 전환, 페이지 넘김이 지금과 같이 동작한다. 클라이언트 2개가 같은 채널을 봐도 카메라 접속 수는 늘지 않는다. 16채널 중계 중 엔진 CPU 증가가 녹화만 할 때 대비 5%p 이내다. 클라이언트를 일시 정지(디버거)시켜도 녹화와 다른 클라이언트에 영향이 없다.

### 4단계. 녹화 재생 (L)

| 작업 | 내용 |
|------|------|
| 4‑1 | `/recordings`, `/recordings/timeline`, `/events`, `recording.segment` 이벤트 |
| 4‑2 | `libs/playback`: `PlaybackSession`(세그먼트 찾기, 이어 읽기, Annex B 변환, 속도 조절) |
| 4‑3 | `MediaServer`의 `/ws/playback`과 제어 메시지 |
| 4‑4 | `PlaybackView`, `TimelineWidget`: 녹화 구간·이벤트 마커 표시, 시각 선택 재생, 배속, 라이브 셀 메뉴의 Playback 연결 |
| 4‑5 | `/recordings/{id}/file` 내려받기(내보내기) |

완료 기준: 타임라인에서 임의 시각을 눌러 1초 안에 재생이 시작되고, 세그먼트 경계를 끊김 없이 넘어가며, 녹화가 없는 구간은 건너뛴다.

### 5단계. 설정과 사용자 (M)

| 작업 | 내용 |
|------|------|
| 5‑1 | `AppSettings`를 `EngineSettings`/`ClientSettings`로 분리, `/settings`, `settings.changed` |
| 5‑2 | `/users`, `/auth/password`, 권한 표(6.2절)를 모든 엔드포인트에 적용 |
| 5‑3 | `settings_ui`의 각 페이지와 `UserEditDialog`를 API 경유로 교체. 엔진 상태 화면 추가 |

완료 기준: 원격 PC의 VMS.exe에서 저장 설정을 바꾸면 엔진에 반영된다. Viewer 계정으로는 재생과 설정 API가 403을 돌려준다.

### 6단계. 정리와 서비스화 (M)

| 작업 | 내용 |
|------|------|
| 6‑1 | 클라이언트의 옛 경로 삭제. CMake에서 클라이언트 타깃의 `vms_device`, `vms_record`, Qt Sql 링크 제거 |
| 6‑2 | 서비스 래퍼(`--install`, `--uninstall`, `--service`), 복구 옵션, 정상 종료, 로그 회전 |
| 6‑3 | "원격 접속 허용" 설정과 방화벽 규칙 |
| 6‑4 | `deploy.bat` 갱신, `architecture.md`/`features.md`/`development.md`/`CLAUDE.md` 갱신 |

완료 기준: PC를 재부팅하면 로그인 전에 녹화가 시작된다. 엔진 프로세스를 강제 종료하면 5초 뒤 다시 살아나고 클라이언트가 자동으로 다시 붙는다. 다른 PC의 VMS.exe에서 라이브와 재생이 된다.

### 7단계. 웹 (L)

정적 파일 서빙, 로그인, 채널 상태, 라이브(WebCodecs), 타임라인 재생. 화면 기술(미결정 O5)을 정한 뒤 시작한다.

### AI 단계와의 관계

분석 파이프라인과 검색([intelligent-vms-research.md](intelligent-vms-research.md) 14절)은 처음부터 엔진 안에 만들고 API(`/search`)로만 내보낸다. 4단계가 끝나면 "검색 결과를 눌러 재생"에 필요한 것이 모두 있으므로, 그 뒤 어느 시점에든 끼워 넣을 수 있다. Analyzer와 평가용 데이터 준비는 지금부터 병행할 수 있다.

## 12. 기존 결정의 변경과 미결정 항목

**바뀌는 결정** ([system-overview.md](system-overview.md) 4절)

| 기존 | 변경 | 이유 |
|------|------|------|
| D2: 라이브는 VMS.exe가 카메라에 직접 접속 | 엔진이 중계 | 원격 클라이언트와 웹이 같은 경로를 쓰고, 카메라 접속 수가 줄며, 카메라 계정이 클라이언트로 나가지 않는다 |
| 저장소 읽기: VMS.exe와 웹이 녹화 파일을 직접 읽음 | 엔진이 재생 스트림으로 내보냄 | 클라이언트가 다른 PC에 있을 수 있다 |
| D4: 웹은 엔진과 분리된 프로세스 | 엔진이 API와 정적 파일을 함께 제공 | 기능을 두 번 만들지 않는다. 외부 노출은 앞단 프록시로 분리 |
| D5: 엔진 로컬 API는 HTTP (권장) | HTTP + WebSocket으로 확정. 로컬 전용이 아님 | |
| 카메라 목록은 VMS.exe가 쓰고 엔진이 10초마다 읽음 | 엔진만 쓰고 즉시 알림 | |

**미결정**

| # | 결정할 것 | 권장 |
|---|-----------|------|
| O1 | API 포트 번호 | 8600. 다른 프로그램과 겹치면 설정으로 변경 |
| O2 | 서비스 계정 | 기본 `LocalService`. NAS 녹화 시에만 지정 계정 |
| O3 | HTTPS/WSS 지원 시기 | **일부 구현(2026‑12‑11)**: 인증서를 지정하면 별도 포트에서 HTTPS/WSS (11절 진행 상태 7). 남은 결정: 인증서를 누가 만드나(엔진이 자체 서명 인증서를 만들지), 원격은 HTTPS만 받게 할지 |
| O4 | 오디오 | 프로토콜에는 포함(트랙으로 전송). 클라이언트 재생은 뒤로 미룸 |
| O5 | 웹 화면 기술 | **정해짐**: Vue 3 + Vite + TypeScript (`frontend/`). 빌드 결과(`dist`)를 엔진이 정적 파일로 내려준다 |
| O6 | `device_manager.exe`, `system_settings.exe` 유지 여부 | 디버깅용 클라이언트로 유지. 비용이 `main.cpp` 하나뿐이다 |

## 13. 위험과 대응

| 위험 | 영향 | 대응 |
|------|------|------|
| 엔진이 단일 장애점 | 엔진이 죽으면 화면도 녹화도 멈춤 | 서비스 자동 재시작, 세션별 스레드 격리, [known-issues.md](known-issues.md)의 장시간 동작 결함을 3단계 전에 수정 |
| 중계가 녹화를 방해 | 느린 클라이언트 때문에 녹화 누락 | 세션 스레드는 허브에 넘길 때 기다리지 않음. 구독자별 대기열 상한. 0단계 시제품에서 강제 정지 시험 |
| 지연 증가 | 라이브가 답답해짐 | GOP 보관과 따라잡기. 0단계에서 측정(목표: 추가 100 ms 이내) |
| 메인 스레드 정체 | 긴 조회가 API 전체를 멈춤 | 조회는 작업 스레드, 영상은 미디어 스레드. 메인 스레드에서 DB 쓰기 금지 |
| 한 번에 너무 많이 바뀜 | 오래 동작하지 않는 상태 | 단계마다 동작 유지. 옛 경로는 6단계까지 남김 |
| `QHttpServer`의 한계(WebSocket 공용 포트, 큰 파일 응답) | 스펙 일부 변경 | 0‑4에서 먼저 확인. 대안: WebSocket 별도 포트, 파일은 조각 응답 |
| 평문 HTTP로 원격 접속 | 토큰과 영상이 노출 | 기본은 로컬 전용. 원격 허용 시 경고 표시. O3에서 TLS |
| H.265의 브라우저 재생 | 웹에서 일부 채널이 안 보임 | 웹은 서브 스트림(H.264) 우선. 미지원 시 화면에 사유 표시 |
