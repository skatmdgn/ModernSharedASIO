# ModernSharedASIO 0.5.2

Windows x64에서 Cubase와 브라우저 소리를 함께 재생하는 실험용 ASIO 출력 드라이버입니다. 기존 Steinberg 드라이버와 별도로 **Modern Shared Audio**로 등록합니다.

## 설치와 업데이트

1. GitHub의 Code → Download ZIP을 눌러 압축을 풀고 Cubase 등 오디오 호스트를 종료합니다.
2. **Install.cmd**를 실행합니다. Visual Studio 2022의 C++ 데스크톱 개발 도구, Windows SDK, CMake가 필요합니다. SDK는 ASIO_SDK_DIR, 로컬 asio-sdk, C:\sdk\asio에서 찾고 없으면 [고정된 SDK 버전](https://github.com/audiosdk/asio/tree/496a0765b8bb9c26f764f22f9a9712a937177db2)을 내려받습니다.
3. Release 빌드와 자동 검사가 끝난 뒤 관리자 권한 요청을 승인합니다. Cubase에서 **Modern Shared Audio**를 선택합니다.

이전 버전으로 돌아가려면 호스트를 닫고 **Restore.cmd**를 실행합니다. 직전 DLL의 등록 경로를 복구하므로 이전 버전 폴더를 보관하세요. 첫 설치였다면 등록을 해제합니다. 설치한 DLL 파일은 Program Files 아래 ModernSharedASIO에 남습니다. 원본 ASIOGLLD와 다른 ASIO 장치는 변경하지 않습니다.

## 어떤 파일을 실행하면 되나요?

일상적인 작업에서는 설치나 업데이트 때만 `Install.cmd`를 실행하세요.

| 파일 | 용도 | 필수 여부 |
|---|---|---|
| `Install.cmd` | 드라이버 설치 및 업데이트 | 필수 |
| `Calibrate.cmd` | 현재 조합에서 12초간 무음으로 지연시간 측정 | 선택 · 평소 자동 측정 |
| `MeasureLine.cmd` | 케이블로 라인 출력과 입력을 연결해 왕복 지연시간 측정 | 선택 |
| `AdjustOutput.cmd` | 별도로 측정한 단방향 출력 지연을 기준으로 수동 보정 | 선택 |
| `Reset512.cmd` | 선호 버퍼를 기본값 512로 복구 | 선택 |
| `Restore.cmd` | 직전 설치의 등록 상태로 복구 | 선택 |
| `Uninstall.cmd` | 드라이버와 설치 파일, 현재 사용자의 설정 및 로그 제거 | 제거할 때만 |

장치나 버퍼를 바꾸면 해당 조합의 저장값을 불러옵니다. 최소 5초간 안정적으로 동작하고 신뢰할 만한 표본이 모이면 자동으로 갱신합니다. 일반 재생과 무음 보정은 녹음 입력을 열지 않습니다. 왕복 측정값에는 입력 지연이 섞이므로 `AdjustOutput.cmd`에 그대로 넣지 마세요.

## 버퍼 선택

| 프레임 | 44.1 kHz | 48 kHz | CPU 처리 여유 | 안정성 경향 | 추천 작업 |
|---:|---:|---:|---|---|---|
| 128 | 2.90 ms | 2.67 ms | 적음 | 부하에 민감 | 저지연 MIDI 연주 |
| 256 | 5.80 ms | 5.33 ms | 보통 | 중간 | 가상악기 · 작곡 |
| 512 | 11.61 ms | 10.67 ms | 넉넉함 | 안정적 | 일반 작업 · 기본값 |
| 1024 | 23.22 ms | 21.33 ms | 가장 큼 | 가장 안정적 | 대형 믹스 · 마스터링 |

한 블록의 시간은 프레임 수를 세션 샘플레이트로 나눈 값입니다. 전체 출력 지연에는 드라이버 큐와 장치 지연도 포함됩니다. 작은 버퍼는 연주 반응에 유리하고, 큰 버퍼는 순간적인 CPU 부하를 견디기 쉽습니다. 설정창은 세션 샘플레이트로 시간을 계산합니다.

**Cubase에서는 512로 시작하세요.** 연주가 늦게 느껴지면 256, 128 순으로 줄이고 끊기면 한 단계 올리세요. 무거운 프로젝트는 ASIO-Guard High를 권장합니다. [Steinberg 안내](https://www.steinberg.help/r/cubase-ai/15.0/en/cubase_nuendo/topics/optimizing/optimizing_asio_guard_c.html)에 따르면 미리 처리할 수 있는 트랙에서 끊김을 줄이는 대신 일부 조작의 반응이 늦어질 수 있습니다. 녹음 대기나 모니터링 중인 악기 트랙에는 같은 효과를 기대하기 어렵습니다. 드라이버는 Cubase 설정을 변경하지 않습니다.

[부하 검증 결과와 선택형 물리 측정 안내](docs/TIMING-v05.md)

## 제거

오디오 호스트를 모두 닫고 설치에 사용한 폴더에서 `Uninstall.cmd`를 실행하세요. Y를 누르고 관리자 권한 요청을 승인하면 다음 항목을 삭제합니다.

- PC 전체의 Modern Shared Audio ASIO 및 COM 등록과 Program Files 아래의 검증된 버전별 DLL, 복구용 JSON
- 실행한 계정의 `HKCU\Software\ModernSharedASIO` 설정, 자동 보정값과 수동 오프셋, `%TEMP%\ModernSharedASIO-debug.log`
- 이 폴더에서 0.5.2부터 생성 내역을 기록한 `build-v03` 빌드 결과와 자동 다운로드한 SDK 및 압축 파일

압축을 푼 소스, 다른 폴더의 구버전 빌드, 설치 전부터 있거나 나중에 수정한 파일, 외부 SDK, 다른 사용자 설정은 유지합니다. 이전 설치 폴더의 생성 내역이 없으면 임의로 삭제하지 않습니다. 제거 후에는 `Restore.cmd`로 복구할 수 없습니다.

## 재생 테스트

- 설정창은 Windows에서 활성 상태인 출력만 0.5초마다 갱신합니다. [사용 중]은 현재 열린 장치를 나타냅니다. 장치를 선택하고 적용을 누르면 재시작 없이 전환합니다.
- 헤드셋을 분리하면 기본 출력으로 전환을 시도합니다. 다시 연결하면 선호 장치를 다시 사용합니다. Windows 기본 장치를 따르려면 첫 항목을 선택합니다. 전환 시 짧게 끊길 수 있습니다. 헤드셋 분리 시 스피커로 소리가 날 수 있습니다.
- 초기 ASIO 레이트는 선택한 장치를 따릅니다. 세션 도중 44.1 ↔ 48 kHz 전환에는 Windows 공유 모드 SRC를 씁니다. 모노 통화 프로필과 녹음 입력은 지원하지 않습니다.
- ASIO 버퍼에서 128, 256, 512, 1024를 선택할 수 있습니다. 기본값은 512입니다. 작업을 저장하고 재생을 멈춘 뒤 적용을 누르세요. 드라이버가 호스트에 재초기화를 요청하며 재생이 잠시 멈출 수 있습니다. 창을 다시 열어 현재 프레임 수로 적용 여부를 확인하세요. 호스트가 요청을 미루거나 다른 크기를 선택하면 실제 값이 다를 수 있습니다.
- 변경되지 않으면 Cubase에서 드라이버를 다시 선택하세요. 소리가 안 나면 Cubase를 닫고 Reset512.cmd를 실행한 뒤 다시 시작하세요. 직전 설치 버전으로 돌아가려면 Restore.cmd를 사용하세요.
- 종료 기록은 %TEMP%\ModernSharedASIO-debug.log에 있습니다. rate, mix_rate, shared_src, switch_failures, last_switch_hr로 장치 전환을 확인합니다. handoffs는 재연결 성공 횟수이며 session_underrun_frames와 session_stream_errors는 전환 전후를 합산합니다. 다른 렌더 통계는 마지막 스트림 기준입니다. 로그가 2 MiB 이상이면 추가 기록을 중지합니다. 오디오 내용은 기록하지 않습니다.

## Engineering

The ASIO producer writes planar Float32 audio into an interleaved SPSC FIFO. An event-driven WASAPI render thread consumes it under MMCSS. Same-rate playback prefers IAudioClient3. Shared SRC uses IAudioClient with AUTOCONVERTPCM and SRC_DEFAULT_QUALITY. No host callback runs on the render worker. Endpoint monitoring runs on a separate control thread.

The default queue target remains 1024 frames at a 512-frame block. Smaller blocks have a floor to accommodate one nominal 10 ms render interval plus one producer block. This is a scheduling target. The clock estimate excludes unknown downstream hardware delays. The preflight creates the COM object without opening a physical device. Hardware, VSTi load and hotplug require a real Windows host.

For build-only checks, run powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/setup.ps1 -CheckOnly. The CI runner separately exercises installation and rollback. External SDK headers and the original proprietary driver are excluded. See [SDK notes](docs/SDK_COMPATIBILITY.md) and [historical development notes](docs/HISTORY-v02.md).
