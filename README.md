# Phone Twin v4 — 스캔 · 웹 · 언리얼(ARKO) · ESP32 UWB 연동

휴대폰으로 공간을 스캔하고, 스캔을 GitHub에 올려 **웹에서 보고**, **언리얼(ARKO_PROJECT)로 자동으로 가져와**,
휴대폰 또는 **ESP32(UWB 위치 + IMU 회전)** 의 위치로 사물과의 거리를 실시간 계산해 **진동과 소리**를 바꿉니다.

- 웹 뷰어: https://jy3266.github.io/PhoneTwin/
- 통신·저장 규격: [PROTOCOL.md](PROTOCOL.md)
- v3 앱(`studio.junoh.phonetwin`)은 그대로 두고, v4는 별도 앱(`studio.junoh.phonetwin.v4`, 이름 "Phone Twin v4")으로 함께 설치됩니다.

```
                 ┌──────────── GitHub (jy3266/PhoneTwin) ─────────────┐
 휴대폰 v4 ──스캔 업로드──▶ scans/*.ply·json ──────▶ GitHub Pages 웹 뷰어
     │                         │
     │                         └──자동 내려받기──▶ ARKO_PROJECT/PhoneTwinScans → Content 포인트클라우드 에셋
     │
     │  같은 Wi-Fi · UDP (2~10 ms)
     ├── PTP1 위치·방향 ─────────▶ 언리얼 :7777 ◀──────── PTE1 UWB 위치 + IMU ── ESP32
     ◀── PTH1 진동 세기 (:4211) ──┤  거리 계산 · 소리 재생 ├── PTH1 진동 세기 (:4210) ──▶ ESP32 진동 모터
```

## 0. 앱 설치 (안드로이드 · 아이폰)

