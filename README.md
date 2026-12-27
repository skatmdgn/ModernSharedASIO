# ModernSharedASIO 0.3.1

Windows x64에서 Cubase와 브라우저 소리를 함께 재생하는 실험용 ASIO 출력 드라이버입니다. 기존 Steinberg 드라이버와 별도로 **Modern Shared Audio**로 등록합니다.

## 설치와 업데이트

1. GitHub의 Code → Download ZIP을 눌러 압축을 풀고 Cubase 등 오디오 호스트를 종료합니다.
2. **Install.cmd**를 실행합니다. Visual Studio 2022의 C++ 데스크톱 개발 도구, Windows SDK, CMake가 필요합니다. SDK는 ASIO_SDK_DIR, 로컬 asio-sdk, C:\sdk\asio에서 찾고 없으면 [고정된 SDK 버전](https://github.com/audiosdk/asio/tree/496a0765b8bb9c26f764f22f9a9712a937177db2)을 내려받습니다.
3. Release 빌드와 자동 검사가 끝난 뒤 관리자 권한 요청을 승인합니다. Cubase에서 **Modern Shared Audio**를 선택합니다.

이전 버전으로 돌아가려면 호스트를 닫고 **Restore.cmd**를 실행합니다. 직전 DLL의 등록 경로를 복구하므로 이전 버전 폴더를 보관하세요. 첫 설치였다면 등록을 해제합니다. 설치한 DLL 파일은 Program Files 아래 ModernSharedASIO에 남습니다. 원본 ASIOGLLD와 다른 ASIO 장치는 변경하지 않습니다.

## 재생 테스트

- 설정창은 Windows에서 활성 상태인 출력만 0.5초마다 갱신합니다. [Playing]은 현재 열린 장치를 나타냅니다. 장치를 선택하고 Apply를 누르면 재시작 없이 전환합니다.
- 헤드셋을 분리하면 기본 출력으로 전환을 시도합니다. 다시 연결하면 선호 장치를 다시 사용합니다. Windows 기본 장치를 따르려면 첫 항목을 선택합니다. 전환 시 짧게 끊길 수 있습니다. 헤드셋 분리 시 스피커로 소리가 날 수 있습니다.
- 초기 ASIO 레이트는 선택한 장치를 따릅니다. 세션 도중 44.1 ↔ 48 kHz 전환에는 Windows 공유 모드 SRC를 씁니다. 모노 통화 프로필과 녹음 입력은 지원하지 않습니다.
- ASIO 블록은 512프레임으로 고정됩니다. 이전 버전의 BlockFrames 값은 무시합니다. 선택 중인 장치가 분리되면 다른 출력을 선택하거나 재연결할 때까지 Apply가 비활성화됩니다.
- 종료 기록은 %TEMP%\ModernSharedASIO-debug.log에 있습니다. rate, mix_rate, shared_src, switch_failures, last_switch_hr로 장치 전환을 확인합니다. handoffs는 재연결 성공 횟수이며 session_underrun_frames와 session_stream_errors는 전환 전후를 합산합니다. 다른 렌더 통계는 마지막 스트림 기준입니다.

## Engineering

The ASIO producer writes planar Float32 audio into an interleaved SPSC FIFO. An event-driven WASAPI render thread consumes it under MMCSS. Same-rate playback prefers IAudioClient3. Shared SRC uses IAudioClient with AUTOCONVERTPCM and SRC_DEFAULT_QUALITY. No host callback runs on the render worker. Endpoint monitoring runs on a separate control thread.

The default queue target remains 1024 frames at a 512-frame block. Smaller blocks have a floor to accommodate one nominal 10 ms render interval plus one producer block. This is a scheduling target. Physical latency and Cubase timing compensation still require loopback measurements. The preflight creates the COM object without opening a physical device. Hardware, VSTi load and hotplug require a real Windows host.

For build-only checks, run powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/setup.ps1 -CheckOnly. The CI runner separately exercises installation and rollback. External SDK headers and the original proprietary driver are excluded. See [SDK notes](docs/SDK_COMPATIBILITY.md) and [historical development notes](docs/HISTORY-v02.md).
