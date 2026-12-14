# 알려진 이슈

마지막 갱신: 2026‑12‑12 ("남은 이슈"를 지금 코드와 대조해 다시 적음; "수정 완료"는 2026‑09‑06 그대로). 리뷰(2026‑09‑06)에서 나온 결함 중 **수정된 것은 아래 "수정 완료"로 옮기고, 남은 것만 표에 둔다.**

## 남은 이슈

### 설계 재고

2026‑12‑12 에 지금 코드와 대조해 다시 적었다. 라이브가 엔진 중계로 바뀌면서(2026‑12) R1~R3 은 대부분 사라졌다.

| # | 이슈 | 위치 | 지금 상태 |
|---|------|------|------|
| R1 | `StreamReceiver::open()`이 호출 스레드에서 블로킹 | `stream_receiver.cpp`, `add_camera_dialog.cpp` 의 미리보기 | **해소(2026‑12‑12).** `open(url)` 은 주소만 기억하고 바로 돌아오며, 접속은 `start()` 뒤에 리시버 스레드가 한다(`connectDirect`). 결과는 `connected()` 또는 `error()` + `disconnected()` 로 온다. 닿지 않는 주소에서 `open()` + `start()` 0 ms, 5초 뒤 오류; 접속 도중의 `stop()` 25 ms. 라이브와 재생은 전부터 중계 모드(`openRelay()`)만 쓴다 |
| R2 | 레이아웃 전환마다 전 채널 RTSP 재접속 | `main_window.cpp` `syncLiveStreams()` | **해소.** 클라이언트는 엔진에 WebSocket 으로 붙고, 카메라와의 RTSP 세션은 엔진이 유지한다(녹화 중인 메인 스트림은 공유, 서브는 마지막 시청자가 떠나고 10초 뒤에 닫는다). 메인↔서브 전환 때 다시 붙는 것은 엔진과의 중계 연결뿐이다 |
| R3 | 자동 재접속 없음 | `stream_manager.cpp`, `media_stream.cpp` | **해소.** 중계 연결은 2초마다 스스로 다시 시도하고, 엔진의 세션은 5초 뒤에 카메라에 다시 붙는다. 셀에는 그동안의 상태(접속 중 / 카메라 재접속 중 / 엔진 끊김)가 표시된다 |
| R4 | 스케일링이 GUI 스레드 | `video_widget.cpp` `updateDisplay()` | **남아 있지만 작다(2026‑12‑12 측정).** `QImage::scaled(Smooth)` 한 번이 2560×1440 → 1600×900 에서 1.9 ms, 640×360 → 530×298 에서 0.25 ms, 1920×1080 → 400×225 에서 0.28 ms 다(이 PC, -O2). 30 fps 로 치면 1분할 메인 스트림은 GUI 스레드의 6 % 쯤, 16분할 서브 스트림은 0.2 ms × 16 × 30 = 10 % 쯤이다. 리시버 스레드로 옮기는 일은 16채널 실측에서 UI 가 실제로 느릴 때 한다. **16채널 실측(2026‑12‑14, 가상 카메라 16대, 서브 스트림 800×450 H.264 30 fps, 16분할, 20코어 PC, Debug 빌드):** VMS.exe 전체가 코어 1.5~2개분(전체 CPU 의 7~10 %), 그중 GUI 스레드는 20~22 %, 디코드 스레드는 채널마다 6~10 % 였고 엔진은 10~20 % 였다. 전체 화면(1920×1080)에서도 GUI 스레드는 20 % 였다. 따라서 지금은 옮기지 않는다. 더 큰 비용은 따로 있다: 리시버 스레드가 프레임마다 RGB32 `QImage` 를 복사해 넘긴다(1440p 는 장당 14.7 MB) |
| R5 | DB 비밀번호 평문 | `camera_store.cpp` | 그대로. 카메라 비밀번호는 `config.db` 에 평문이다(API 응답에는 나가지 않는다). 제품화 때 DPAPI 등 검토 |
| R6 | 게이트웨이 미조회 | `onvif_client.cpp`, `network_settings_dialog.cpp` | **고침(2026‑12‑12).** `GetNetworkDefaultGateway` 의 응답을 읽어 네트워크 설정 대화상자의 게이트웨이 칸에 넣는다. 다만 시험 카메라(NS304HD / NS6104HD)는 이 요청을 구현하지 않아(400 "not implemented") 칸이 여전히 비고, 로그에 "알려 주지 않았다"고 나온다. 응답하는 카메라로는 확인하지 못했다(흉내 서버로만) |
| R7 | Media2 전용 카메라 | `onvif_client.cpp` | 고침(가짜 서버로만 확인). `GetProfiles` / `GetStreamUri`를 ver10 Media 로 먼저 묻고, 오류이거나 프로파일이 0개면 같은 주소에 Media2(ver20) 형식으로 한 번 더 묻는다. Media2 만 있는 실제 카메라가 없어 실물로는 확인하지 못했다 |
| R8 | Basic 인증 선제 전송 제거는 동작 변경 | `onvif_client.cpp` | 그대로. 401 을 보내지 않고 Basic 만 받는 카메라가 있다면 실카메라로 확인 필요 |
| R9 | 카메라 트리의 온라인 아이콘은 "도달 가능" 뜻 | `camera_tree.cpp` | 부분 해소. 트리의 상태는 엔진이 알려 주는 스트림 상태(녹화 세션 / 헬스 체크)이고, 화면에 실제로 나오고 있는지는 라이브 셀의 상태 글자로 본다 |

엔진 쪽에서 새로 생긴 "아직 하지 않은 것"은 `doc/engine-architecture.md` 의 진행표와 코드의 `TODO(analyzer)` / `TODO(search)` 에 있다.

### 컴파일되지만 연결되지 않은 코드