| | 안드로이드 | 아이폰 |
|---|---|---|
| 설치 파일 | [`install/PhoneTwin-Android-v4.apk`](https://github.com/jy3266/PhoneTwin/raw/main/install/PhoneTwin-Android-v4.apk) | [`install/PhoneTwin-iOS-v4.ipa`](https://github.com/jy3266/PhoneTwin/raw/main/install/PhoneTwin-iOS-v4.ipa) |
| 다른 받는 곳 | [Releases v0.4.0](https://github.com/jy3266/PhoneTwin/releases/tag/v0.4.0) | [Releases v0.4.0](https://github.com/jy3266/PhoneTwin/releases/tag/v0.4.0) |
| 필요한 것 | Android 8.0 이상, ARCore 지원 기종 | iOS 16 이상 iPhone, Windows PC + USB 케이블 + Apple ID |
| 설치 방법 | 휴대폰에서 APK를 받아 바로 설치 | PC에서 Sideloadly로 설치 (Mac 필요 없음) |
| 유지 | 한 번 설치하면 끝 | 무료 Apple ID는 **7일마다 다시 설치** |
| 스캔 | Depth API 지원 기종은 컬러 고밀도 | LiDAR 있는 Pro 모델은 컬러 고밀도, 그 외는 성김 |

### 안드로이드

1. 휴대폰 브라우저에서 위 표의 **APK 링크**를 열어 내려받습니다(또는 PC에서 받아 USB로 휴대폰에 복사).
2. 내려받은 `PhoneTwin-Android-v4.apk`를 누릅니다. "출처를 알 수 없는 앱" 경고가 나오면 **설정 → 이 출처 허용**을 켜고 돌아와 **설치**를 누릅니다.
3. 앱 이름은 **Phone Twin v4**입니다. 예전 v3 앱과 따로 설치되므로 v3를 지울 필요가 없습니다.
4. 처음 실행하면 **카메라 권한**을 허용합니다. "Google Play 서비스 AR(ARCore)" 설치·업데이트 화면이 나오면 설치합니다.
5. 새 버전이 나오면 같은 방법으로 덮어 설치하면 됩니다(스캔·설정은 그대로 남음).

### 아이폰 (Windows PC에서 Sideloadly로)

App Store에 올린 앱이 아니라서, 내 Apple ID로 서명해 직접 설치합니다.

1. **PC 준비:** Windows에 **iTunes**(Microsoft Store 버전이 아닌 [Apple 웹사이트 버전](https://www.apple.com/kr/itunes/))와 **[Sideloadly](https://sideloadly.io/)**를 설치합니다.
2. PC에서 위 표의 **IPA 링크**로 `PhoneTwin-iOS-v4.ipa`를 내려받습니다.
3. 아이폰을 USB로 PC에 연결하고, 아이폰에 "이 컴퓨터를 신뢰하겠습니까?"가 나오면 **신뢰**를 누릅니다.
4. Sideloadly를 열고 IPA 파일을 창에 끌어다 놓습니다. 위쪽에서 연결된 아이폰을 고르고 **Apple account**에 Apple ID를 넣은 뒤 **Start**를 누릅니다(Apple ID 암호, 2단계 인증 코드를 물으면 입력).
5. "Done"이 나오면 아이폰에서:
   - 설정 → 일반 → **VPN 및 기기 관리** → 내 Apple ID → **신뢰**
   - 설정 → 개인정보 보호 및 보안 → **개발자 모드** 켜기 → 아이폰 재시동 후 "켜기" 확인
6. **Phone Twin v4** 앱을 열고 **카메라**를 허용합니다. 언리얼·ESP32로 처음 보낼 때 나오는 **로컬 네트워크** 접근도 허용합니다.
7. **7일 뒤 앱이 열리지 않으면** 3~4번을 다시 하면 됩니다(스캔·설정은 남음). 유료 Apple 개발자 계정($99/년)으로 설치하면 1년 동안 유지됩니다.

> 두 앱은 같은 스캔 파일·GitHub 저장소·언리얼·ESP32 신호를 씁니다. 안드로이드에서 찍어 올린 스캔을 아이폰에서 불러오거나 그 반대도 됩니다.

## v4에서 바뀐 것

| 요청 | 구현 |
|---|---|
| 스캔할 때만 전체화면, 끝나면 원래 화면 | 스캔 시작 시 상단바·설정창·시스템 바를 모두 숨기고, 카메라 화면 + 점 수 + `완료·저장`/`취소`만 남깁니다. 완료·취소·점 부족·저장 실패 어느 경우든 원래 UI로 돌아옵니다. |
| 화각이 좁아지는 문제, 넓은 렌즈 | ① ARCore가 허용하는 카메라 설정 중 **수평 화각이 가장 넓은 것**을 자동 선택(설정 0번에 화각°·렌즈 ID 표시). ② 스캔 중에는 카메라 영상을 **잘라내지 않고 전체를 표시**(위아래 검은 띠). 세로 화면에서 좌우로 약 1.6배 넓게 보입니다. ③ 깊이 모드를 켤 때 카메라 설정이 바뀌면 원래 설정으로 되돌립니다. |
| 스캔 정밀도 | 점 간격 2.5 → **1.5 cm**, 같은 칸의 측정값을 **신뢰도·거리 가중 평균**(한 번 찍힌 값이 아니라 여러 번의 평균), **2번 이상 관측된 칸만 저장**, 깊이 경계의 떠다니는 점 제거, 너무 빨리 움직인 프레임 제외, 깊이 픽셀 전부 사용, 최대 80만 점. |
| 웹 연동 · GitHub | 앱 설정 8번에서 스캔을 GitHub에 한 커밋으로 업로드 → GitHub Pages 웹 뷰어에서 3D로 보기(A·B, 사물, AI 사물 이름표 포함). |
| 언리얼 자동 반입 | ARKO_PROJECT에 C++ 플러그인 `PhoneTwinLink` 추가. 에디터가 켜져 있으면 90초마다 GitHub를 확인해 새 스캔(.ply/.json)을 `ARKO_PROJECT/PhoneTwinScans/`로 받고, Content 안에는 **LiDAR 포인트클라우드 에셋**(`/Game/PhoneTwinScans/<id>_Cloud`)을 만듭니다. Play를 누르면 가장 최근 스캔이 자동으로 뜹니다. |
| 휴대폰 ↔ UWB 태그 스위치 | 언리얼 화면 왼쪽 위 패널의 **[1] 휴대폰 / [2] UWB 태그** 버튼(키보드 1·2)으로 위치 입력 장치를 바꿉니다. UWB 태그는 앵커 4개 + 라즈베리파이가 OSC로 보내는 방식(`arduino/`, `pi/`, [arduino/README.md](arduino/README.md))과 예전 ESP32 `PTE1` 방식을 모두 받습니다. |
| 거리 → 진동·소리 | 언리얼이 매 프레임 손(장치) 위치에서 가장 가까운 스캔 표면·사물까지 거리를 재고, 30 Hz로 진동 세기를 ESP32·휴대폰에 보냅니다. 사물마다 직접 만든 소리를 지정하면 가까워질수록 커집니다. |
| 블루투스 vs 웹, 가장 빠른 방식 | **같은 Wi-Fi 안의 UDP**를 선택했습니다(2~10 ms). BLE는 Windows에서 15~50 ms, 인터넷 경유 웹은 50~200 ms 이상입니다. GitHub는 실시간 신호에 쓸 수 없고 **스캔 파일 저장·공유 전용**입니다. 자세한 비교는 PROTOCOL.md §1. |

## 1. 휴대폰 앱

> **모든 반응은 위쪽 "▶ 걷기 테스트 시작"을 눌렀을 때만 시작합니다.** 정렬만 해 두면 아무것도 울리지 않고, 걷기 테스트를 시작하면 휴대폰 진동·사물 소리·ESP32 진동·언리얼 연동(위치 전송과 언리얼의 진동·소리)이 함께 켜지며, 종료하면 모두 멈춥니다. 휴대폰이 언리얼에 연결되어 있으면 언리얼의 ESP32 입력도 이 버튼을 기다립니다(휴대폰 없이 ESP32만 쓸 때는 바로 동작). "진동/ESP32 테스트(1초)" 버튼은 장치 점검용이라 예외입니다.
>
> **GitHub에 올린 스캔 다시 불러오기:** 설정 1번 또는 8번의 **☁ GitHub에 올린 스캔 불러오기…** → 목록(최신이 위)에서 고르면 스캔·A·B·사물·AI 사물이 함께 내려옵니다. 다른 장소에서 2번의 **현장 A·B**를 기록하면 그 스캔이 이 장소에 겹쳐지고, 정렬 결과의 "스캔 A–B / 현장 A–B · 차이 %"와 **AR 겹쳐보기**로 두 공간의 크기를 비교할 수 있습니다(크기 비교 때는 "스케일 보정"을 끄세요). 공개 저장소는 토큰 없이 읽습니다.

1. 앱을 설치합니다 — 안드로이드·아이폰 모두 위 **0. 앱 설치** 참고.
2. 스캔: 설정 ▼ → **0 · 스캔 시작** → 전체화면에서 벽·가구를 0.5~3 m 거리에서 천천히 훑기 → **완료·저장**.
   - 너무 빨리 움직이면 그 프레임은 버립니다. 천천히 돌수록 정밀해집니다.
   - "관측 횟수"를 3으로 올리면 잡음이 더 줄고, 1로 내리면 점이 늘어납니다.
3. **8 · GitHub 업로드**
   - GitHub → Settings → Developer settings → **Fine-grained tokens** → Generate. Repository access: `jy3266/PhoneTwin`만, Permissions → **Contents: Read and write**.
   - 앱에 저장소 `jy3266/PhoneTwin`, 브랜치 `main`, 토큰을 넣고 **현재 스캔 업로드**(또는 "스캔 저장 후 자동 업로드" 체크).
   - 1~2분 뒤 웹 뷰어에 나타나고, 언리얼 에디터에는 다음 확인 주기(최대 90초)에 들어옵니다.
   - 토큰은 휴대폰 안에만 저장됩니다. 토큰을 코드나 저장소에 넣지 마세요.
4. **9 · 언리얼 연동**: PC의 IPv4(명령 프롬프트 `ipconfig`)를 넣고 **송신 시작**. "언리얼이 계산한 진동 사용"을 켜면 언리얼 값으로 진동합니다(신호가 끊기면 휴대폰 자체 계산으로 돌아감).

## 1-1. iPhone 앱 (`ios/`)

안드로이드 앱과 같은 기능의 iPhone 버전입니다(Swift · ARKit). 스캔 파일(PLY)·GitHub 스캔·언리얼(PTP1/PTH1)·ESP32 신호가 모두 같아서 웹·언리얼·ESP32는 그대로 씁니다.

- **설치:** 위 **0. 앱 설치 → 아이폰** 참고 (Windows PC + Sideloadly, Mac 필요 없음).
- **스캔:** LiDAR가 있는 iPhone(Pro 모델)은 컬러 고밀도 스캔, 그 외 기종은 특징점 스캔(성김)입니다.
- **다른 점:** AI 사물 인식은 안드로이드 앱만 합니다(인식된 사물은 GitHub 스캔을 불러오면 함께 들어와 소리가 납니다). 7번 Windows 모니터는 없습니다. ESP32에는 브로드캐스트 주소(x.x.x.255) 대신 실제 IP를 넣으세요. 처음 송신할 때 "로컬 네트워크" 접근을 허용하세요.
- **빌드:** `ios/`를 고쳐 push하면 GitHub Actions(`.github/workflows/ios.yml`)가 macOS에서 단위 테스트 후 IPA를 만듭니다(Actions 실행 결과의 Artifacts). Mac이 있으면 `brew install xcodegen && cd ios && xcodegen generate` 후 Xcode로 열어도 됩니다.

## 2. 언리얼 (ARKO_PROJECT)

ARKO_PROJECT에 이미 설치·빌드되어 있습니다(`Plugins/PhoneTwinLink`, `Source/`). 이 저장소의 `unreal/ARKO_PROJECT/`는 팀원 공유용 사본입니다.

1. 에디터를 다시 열면 됩니다. "모듈을 다시 빌드할까요?"가 뜨면 **예**(Visual Studio 2022 필요).
2. 아무 레벨에서 **Play** → 자동으로 `PhoneTwinScan_Auto` 액터가 생기고 가장 최근 스캔이 뜹니다. 왼쪽 위 패널:
   - **[1] 휴대폰 / [2] ESP32** — 입력 장치 스위치. 초록 = 신호 수신 중, 주황 = 선택했지만 신호 없음.
   - Play하면 **스캔 전체를 멀리서 내려다보는 카메라**로 시작합니다. **[V]** 보기 전환(전체 → 장치 시점 → 레벨 캐릭터), 전체 보기에서 **Q·E** 회전, **마우스 휠·Z·X** 거리.
   - **[ ]** 점 크기 줄이기·키우기(기본 0.7, 둥근 점, Per Point 크기 — 사물 윤곽이 또렷하게). Details > Scan의 `Point Size`·`Point Scaling`·`Round Points`로 고정.
   - 관객은 하늘색 기둥(바닥 → 장치 높이)으로, 전체 보기에서는 각 사물까지 바닥 거리선과 cm가 표시됩니다.
   - **[C]** 장치 시점으로 보기, **[H]** 템플릿 레벨 메쉬 숨기기, **[N]** 다음 스캔, **[G]** GitHub 동기화, **[M]** 마우스 커서(버튼 클릭용).
   - 콘솔: `PhoneTwin.Source esp32`, `PhoneTwin.Follow`, `PhoneTwin.NextScan`, 에디터에서 `PhoneTwin.Sync`, `PhoneTwin.ImportAll`.
3. 세부 조정은 레벨에 **Phone Twin Scan** 액터를 직접 놓고 Details에서 바꿉니다(직접 놓으면 자동 생성은 생기지 않음).
   - **Reaction**: 반응 시작 거리(기본 30 cm), 접촉 거리(3 cm), 손 위치 오프셋, 바닥 제외.
   - **Sound**: `Object Sounds`에 AI 라벨(`chair`, `potted plant` …) 또는 직접 놓은 사물 이름(`사물 1`) → 사운드 에셋. 없으면 `Default Object Sound`, 그것도 없으면 내장 비프음. `Surface Sound`는 아무 표면에 가까워질 때 진동 세기를 따라 커지는 소리.
   - **ESP32 Frame**: UWB 좌표계를 스캔에 맞추는 원점·회전·배율.
   - 블루프린트에서 `On Proximity`(거리, 세기, 사물 ID, 이름) 이벤트로 직접 효과를 붙일 수 있습니다.
4. 프로젝트 설정 → Plugins → **Phone Twin**: 저장소·브랜치·확인 주기·에셋 자동 생성·자동 생성 액터 끄기.
5. 방화벽: 처음 Play 때 Windows가 묻는 네트워크 허용을 **개인 네트워크 허용**으로 해 주세요(UDP 7777 수신).
6. **OSC (TouchDesigner)**: Details > OSC — `Send Osc`(기본 켬)로 관객 위치와 사물마다의 거리를 `127.0.0.1:7000`에 보냅니다(PROTOCOL.md §4). 같은 값을 릴레이에 `PTU1`로도 올려 웹 뷰어에서 관객이 움직이는 것이 보입니다.

## 2-P. 언리얼 Windows 패키지 (현장 PC용, 언리얼 설치 불필요)

`powershell -ExecutionPolicy Bypass -File tools\package_unreal.ps1` (언리얼 에디터를 닫고) → `D:\PhoneTwin_Package\Windows\ARKO_PROJECT.exe`.
스크립트가 ① GPU 모양 머티리얼을 에셋으로 저장(`PhoneTwin.SaveMaterial`, 패키지는 머티리얼을 만들 수 없음) ② Shipping 패키징(셰이더 컴파일 동시 작업 8개 — `-ShaderWorkers`, 32코어 전부 쓰면 메모리 부족) ③ `ARKO_PROJECT\PhoneTwinScans`(스캔·콜리전·소리)를 패키지 옆에 복사 ④ `README_PhoneTwin.txt`를 씁니다.
실행하면 **시작 설정 화면**이 먼저 뜹니다: 관객을 움직이는 장치(휴대폰 앱/UWB 태그), 스캔, GitHub 자동 받기, 릴레이(방·키), TouchDesigner 주소·포트, UWB 수신 포트, 진동 장치 IP, 전체 화면. [시작] 전에는 네트워크를 열지 않고, 값은 `%LOCALAPPDATA%\ARKO_PROJECT\Saved\PhoneTwinSetup.json`에 기억됩니다. 실행 중 **F6**으로 다시 열기. 에디터 Play는 예전처럼 바로 시작(Details > Phone Twin|View > `bSetupInEditor`로 에디터에서도 볼 수 있음, 명령줄 `-PhoneTwinSetup`/`-NoPhoneTwinSetup`).
패키지에는 `Config/DefaultGame.ini`의 릴레이 키가 들어가므로 전시 PC에만 두고 공개하지 마세요(설정 화면에서 다른 키를 넣을 수도 있음).

## 2-E. 전시 모드 (Exhibition)

시작 화면 "보여 주는 방식: 전시", 실행 중 **P**, 콘솔 `PhoneTwin.Exhibition 1`, 명령줄 `-PhoneTwinExhibition`.
- **완전한 어둠 + 떠다니는 먼지.** 관객은 나비가 아니라 **빛**이고, 움직이는 곳만 밝아집니다.
- **(2026-12-22부터 기본) 점구름**: 웹 몰입 보기처럼 스캔을 **점구름**으로 보여 줍니다. 모든 점이 **회색 먼지**로 덮여 있다가 손이 지나간 자리만 **스캔의 실제 색**이 드러나고(가장자리에 흰 빛), 떠나면 다시 먼지가 쌓입니다. 먼지는 방 전체를 덮는 3~4 cm 격자로 GPU 머티리얼(`M_PhoneTwinExhPoints`)이 매 프레임 그립니다. 
- **(2026-12-27) 닿은 자리에서 퍼지는 빛**: 손이 사물에 닿으면(12 cm 안) 그 자리에서 빛이 약 12초에 걸쳐 2.6 m까지 천천히 번지고, 먼지도 빛이 간 만큼만 걷힙니다. 머물면 4초마다 약하게 다시. 조절: `ExhTouchDistance`(12)·`ExhTouchReach`(260)·`ExhTouchSeconds`(12)·`ExhTouchLinger`(5)·`ExhTouchGain`(1, 0 = 끔).
- **(2026-12-27) 웹에서도 같은 모습**: 몰입 보기(`immersive.html`)의 기본 보기 "전시". 언리얼이 계산한 점 파일 `web_scans/<id>.exh`를 읽습니다(PROTOCOL.md §7). 콜리전·이름을 고치거나 새로 스캔하면 언리얼 에디터를 닫고 `node tools/bake_exhibition.mjs`로 다시 만듭니다.
- **(2026-12-23) 최대 인터랙션**: 손이 사물 앞에 **약 4~5초** 머물면 그 자리가 "가득 찬" 상태가 됩니다. 드러나는 범위가 사물 전체(반경 1.2 m)로 넓어지고, 색이 진하게 빛나고, 사물과 같은 색의 **작은 네모 조각**이 떠오르고, 사물에만 초점이 맞고 앞뒤는 빛망울로 녹아내리며, 점 일부가 표면에서 흩날리고 손에서 멀수록 깊은 어둠이 됩니다(손이 있는 사물 하나만 빛을 받아 형태가 보이고, 둘레는 어둠과 빛망울). 손을 떼면 3초에 걸쳐 돌아옵니다. 점은 cm 크기로 정하고(먼지 .55, 드러난 곳 .62, 고운 알갱이 .2 cm), 아래 "형태" 항목처럼 사물 표면에 촘촘히 깔아 작은 점으로도 틈이 없습니다. 실행 중 **`[` `]`** 키로 점 크기를 바꿀 수 있습니다. 조절(Details > Phone Twin|Exhibition): `ExhDustPointCm`·`ExhBarePointCm`·`ExhGrainCm`, `ExhDepthShade`(0 = 끔), `ExhFullSeconds`(4.5)·`ExhFullRadius`(120)·`ExhFullGlow`·`ExhFullSaturation`·`ExhFullContrast`·`ExhFullTone`(0 = 스캔 색 그대로), `ExhBits`(조각 수)·`ExhBitsDrift`·`ExhBitsSize`·`ExhBitsGain`, `ExhFocusStop`(.6, 작을수록 많이 흐림, 0 = 끔), `ExhDream`(몽환 정도 0~1, 0 = 고르게 밝은 모습), `ExhShineShare`·`ExhShineGain`(빛나는 점의 비율·밝기), `ExhScatterCm`(흩날리는 거리).
- **(2026-12-23) 형태가 보이게**: 이름으로 정한 형태(아래 항목) 위에 **작은 점을 고르게 깔고**, 면마다 밝기를 다르게(윗면 밝게, 옆면 어둡게), **모서리·테두리·문틈·서랍 줄을 밝은 선**으로 그립니다. 형태는 스캔의 굴곡에 맞춰 붙입니다(단단한 가구 1 cm, 이불처럼 부드러운 것 7 cm까지). 조절: `ExhFormEdges`(선의 밝기, 0 = 끔), `ExhFormShade`(면 음영), `ExhFocusLight`(최대일 때 그 사물만 밝히는 정도).
- **스캔의 빈 곳 채우기**: 사물마다 이름(편집기 이름 → 휴대폰 AI 인식 라벨, 이름이 '새 사물'처럼 비어 있으면 점의 크기·모양으로 추정해 "(예측)")으로 정한 형태를 그 사물의 스캔 점에 맞춘 뒤(아래 항목), 스캔이 보지 못한 자리(뒷면·윗면·그늘·거울 유리)까지 **형태 전체에** 점을 .55~.85 cm 단위로 깔고(큰 사물은 조금 성글게) 그 사물 자기 점의 색으로 칠합니다. 바닥의 구멍(벽·가구로 둘러싸인 빈 곳)도 주변 바닥 색으로 채웁니다. 거울은 유리 뒤에 잘못 찍힌 반사 점을 숨기고 은빛 유리로. 스캔 1311: 점 45만 + 형태에 깐 점 43만, 만드는 데 약 8~10초. 채운 점만 흰색으로 보기: 콘솔 `PhoneTwin.ExhFill 2`(0 = 채우지 않음, 1 = 기본). 예전 단단한 모양으로: `PhoneTwin.ExhPoints 0`. 조절: `ExhPointScale`(점 전체 크기 배율), `ExhPointDust`(먼지 밝기), `ExhPointDustLit`, `ExhPointGain`(드러난 색 세기), `ExhEdgeGlow`.
- 형태(위 채우기와 콜리전에 씀, 예전 단단한 모양에서는 그대로 그림): 사물의 **이름**이 모양의 종류를 정하고 그 사물의 **실제 스캔 점**에 맞춥니다(2026-12-21). 침대·장롱·화장대·책상·의자·소파·냉장고·책·상자 = 방향을 맞춘 상자(침대는 머리판·베개, 장롱은 문 줄·손잡이, 화장대는 서랍, 책상은 상판과 다리), 사진·액자·표창장·달력·거울·문·창·모니터 = 점들의 앞면에 붙은 얇은 판(액자·거울은 테두리, 기울어진 액자는 기울기 유지, 거울은 아치 같은 윤곽과 은빛 유리, 문은 손잡이·문틀, 달력은 위 묶음), 휴지통·휴지·병·컵·통 = 원통(휴지통은 위가 열림, 휴지는 가운데 구멍, 병은 목), 그 밖(옷·숯·화분 …) = 그 사물의 스캔 점으로 만든 표면. 맞출 점이 모자라면 예전처럼 콜리전 칸을 매끄럽게 한 덩어리. 각 메쉬가 **그 모양 그대로의 콜리전**을 가집니다(진동·소리의 닿음 판정은 그대로 콜리전 파일). 이름이 `벽`·`바닥`·`천장`인 모양은 방의 일부라 그리지 않고 콜리전만 둡니다. 끄기: Details `bExhFittedShapes` 또는 콘솔 `PhoneTwin.ExhShapes 0`. 모양만 한눈에 보기: 콘솔 `PhoneTwin.ExhPreview 1`(먼지를 모두 걷고 방을 밝힘).
- 사물은 **먼지에 덮여** 있습니다. 손이 45 cm 안으로 오면 **카메라가 그 사물로 다가가고**, 손 주변(14 cm → 머무를수록 34 cm)의 먼지가 걷히며 스캔의 실제 색이 드러납니다. 손이 떠나면 1.2초 뒤부터 7초에 걸쳐 **먼지가 다시 쌓입니다**.
- 관객 ↔ 사물을 **얇은 선**으로 잇고 그 위에 **거리 숫자**(손 ↔ 사물 표면, cm / m)를 작게 씁니다.
- 왼쪽 위에 **머문 시간(초)**. 체험이 끝나면(휴대폰 '걷기 테스트' 끝, 또는 3초 동안 신호 없음) **지난 체험** 화면: 머문 초, 만진 사물(다가간·닿은 초, 먼지 걷힌 %), 걷힌 자리만 제 색으로 빛나고 걸어온 길이 바닥에 선으로. 다음 관객이 오면 새로 시작, **R**로 다시 보기. 기록은 `<Saved>/PhoneTwinExhibition/visit_<스캔>_<시각>.json`.
- 왼쪽 아래 상자 = **TouchDesigner가 언리얼로 보내는 값**(:7001 — 관객 위치·속도·에너지·가까운 사물·UWB). UI는 검정·흰색만.
- 입력: **UWB 태그 — TouchDesigner 경유(기본) 또는 OSC 직접**, UWB 신호가 없으면 **휴대폰 위치로 대체**(PROTOCOL.md §1-1). 시작 화면에서 고릅니다.
- 조절: Details > Phone Twin|Exhibition (`ExhZoomDistance`, `ExhRevealStart/Radius`, `ExhRefillDelay/Seconds`, `ExhLineRange`, `ExhLightIntensity/Radius`, `ExhAirDust`/`ExhSurfaceDust`, `ExhDustBrightness` …). 키: Q·E 회전, Z·X 거리, U 정보 창, ESC 종료.
- 장비 없이 시험: `py tools\exhibition_sim.py --objects "화장대,침대"` (휴대폰), `--mode uwb` (UWB, 8000), `--mode both --uwb-stop 20` (UWB가 끊기면 휴대폰), TD 없이 경유 경로: `py tools\td_standin.py`.

## 2-0. 콜리전·소리 편집기

`콜리전_편집기.bat`을 더블클릭하면 브라우저에 편집기가 열립니다(Node.js 필요, 이 PC 안에서만 동작). 켤 때 새 스캔을 C:·D: 두 곳에 보관하고, 콜리전이 없는 스캔은 자동으로 만듭니다.

- 사물 선택: 왼쪽 목록이나 화면의 콜리전을 클릭. "손봐 주세요"가 붙은 것은 자동 구분이 불확실합니다.
- 모양: 지우기(2)·칠하기(3)·옮기기(4)·회전(5)·크기(6), 붓 크기, "이 자리에서 다시 찾기", "클릭해서 추가", "상자 추가". 되돌리기 Ctrl+Z, 시점은 오른쪽 버튼 드래그.
- 소리: 콜리전마다 "다가갈 때"(반복)와 "닿을 때"(한 번) 파일 넣기. mp3·wav 등 브라우저가 읽는 형식을 자동으로 WAV로 바꿉니다. 언리얼 에셋 경로(`/Game/…`)도 됩니다.
- 거리: "최대 크기 거리"부터 "들리기 시작 거리"까지 작아집니다. "거리 시험"을 켜고 바닥을 클릭하면 그 자리의 음량을 들어 볼 수 있습니다.
- 저장(Ctrl+S): 언리얼이 Play 중이어도 1초 안에 반영됩니다. 웹 사이트에 반영하려면 `web_scans/`를 GitHub에 올립니다.

언리얼: `B` 키로 모든 콜리전 보기. 전시에서 스캔을 고정하려면 실행 옵션 `-PhoneTwinScan=<id>`.

## 2-1. TouchDesigner (`touchdesigner/Phone_Twin_Project.toe`)

언리얼이 보낸 OSC(:7000)를 받아 **관객 위치·사물별 거리 표**, 위에서 본 **지도**, **움직임 신호**(속도·방향·에너지·사물별 근접도·다가오는 속도)를 만들고, 그 신호를 다시 OSC(:7001)로 보냅니다. TouchDesigner 안에서는 `signals_out` CHOP 채널(`speed`, `obj0_prox` …)로 바로 씁니다.
- `project1`의 **PhoneTwin** 파라미터 페이지: 입력 포트, 출력 주소·포트·속도, 근접 범위(cm), 부드럽게(초), 시뮬레이션.
- 시뮬레이션이 켜져 있으면 언리얼 신호가 1초 이상 없을 때 가짜 관객이 돌아다닙니다(신호가 오면 자동으로 실제 값). **전시 때는 끄세요.**
- 장비 없이 시험: `py tools\osc_test.py both` (언리얼 흉내로 :7000에 보내고 :7001 출력 확인).
- 네트워크를 다시 만들기: `py touchdesigner\make_toe.py --src <기존.toe> --out <새.toe>` (`td_core.py`가 네트워크의 파이썬 코드).
- **UWB 받기 (`uwb_in`, 파라미터 `Uwbin`·`Uwbport` 8000·`Uwbforward`·`Uwbsmooth`)**: 라즈베리파이 게이트웨이의 OSC를 TD가 받아 모니터·표에 보여 주고, 그대로 언리얼(:7001)로 넘깁니다. 언리얼 시작 화면에서 "TouchDesigner 경유"를 고르세요. TD 없이 언리얼이 직접 받으려면 `Uwbin`을 끄고 언리얼에서 "OSC 직접".

좌표: 스캔에 바닥 A·B가 있으면 A가 언리얼 원점(0,0,0), A→B가 +X, 위가 +Z입니다(단위 cm). 그래서 ESP32 UWB 앵커 0을 바닥 A에, 앵커 1을 B 방향에 두면 보정 없이 같은 공간이 됩니다.

## 3. ESP32 (팀원용) — `esp32/PhoneTwinUWB/PhoneTwinUWB.ino`

- 언리얼에서 받은 **PTH1**(UDP 4210)로 진동 모터 PWM 세기를 바꿉니다. 300 ms 동안 신호가 없으면 정지.
- 30 Hz로 **PTE1**(UWB 위치 m + IMU yaw/pitch/roll °)을 언리얼 PC `UNREAL_IP:7777`로 보냅니다.
- `readUwbPosition()`·`readImu()` 두 함수만 실제 센서 코드로 채우면 됩니다(DW3000/DWM1000, BNO055/MPU6050 등). 앵커까지 거리만 나오는 경우를 위한 최소제곱 삼변측량 함수가 들어 있습니다.
- `DEMO_MOTION 1`이면 센서 없이 원을 그리며 걷는 위치를 보내므로, 언리얼 쪽을 먼저 시험할 수 있습니다.
- 소리: 거리 값(`distanceMm`)과 세기(`intensity`)가 PTH1에 들어 있으니, ESP32 쪽 소리 모듈(DFPlayer 등)도 같은 값으로 제어할 수 있습니다. 언리얼 쪽 소리는 위 2-3의 `Object Sounds`.

## 3-1. 인터넷 릴레이 (DigitalOcean) — 같은 Wi-Fi에 있을 수 없을 때

GitHub는 실시간 신호를 못 나르므로, 실시간 신호는 DigitalOcean App Platform 위의 WebSocket 릴레이(`relay/`)로 보냅니다. App Platform은 UDP를 받지 않아 WebSocket(wss)을 씁니다.

| 경로 | 장치 → 언리얼 → 진동까지 | 언제 |
|---|---|---|
| 같은 Wi-Fi UDP (§1) | 약 10~20 ms | **전시 현장 기본** |
| DigitalOcean 릴레이 | 실측 260~295 ms (2026-10-11, 서울 PC ↔ phonetwin-relay-95wfh, 릴레이 왕복 약 141 ms). 싱가포르 리전이면 더 짧아질 것으로 예상 | 장치와 PC가 다른 네트워크 · 원격 시연 · 웹 실시간 보기 |

언리얼은 두 경로를 동시에 받으므로 둘 다 켜 두어도 됩니다.

**배포 (한 번만)**
1. [![Deploy to DO](https://www.deploytodo.com/do-btn-blue.svg)](https://cloud.digitalocean.com/apps/new?repo=https://github.com/jy3266/PhoneTwin/tree/main) — `.do/deploy.template.yaml`을 읽어 `relay/`를 싱가포르 리전에 올립니다(약 $5/월).
2. 환경 변수 `RELAY_KEY`를 아무도 모르는 긴 문자열로 바꿉니다. phone·ESP32·언리얼이 같은 값을 씁니다.
3. 배포가 끝나면 앱 주소(`https://phonetwin-relay-xxxxx.ondigitalocean.app`)를 확인합니다. `/health`를 열면 `{"ok":true…}`가 보입니다.
4. 저장소에 스캔이 올라올 때마다 릴레이가 재시작되지 않도록 자동 배포는 꺼 두었습니다. `relay/`를 고쳤을 때만 DigitalOcean 화면에서 **Deploy**를 누릅니다.

**연결**
- 언리얼: 프로젝트 설정 → Plugins → Phone Twin → **Relay**: URL `wss://…ondigitalocean.app`, Room `arko`, Key. HUD에 `릴레이: 연결됨 · phone=1 … · 왕복 xx ms`가 보입니다.
- 휴대폰: 설정 9번에서 "인터넷 릴레이"를 고르고 같은 URL·방·키를 넣습니다.
- ESP32: `USE_RELAY 1`, `RELAY_HOST`·`RELAY_KEY`를 채웁니다(Arduino 라이브러리 "WebSockets by Markus Sattler" 필요).
- 웹 뷰어: "실시간 위치" 패널에 URL·방을 넣으면 휴대폰·ESP32 위치와 진동 세기가 3D 위에 실시간으로 보입니다(읽기 전용, 키 불필요).
- 몰입 보기(`immersive.html`) 체험자 흔적: 들어오면 아이디 + 숫자 4개 비밀번호로 로그인 → "체험 시작/끝내기". 처음 화면의 "흔적 보기"로 로그인 없이 흔적만 볼 수도 있습니다(기록 안 됨). 체험 중에는 나비 뒤 3초짜리 빛 꼬리만 보이며 공간을 탐험하고, 체험을 끝내면 모든 흔적이 나비가 날아간 높이 그대로 빛의 선으로 보입니다. 체험은 아이디 하나에 한 번이며, 다시 하려면 새 아이디를 만듭니다. 기록 삭제는 `POST /trails/admin`(릴레이 키 필요, PROTOCOL.md §3-1). 현장(실제 시스템이 연결돼 있을 때) 걷기는 흰 빛, 웹에서 직접 걷기는 회색 점선 흔적으로 남고(설정 "색"을 컬러로 하면 예전처럼 푸른 빛·보라 빛), 아이디는 내 흔적에만 보입니다. 웹 세 페이지(스캔 뷰어·몰입 보기·편집기)는 2026-12-21부터 검정·흰색만 씁니다(스캔의 실제 점 색만 그대로). 몰입 보기의 "색: 컬러"(또는 주소 `?color=1`)는 예전 모습(푸른 먼지·금빛 파동·푸른/보라 흔적)이며 선택은 브라우저에 기억됩니다. 기록은 릴레이 서버에 저장되며(`/trails`, PROTOCOL.md §3-1), 다시 배포해도 남도록 비공개 GitHub 저장소로 백업합니다: GitHub에서 비공개 저장소(예: `phonetwin-trails`)와 그 저장소만 Contents 읽기/쓰기가 되는 fine-grained 토큰을 만들고, DigitalOcean 앱 Settings → relay → Environment Variables에 `TRAILS_GITHUB_REPO=<owner>/phonetwin-trails`, `TRAILS_GITHUB_TOKEN=<토큰>`(Encrypt)을 넣은 뒤 Deploy. `/trails/status`에서 `backup.configured: true`를 확인합니다. 릴레이가 이 기능을 아직 모르면 웹은 "기록 없이 둘러보기"로 동작합니다.
- UDP만 되는 장치는 PC에서 `node relay/bridge.js --url wss://… --key … --role esp32 --listen 7787`로 다리를 놓을 수 있습니다.

언리얼 설정 주의: 언리얼은 기본적으로 WebSocket을 초당 30번만 처리해, 초당 30번 오는 위치가 밀려 지연이 몇 초까지 늘어납니다. ARKO_PROJECT의 `Config/DefaultEngine.ini`에 `[WebSockets.LibWebSockets] ThreadTargetFrameTimeInSeconds=0.002`를 넣어 두었습니다(`unreal/ARKO_PROJECT/Config/PhoneTwin_ini_snippets.ini`). 이 설정 전후로 로컬 측정에서 지연이 1.5초까지 계속 늘던 것이 30 ms 안팎으로 고정되었습니다.

## 4. 장비 없이 시험

```bat
:: 언리얼에서 Play 한 상태로
py tools\pose_sim.py --target 127.0.0.1 --mode phone --meta scans\sample_test_room.json
py tools\pose_sim.py --target 127.0.0.1 --mode esp32 --meta scans\sample_test_room.json   :: 언리얼에서 [2] ESP32 선택
py tools\sync_scans.py --dry-run          :: GitHub → ARKO_PROJECT/PhoneTwinScans 수동 동기화
```
`scans/sample_test_room.*`은 PC에서 만든 시험용 가상 방(4.5 × 3.6 m, 빨간 구 = 사물 1, 의자 = AI 사물)입니다.

## 폴더

| 경로 | 내용 |
|---|---|
| `android/` | v4 앱 소스 (`gradlew.bat testDebugUnitTest assembleDebug`) |
| `index.html`, `web/` | 웹 뷰어(three.js). GitHub Pages가 main 브랜치 루트를 그대로 배포 |
| `scans/` | 업로드된 스캔(앱이 자동으로 추가) |
| `unreal/ARKO_PROJECT/` | 언리얼 플러그인 `PhoneTwinLink` + 프로젝트 C++ 모듈 사본 |
| `esp32/PhoneTwinUWB/` | ESP32 UWB+IMU 송신 · 진동 수신 스케치 (`PhoneTwinHaptic/`는 v3 그대로) |
| `relay/`, `.do/` | DigitalOcean WebSocket 릴레이(`server.js`, 시험 `test.js`, UDP 다리 `bridge.js`)와 배포 설정 |
| `touchdesigner/` | `Phone_Twin_Project.toe`(OSC 입·출력 네트워크), `td_core.py`(네트워크 코드), `build_phonetwin_td.py`·`make_toe.py`(다시 만들기) |
| `tools/` | `pose_sim.py`(장치 흉내), `osc_test.py`(OSC 시험), `sync_scans.py`(수동 동기화), `make_sample_scan.py` |
| `windows/` | v1 Windows 모니터(선택) |

## 검증 범위 (2026-10-11)

확인함
- Android: 빌드 성공, 단위 테스트 19개 통과(가중 평균·관측 횟수 필터·PLY 재로드 좌표 일치·PTP1/PTH1 형식 등).
- 언리얼: UE 5.5에서 플러그인 컴파일, 자동화 테스트 4종 통과(PLY 읽기, 좌표 변환, 거리 격자, 패킷). 헤드리스 게임에서 시험 방을 띄우고 `pose_sim.py`로 실제 UDP 왕복 확인 — 휴대폰 모드와 ESP32 모드 모두 빨간 구에 다가가면 세기 0 → 59 → 133 → 204 → 255(접촉), 두 좌표계가 같은 결과.
- 웹: 로컬 서버 + 헤드리스 Chrome에서 시험 방·이름표·A/B 표시, 빈 상태 메시지 확인.

아직 못 함 (실기기 필요)
- 휴대폰 실행 전부: 전체화면 전환, 화각 선택 결과, 정밀도 개선 효과, 실제 GitHub 업로드, 휴대폰↔언리얼 UDP.
- ESP32 실제 컴파일·하드웨어(UWB/IMU 드라이버는 팀원이 채울 자리).
- 언리얼 에디터 화면(HUD 한글 표시·버튼)은 헤드리스로만 돌려 보았습니다.

## 한계

- ARCore는 대부분의 휴대폰에서 **메인 카메라 1개만** 씁니다. 초광각 렌즈를 강제로 쓸 수는 없고, 앱은 ARCore가 허용하는 것 중 가장 넓은 것을 고릅니다(0번 항목에 "선택 가능한 렌즈 1개"라고 나오면 그 기종의 한계입니다).
- 휴대폰 깊이 추정은 LiDAR보다 거칩니다(수 cm). 가중 평균으로 잡음은 줄지만 유리·검은 면의 구멍은 남습니다.
- 공개 저장소이므로 업로드한 스캔은 누구나 볼 수 있습니다. 비공개가 필요하면 저장소를 Private로 바꾸고(웹 뷰어는 유료 플랜 필요) 언리얼 PC에 `GITHUB_TOKEN` 환경 변수를 설정하세요.
- 시각장애 보조처럼 안전이 걸린 용도로 쓰면 안 됩니다. 스캔 뒤에 옮긴 물건·사람은 모릅니다.
