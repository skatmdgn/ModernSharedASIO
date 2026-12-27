# ModernSharedASIO 0.5.1

Windows x64에서 Cubase와 브라우저 소리를 함께 재생하는 실험용 ASIO 출력 드라이버입니다. 기존 Steinberg 드라이버와 별도로 **Modern Shared Audio**로 등록합니다.

## 설치와 업데이트

1. GitHub의 Code → Download ZIP을 눌러 압축을 풀고 Cubase 등 오디오 호스트를 종료합니다.
2. **Install.cmd**를 실행합니다. Visual Studio 2022의 C++ 데스크톱 개발 도구, Windows SDK, CMake가 필요합니다. SDK는 ASIO_SDK_DIR, 로컬 asio-sdk, C:\sdk\asio에서 찾고 없으면 [고정된 SDK 버전](https://github.com/audiosdk/asio/tree/496a0765b8bb9c26f764f22f9a9712a937177db2)을 내려받습니다.
3. Release 빌드와 자동 검사가 끝난 뒤 관리자 권한 요청을 승인합니다. Cubase에서 **Modern Shared Audio**를 선택합니다.

이전 버전으로 돌아가려면 호스트를 닫고 **Restore.cmd**를 실행합니다. 직전 DLL의 등록 경로를 복구하므로 이전 버전 폴더를 보관하세요. 첫 설치였다면 등록을 해제합니다. 설치한 DLL 파일은 Program Files 아래 ModernSharedASIO에 남습니다. 원본 ASIOGLLD와 다른 ASIO 장치는 변경하지 않습니다.

## 권장 설정과 보정

Cubase 8에서는 우선 ASIO-Guard High와 512프레임으로 시작하고 MIDI 연주 지연을 줄이고 싶으면 256을 시험하세요. 128은 부하가 낮은 프로젝트에서 권장합니다. Guard를 끌 필요는 없습니다.

**장치나 버퍼를 바꿀 때 따로 보정할 필요가 없습니다.** 실제 출력 장치와 버퍼 크기에 맞춰 저장값을 불러오고, 일반 재생 중 안정적인 구간에서 자동으로 갱신합니다. Calibrate.cmd는 Cubase를 닫고 현재 조합을 미리 12초간 무음으로 측정하고 싶을 때만 사용합니다. 자동 보정과 무음 측정 모두 녹음 장치를 열지 않습니다.

Clock은 Windows가 보고한 시각에 근거한 추정치이고 ASIO는 호스트 조회 시 반환하는 값입니다. Underruns는 현재 출력 스트림에서 오디오가 모자랐던 횟수입니다. 반복적으로 부족하면 다음 실행에서 큐 여유를 늘립니다.

[부하 검증 결과와 선택형 물리 측정 안내](docs/TIMING-v05.md)

설정창 아래에는 최근 약 1초 동안 감지된 신호가 표시됩니다. Host는 콜백 직후의 작성 버퍼, FIFO는 드라이버가 큐에 넣은 반대쪽 버퍼, Render는 Windows에 제출 성공한 버퍼의 변환 전 신호입니다. 지연 작성 시 Host만 꺼져도 정상일 수 있습니다. Render 표시는 스피커에서 소리가 났다는 보증이 아닙니다. 창을 열면 호스트가 재생을 중단하는 환경에서는 종료 로그를 참고하세요.

종료 로그의 paced 값은 타이머 사용 여부이며 short_intervals는 정상 블록 시간 절반보다 짧은 호출 간격 횟수입니다. host_signal_ms, fifo_signal_ms, render_signal_ms는 마지막 감지 시점의 시스템 가동 시간(ms)입니다. 신호가 없으면 0입니다. 오디오 내용은 기록하지 않습니다.

## 재생 테스트

- 설정창은 Windows에서 활성 상태인 출력만 0.5초마다 갱신합니다. [Playing]은 현재 열린 장치를 나타냅니다. 장치를 선택하고 Apply를 누르면 재시작 없이 전환합니다.
- 헤드셋을 분리하면 기본 출력으로 전환을 시도합니다. 다시 연결하면 선호 장치를 다시 사용합니다. Windows 기본 장치를 따르려면 첫 항목을 선택합니다. 전환 시 짧게 끊길 수 있습니다. 헤드셋 분리 시 스피커로 소리가 날 수 있습니다.
- 초기 ASIO 레이트는 선택한 장치를 따릅니다. 세션 도중 44.1 ↔ 48 kHz 전환에는 Windows 공유 모드 SRC를 씁니다. 모노 통화 프로필과 녹음 입력은 지원하지 않습니다.
- ASIO frames에서 128, 256, 512, 1024를 선택할 수 있습니다. 기본값은 512입니다. 작업을 저장하고 재생을 멈춘 뒤 Apply를 누르세요. 드라이버가 호스트에 재초기화를 요청하며 재생이 잠시 멈출 수 있습니다. 창을 다시 열어 active 값으로 적용 여부를 확인하세요. 호스트가 요청을 미루거나 다른 크기를 선택하면 실제 값이 다를 수 있습니다.
- 변경되지 않으면 Cubase에서 드라이버를 다시 선택하세요. 소리가 안 나면 Cubase를 닫고 Reset512.cmd를 실행한 뒤 다시 시작하세요. 직전 설치 버전으로 돌아가려면 Restore.cmd를 사용하세요.
- 종료 기록은 %TEMP%\ModernSharedASIO-debug.log에 있습니다. rate, mix_rate, shared_src, switch_failures, last_switch_hr로 장치 전환을 확인합니다. handoffs는 재연결 성공 횟수이며 session_underrun_frames와 session_stream_errors는 전환 전후를 합산합니다. 다른 렌더 통계는 마지막 스트림 기준입니다.

## Engineering

The ASIO producer writes planar Float32 audio into an interleaved SPSC FIFO. An event-driven WASAPI render thread consumes it under MMCSS. Same-rate playback prefers IAudioClient3. Shared SRC uses IAudioClient with AUTOCONVERTPCM and SRC_DEFAULT_QUALITY. No host callback runs on the render worker. Endpoint monitoring runs on a separate control thread.

The default queue target remains 1024 frames at a 512-frame block. Smaller blocks have a floor to accommodate one nominal 10 ms render interval plus one producer block. This is a scheduling target. The clock estimate excludes unknown downstream hardware delays. The preflight creates the COM object without opening a physical device. Hardware, VSTi load and hotplug require a real Windows host.

For build-only checks, run powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/setup.ps1 -CheckOnly. The CI runner separately exercises installation and rollback. External SDK headers and the original proprietary driver are excluded. See [SDK notes](docs/SDK_COMPATIBILITY.md) and [historical development notes](docs/HISTORY-v02.md).