| 클래스/함수 | 상태 |
|-------------|------|
| `Recorder`, `VideoDecoder`, `PlaybackController` | 삭제됨 (2026‑12). 녹화는 `libs/record`, 재생은 엔진의 `libs/playback` 이 한다 |
| `PtzControl` | 연결됨(2026‑12‑12). 라이브 칸의 오른쪽 클릭 메뉴 "PTZ 조작". 실제 PTZ 카메라로는 확인하지 못했다 |
| `MainWindow::onAddCamera`, `onDiscoverCameras` | 메뉴바가 숨겨져 호출 경로 없음 |
| "녹화 일정" 탭 | 카메라별 녹화 켜기/끄기와 주간(요일 × 시간) 일정이 있다. 이벤트 녹화는 없다 |

## 수정 완료 (2026‑09‑06)

| 리뷰 # | 이슈 | 수정 내용 |
|--------|------|-----------|
| 1 | 스트림 중지 후 dangling 포인터 (UAF) | `VideoWidget`, `VideoGrid::StreamInfo` 가 `QPointer<StreamReceiver>` 사용. `CameraManager::stopStream` 은 `deleteLater`. `MainWindow` 가 `streamStopped` 를 받아 그리드 슬롯을 비움(메인/서브 전환 중엔 유지) |
| 2 | `terminate()` + 뮤텍스 데드락 | `AVFormatContext::interrupt_callback` 도입. `stop()` 은 플래그를 세우고 `wait()` 만 한다. 기존 `stop()` 은 `isRunning()` 을 자체 멤버로 가려서 `wait()` 조차 실행되지 않던 문제도 함께 해결 |
| 3 | RTSP 타임아웃 옵션명 (`stimeout`) | `timeout` 으로 변경. 디먹서가 소비하지 않은 옵션은 경고 로그 |
| 4 | "Add Device" 로 추가한 카메라 재생 불가 | 자격 증명을 채운 `AddCameraDialog` 를 열고 접속 테스트를 자동 실행. `onvifPath` 에 전체 URL 이 들어가던 문제 해소 |
| 5 | ONVIF 서비스 네임스페이스 느슨한 매칭 | 정확한 네임스페이스 비교. Media2 는 폴백으로만 사용 |
| 6 | Basic 인증 평문 선제 전송 | 제거 (R8 참고) |
| 8 | "Online" 의미 충돌 | 우클릭 메뉴는 실제 스트리밍 여부로 결정. 트리의 Start Stream 은 `MainWindow` 를 거쳐 그리드에 배치. 핑 결과를 `refreshCameras` 가 덮어쓰지 않음 |
| 9 | 에러/끊김 미처리 | `CameraManager` 가 `disconnected` 를 받아 `stopStream` → Offline + 그리드 정리. `error` 는 `streamError` 로 상태바에 표시. EOF 도 끊김으로 처리(무한 루프 제거) |
| 10 | WS‑Discovery 중복 전송 | `DeviceDiscovery` 에서 제거. `OnvifClient` 만 담당 |
| 11 | 디코더 스레드 과다 | 720p 초과 4개, 이하 2개 |
| 13 | 로그 핸들러 비스레드안전, 로그 위치 | 뮤텍스 추가. `%APPDATA%/VMS/VMS/vms_debug.log` 로 이동 |
| 15 | `stream->duration == AV_NOPTS_VALUE` | 컨테이너 duration 으로 폴백. pts 는 `best_effort_timestamp` 우선 |
| 16 | 네트워크 설정 변경 시 대화상자 중복 | 게이트웨이 응답까지 기다렸다가 한 번만 안내 |
| 17 | DHCP 주소 미표시 | `FromDHCP` 파싱 |
| 18 | 재시도 판단이 문자열 매칭 | `HttpStatusCodeAttribute` 사용 |
| 19 | GUI 스레드 `wait(1000)`, `msleep(100)` | 제거 |
| 20 | 프레임 스레딩 + `receive_frame` 1회 | `EAGAIN` 까지 반복. 초기 EAGAIN 을 오류로 세지 않음 |
| 21 | `CameraTree::onEditCamera` 빈 함수 | `cameraEditRequested` → `MainWindow` 가 편집 대화상자 열기 |
| 22 | 경고 플래그 없음 | `-Wall -Wextra` 추가, 경고 0 |
| 23 | 미사용 링크 | `Qt6::OpenGLWidgets`, `Qt6::Concurrent` 제거 |
| (신규) | 스트림 도중 해상도/픽셀 포맷 변경 시 버퍼 오버런 | 프레임마다 스케일러 입력 형식을 확인하고 바뀌면 재생성 |
| (신규) | `VideoGrid::addStream` 이 꽉 찬 슬롯을 빼앗을 때 이전 매핑이 남음 | 빼앗긴 스트림을 목록에서 제거 |
| (신규) | 카메라 편집 후 트리/장치표 미갱신 | `cameraUpdated` 연결 |
| (신규) | **장치 검색이 아무것도 못 찾음** | 원인: 소켓을 `0.0.0.0`에 바인드해 멀티캐스트를 보내면 OS가 기본 경로 인터페이스로만 내보내는데, 개발 PC는 VPN 어댑터(172.17.x)가 기본 경로라 카메라 LAN(192.168.1.x)에 프로브가 안 나감. 수정: `local_interfaces` 도입, 인터페이스마다 소켓 바인드 + `setMulticastInterface`, 프로브 재전송, Device Manage 탭에 NIC 선택 콤보. 검증: LAN NIC 로 ONVIF 카메라 5대 발견, VPN NIC 로는 0대 |
| (신규) | 공유기가 UPnP 카메라로 오탐 | SSDP 제외 규칙에 `igd.xml`, `vxWorks` 추가 |
