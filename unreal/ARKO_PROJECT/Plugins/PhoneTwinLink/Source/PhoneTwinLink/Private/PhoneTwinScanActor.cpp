#include "PhoneTwinScanActor.h"
#include "PhoneTwinCloud.h"
#include "PhoneTwinSync.h"
#include "PhoneTwinCalmSound.h"
#include "PhoneTwinSetup.h"
#include "GameFramework/GameUserSettings.h"
#include "Engine/Engine.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"

/** Sees every key before any widget: ESC quits even while a text box of the start screen has the focus. */
class FPhoneTwinEscProcessor : public IInputProcessor
{
public:
	explicit FPhoneTwinEscProcessor(TWeakObjectPtr<APhoneTwinScanActor> InOwner) : Owner(InOwner) {}
	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& E) override
	{
		if (E.GetKey() != EKeys::Escape || !Owner.IsValid()) return false;
		TWeakObjectPtr<APhoneTwinScanActor> O = Owner;
		AsyncTask(ENamedThreads::GameThread, [O]() { if (O.IsValid()) O->QuitNow(); });   // not from inside Slate's key routing
		return true;
	}
	virtual const TCHAR* GetDebugName() const override { return TEXT("PhoneTwinEsc"); }
private:
	TWeakObjectPtr<APhoneTwinScanActor> Owner;
};
#include "Kismet/GameplayStatics.h"
#include "LidarPointCloud.h"
#include "LidarPointCloudComponent.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundBase.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include "Common/UdpSocketBuilder.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "DrawDebugHelpers.h"
#include "EngineUtils.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Async/Async.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "WebSocketsModule.h"
#include "IWebSocket.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"

DEFINE_LOG_CATEGORY_STATIC(LogPhoneTwin, Log, All);

struct FPhoneTwinLoaded
{
	TArray<FLidarPointCloudPoint> Points;
	PhoneTwin::FScanMeta Meta;
	PhoneTwin::FScanFrame Frame;
	PhoneTwin::FPointGrid Grid;
	double FloorZ = 0;
	FBox Bounds = FBox(ForceInit);
	FString Error;
};

/** Box holding the middle 96% of the points on every axis, so a few stray points do not push the overview camera away. */
static FBox RobustBounds(const TArray<FVector>& P)
{
	if (P.Num() == 0) return FBox(ForceInit);
	const int32 Step = FMath::Max(1, P.Num() / 200000);
	TArray<double> Axis[3];
	for (int32 i = 0; i < P.Num(); i += Step) for (int32 k = 0; k < 3; k++) Axis[k].Add(P[i][k]);
	FVector Lo, Hi;
	for (int32 k = 0; k < 3; k++)
	{
		Axis[k].Sort();
		Lo[k] = Axis[k][FMath::FloorToInt(Axis[k].Num() * .02)];
		Hi[k] = Axis[k][FMath::Min(Axis[k].Num() - 1, FMath::FloorToInt(Axis[k].Num() * .98))];
	}
	return FBox(Lo, Hi);
}

// Console: "PhoneTwin.Source phone|esp32", "PhoneTwin.Follow", "PhoneTwin.NextScan" (also usable from -ExecCmds)
static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinSourceCmd(TEXT("PhoneTwin.Source"), TEXT("PhoneTwin.Source phone|esp32 — which device moves the hand"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World) return;
		for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It)
			if (Args.Num() == 0) It->ToggleSource();
			else It->SetSource(Args[0].StartsWith(TEXT("e"), ESearchCase::IgnoreCase) ? EPhoneTwinSource::Esp32 : EPhoneTwinSource::Phone);
	}));
static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinFollowCmd(TEXT("PhoneTwin.Follow"), TEXT("Toggle looking through the tracked device"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
	{
		if (World) for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It) It->SetFollowTracker(!It->bFollowTracker);
	}));
static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinNextCmd(TEXT("PhoneTwin.NextScan"), TEXT("Show the next scan in <Project>/PhoneTwinScans"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
	{
		if (World) for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It) It->LoadNextScan();
	}));

static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinLightCmd(TEXT("PhoneTwin.Light"), TEXT("PhoneTwin.Light 0|1 — points brighten near the audience (no argument = toggle)"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (World) for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It) It->SetLightUp(Args.Num() ? FCString::Atoi(*Args[0]) != 0 : !It->bLightUp);
	}));

static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinLookCmd(TEXT("PhoneTwin.Look"), TEXT("PhoneTwin.Look 0|1|2|3 — 0 old glow, 1 memory, 2 wave (touch waves), 3 starlight (no argument = next)"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (World) for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It)
			It->SetLook((EPhoneTwinLook)(Args.Num() ? FMath::Clamp(FCString::Atoi(*Args[0]), 0, 3) : ((uint8)It->Look + 1) % 4));
	}));

static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinUwbMarkCmd(TEXT("PhoneTwin.UwbMark"), TEXT("PhoneTwin.UwbMark A|B|clear — the UWB tag stands on scan floor mark A / B now (Apeficiation gateway frame -> scan)"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World || Args.Num() == 0) return;
		const int32 W = Args[0].StartsWith(TEXT("a"), ESearchCase::IgnoreCase) ? 0 : Args[0].StartsWith(TEXT("b"), ESearchCase::IgnoreCase) ? 1 : -1;
		for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It) It->MarkUwb(W);
	}));

// ================================================================================================ HUD (Slate, no assets needed)
class SPhoneTwinHud : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPhoneTwinHud) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APhoneTwinScanActor>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Owner = Args._Owner;
		const FSlateFontInfo Title = FCoreStyle::GetDefaultFontStyle("Bold", 15), Body = FCoreStyle::GetDefaultFontStyle("Regular", 11), Small = FCoreStyle::GetDefaultFontStyle("Regular", 9);
		auto Button = [this, Body](const FText& Label, TFunction<void(APhoneTwinScanActor*)> Click, TFunction<FLinearColor(APhoneTwinScanActor*)> Color = nullptr)
		{
			return SNew(SButton)
				.HAlign(HAlign_Center)
				.ButtonColorAndOpacity_Lambda([this, Color]() { APhoneTwinScanActor* A = Owner.Get(); return A && Color ? FSlateColor(Color(A)) : FSlateColor(FLinearColor(.14f, .14f, .14f)); })
				.OnClicked_Lambda([this, Click]() { if (APhoneTwinScanActor* A = Owner.Get()) Click(A); return FReply::Handled(); })
				[ SNew(STextBlock).Text(Label).Font(Body).ColorAndOpacity(FLinearColor::White) ];
		};
		auto SourceColor = [](EPhoneTwinSource S) { return [S](APhoneTwinScanActor* A) {
			return A->Source != S ? FLinearColor(.08f, .08f, .08f) : A->IsSourceAlive(S) ? FLinearColor(.5f, .5f, .5f) : FLinearColor(.28f, .28f, .28f); }; };   // black and white only: brighter = selected and live

		ChildSlot.HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(14)
		[
			SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0, 0, 0, .82f)).Padding(12)
			[
				SNew(SBox).WidthOverride(440)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[ SNew(STextBlock).Text(FText::FromString(TEXT("PHONE TWIN v4  ·  ARKO"))).Font(Title).ColorAndOpacity(FLinearColor::White) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 4, 0)
						[ Button(FText::FromString(TEXT("[1] 휴대폰 (ARCore)")), [](APhoneTwinScanActor* A) { A->SetSource(EPhoneTwinSource::Phone); }, SourceColor(EPhoneTwinSource::Phone)) ]
						+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0, 0, 0)
						[ Button(FText::FromString(TEXT("[2] UWB 태그 (Pi·OSC)")), [](APhoneTwinScanActor* A) { A->SetSource(EPhoneTwinSource::Esp32); }, SourceColor(EPhoneTwinSource::Esp32)) ]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
					[ SNew(STextBlock).Font(Body).ColorAndOpacity(FLinearColor::White).AutoWrapText(true)
						.Text_Lambda([this]() { APhoneTwinScanActor* A = Owner.Get(); return FText::FromString(A ? A->HudText() : FString()); }) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
					[ SNew(SBox).HeightOverride(14)
						[ SNew(SProgressBar)
							.Percent_Lambda([this]() { APhoneTwinScanActor* A = Owner.Get(); return TOptional<float>(A ? A->Intensity : 0.f); })
							.FillColorAndOpacity_Lambda([this]() { APhoneTwinScanActor* A = Owner.Get(); return FSlateColor(A && A->bContact ? FLinearColor::White : FLinearColor(.62f, .62f, .62f)); }) ] ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 2)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 3, 0) [ Button(FText::FromString(TEXT("[G] GitHub 동기화")), [](APhoneTwinScanActor* A) { A->SyncNow(); }) ]
						+ SHorizontalBox::Slot().FillWidth(1).Padding(3, 0, 3, 0) [ Button(FText::FromString(TEXT("[N] 다음 스캔")), [](APhoneTwinScanActor* A) { A->LoadNextScan(); }) ]
						+ SHorizontalBox::Slot().FillWidth(1).Padding(3, 0, 0, 0) [ Button(FText::FromString(TEXT("[V] 보기 전환")), [](APhoneTwinScanActor* A) { A->CycleView(); },
							[](APhoneTwinScanActor* A) { return A->GetView() != EPhoneTwinView::Player ? FLinearColor(.5f, .5f, .5f) : FLinearColor(.14f, .14f, .14f); }) ]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
					[ SNew(STextBlock).Font(Small).ColorAndOpacity(FLinearColor(.62f, .62f, .62f)).AutoWrapText(true)
						.Text(FText::FromString(TEXT("1·2 입력 전환 · V 보기(전체/장치/캐릭터) · Q·E 회전 · 휠·Z·X 거리 · [ ] 점 크기 · K 빛 켬/끔 · B 콜리전 보기 · C 장치 시점 · H 점구름만/레벨 보기 · N 다음 스캔 · G 동기화 · M 마우스 · P 전시 모드 (R 지난 체험 · U 이 정보) · F6 시작 설정 · 7·8 UWB 태그를 바닥 A·B에 두고 좌표 맞춤 (9 지움)"))) ]
				]
			]
		];
	}
private:
	TWeakObjectPtr<APhoneTwinScanActor> Owner;
};

// ================================================================================================ actor
APhoneTwinScanActor::APhoneTwinScanActor()
{
	PrimaryActorTick.bCanEverTick = true;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root")); RootComponent = Root;
	Cloud = CreateDefaultSubobject<ULidarPointCloudComponent>(TEXT("PointCloud")); Cloud->SetupAttachment(Root);
	Cloud->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Tracker = CreateDefaultSubobject<USceneComponent>(TEXT("Tracker")); Tracker->SetupAttachment(Root);
	TrackerCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("TrackerCamera")); TrackerCamera->SetupAttachment(Tracker);
	TrackerCamera->SetFieldOfView(75.f);
	OverviewCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("OverviewCamera")); OverviewCamera->SetupAttachment(Root);
	OverviewCamera->SetFieldOfView(60.f);
	OverviewCamera->SetAutoActivate(false);
	ExhRoot = CreateDefaultSubobject<USceneComponent>(TEXT("Exhibition")); ExhRoot->SetupAttachment(Root);
}

void APhoneTwinScanActor::BeginPlay()
{
	Super::BeginPlay();
	{ const UPhoneTwinSettings* S = GetDefault<UPhoneTwinSettings>(); BuiltInRelayKey = S->RelayKey; BuiltInRelayRoom = S->RelayRoom; }
	SurfaceSnd = MakeObjSound(TEXT("surface"), TEXT("스캔 표면"), FVector::ZeroVector, SurfaceSound);
	// two clouds for the light animation: a worker fills the hidden one while the other is drawn (rooted until EndPlay's worker is done)
	LightBuffers.Reset();
	for (int32 i = 0; i < 2; i++) { ULidarPointCloud* B = NewObject<ULidarPointCloud>(GetTransientPackage()); B->AddToRoot(); LightBuffers.Add(B); }
	// the look as a GPU material on the scan as loaded: nothing is rebuilt while playing
	if (bShaderLook)
		if (UMaterialInterface* Mat = PhoneTwin::GetImmersiveMaterial())
		{
			LookMID = UMaterialInstanceDynamic::Create(Mat, this);
			const int32 N = PhoneTwin::FTrailMemory::Size;
			TrailTex = UTexture2D::CreateTransient(N, N, PF_B8G8R8A8);
			TrailTex->SRGB = false; TrailTex->Filter = TF_Bilinear; TrailTex->AddressX = TA_Clamp; TrailTex->AddressY = TA_Clamp;
			TrailTex->UpdateResource();
			LookMID->SetTextureParameterValue(TEXT("PT_Trail"), TrailTex);
			Cloud->SetMaterial(0, LookMID);
		}
	UE_LOG(LogPhoneTwin, Log, TEXT("light look: %s"), UsingShaderLook() ? TEXT("GPU material (every frame)") : TEXT("CPU rebuild"));

	if (FSlateApplication::IsInitialized())
	{
		EscProcessor = MakeShared<FPhoneTwinEscProcessor>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(EscProcessor);
	}
	if (bShowHud)
		if (UGameViewportClient* VP = GetWorld()->GetGameViewport())
		{
			Hud = SNew(SPhoneTwinHud).Owner(this);
			VP->AddViewportWidgetContent(Hud.ToSharedRef(), 50);
		}
	SyncHandle = FPhoneTwinSync::Get().OnSynced.AddUObject(this, &APhoneTwinScanActor::OnSynced);
	bScanFromCmdLine = FParse::Value(FCommandLine::Get(), TEXT("-PhoneTwinScan="), ScanId);   // keep one scan on show, whatever is newest
	bTrace = FParse::Param(FCommandLine::Get(), TEXT("PhoneTwinTrace"));   // once a second: distance and loudness in the log
	EditorScanStamp = IFileManager::Get().GetTimeStamp(*(UPhoneTwinSettings::ScanDir() / TEXT("collisions/last_saved.txt")));
	if (ScanId.IsEmpty() && bFollowEditorScan) ScanId = EditorScan();   // what was edited last, else the newest
	LoadScan(ScanId);
	if (bHideLevelGeometry) SetHideLevelGeometry(true);
	SetView(bFollowTracker ? EPhoneTwinView::Tracker : StartView);
	ApplyLook();
	{
		FString Route;   // -PhoneTwinRoute=direct|td
		if (FParse::Value(FCommandLine::Get(), TEXT("-PhoneTwinRoute="), Route)) UwbRoute = Route.StartsWith(TEXT("d"), ESearchCase::IgnoreCase) ? EPhoneTwinUwbRoute::Direct : EPhoneTwinUwbRoute::TouchDesigner;
		if (FParse::Param(FCommandLine::Get(), TEXT("PhoneTwinExhibition"))) bExhibitionMode = true;
		if (FParse::Param(FCommandLine::Get(), TEXT("PhoneTwinExhPreview"))) bExhPreview = true;   // tests: every shape uncovered
		FParse::Value(FCommandLine::Get(), TEXT("-PhoneTwinExhFill="), ExhFillMode);              // tests: 0 no made points, 2 made points lit white
		ExhFillMode = FMath::Clamp(ExhFillMode, 0, 2);
		if (FParse::Value(FCommandLine::Get(), TEXT("-PhoneTwinExhPointScale="), ExhPointScale)) ExhPointScale = FMath::Clamp(ExhPointScale, .1f, 3.f);   // compare point sizes
		{ int32 Pts = 1; if (FParse::Value(FCommandLine::Get(), TEXT("-PhoneTwinExhPoints="), Pts)) bExhPointCloud = Pts != 0; }   // 0 = the solid shapes
		if (FParse::Param(FCommandLine::Get(), TEXT("NoPhoneTwinRelay"))) bUseRelay = false;
		FString Src;   // -PhoneTwinSource=phone|uwb
		if (FParse::Value(FCommandLine::Get(), TEXT("-PhoneTwinSource="), Src)) Source = Src.StartsWith(TEXT("p"), ESearchCase::IgnoreCase) ? EPhoneTwinSource::Phone : EPhoneTwinSource::Esp32;   // tests: nothing reaches the real relay (visitor trails)
		if (bExhibitionMode) { bExhibitionMode = false; SetExhibition(true); }
	}

	// the packaged game asks first (start screen); the editor starts right away with the Details values
#if WITH_EDITOR
	bool bAsk = bSetupInEditor;
#else
	bool bAsk = true;
#endif
	if (FParse::Param(FCommandLine::Get(), TEXT("PhoneTwinSetup"))) bAsk = true;
	if (FParse::Param(FCommandLine::Get(), TEXT("NoPhoneTwinSetup"))) bAsk = false;
	FPhoneTwinSetupValues Saved; const bool bHaveSaved = Saved.Load();
	if (!bAsk) StartRuntime();
	else if (bHaveSaved && !Saved.bAskAtStart) ApplySetup(Saved);
	else ShowSetup(true);
}

// ------------------------------------------------------------------------------------------------ start screen (packaged game)
void APhoneTwinScanActor::StartRuntime()
{
	if (bRuntimeStarted) return;
	bRuntimeStarted = true;
	OpenSocket();
	LoadUwbMarks();
	ConnectRelay();
	if (bAutoSync) SyncNow();
	UE_LOG(LogPhoneTwin, Log, TEXT("running: input %s, relay %s, OSC %s:%d (%s), UWB OSC %d"), Source == EPhoneTwinSource::Phone ? TEXT("phone") : TEXT("UWB/ESP32"),
		bUseRelay ? *GetDefault<UPhoneTwinSettings>()->RelayRoom : TEXT("off"), *OscAddress, OscPort, bSendOsc ? TEXT("on") : TEXT("off"), bUwbOscInput ? UwbOscPort : 0);
}

void APhoneTwinScanActor::StopRuntime()
{
	if (!bRuntimeStarted) return;
	bRuntimeStarted = false;
	// make sure no motor keeps running
	if (Socket || OutSocket) { bTracking = false; Intensity = 0; bContact = false; SendHaptics(); }
	if (Relay.IsValid()) { Relay->OnClosed().Clear(); Relay->OnMessage().Clear(); Relay->OnConnected().Clear(); Relay->OnConnectionError().Clear(); Relay->Close(); Relay.Reset(); }
	if (Socket) { Socket->Close(); ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket); Socket = nullptr; }
	if (OutSocket) { OutSocket->Close(); ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(OutSocket); OutSocket = nullptr; }
	if (UwbSocket) { UwbSocket->Close(); ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(UwbSocket); UwbSocket = nullptr; }
	if (TdSocket) { TdSocket->Close(); ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(TdSocket); TdSocket = nullptr; }
}

void APhoneTwinScanActor::QuitNow()
{
	if (bQuitting) return;
	bQuitting = true;
	UE_LOG(LogPhoneTwin, Log, TEXT("ESC: quitting (vibration off first)"));
	StopRuntime();   // every motor gets 0 before the sockets close
	UKismetSystemLibrary::QuitGame(this, GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr, EQuitPreference::Quit, false);
}

void APhoneTwinScanActor::ShowSetup(bool bAtStart)
{
	UGameViewportClient* VP = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	if (SetupWidget.IsValid() || !VP) { if (!VP) StartRuntime(); return; }
	FPhoneTwinSetupValues V;
	if (!V.Load())
	{
		V.Source = Source == EPhoneTwinSource::Phone ? 0 : 1; V.bAutoSync = bAutoSync; V.bRelay = bUseRelay; V.RelayRoom = BuiltInRelayRoom;
		V.bOsc = bSendOsc; V.OscHost = OscAddress; V.OscPort = OscPort; V.UwbPort = bUwbOscInput ? UwbOscPort : 0; V.EspAddress = EspAddress;
		V.Mode = bExhibitionMode ? 1 : 0; V.UwbRoute = UwbRoute == EPhoneTwinUwbRoute::TouchDesigner ? 1 : 0; V.TdPort = TdInPort; V.bPhoneFallback = bUwbPhoneFallback;
	}
	TArray<FString> Ids; for (const FPhoneTwinLocalScan& L : FPhoneTwinSync::LocalScans()) Ids.Add(L.Id);
	TWeakObjectPtr<APhoneTwinScanActor> Weak(this);
	SetupWidget = MakePhoneTwinSetupWidget(V, Ids, !BuiltInRelayKey.IsEmpty(),
		[Weak](const FPhoneTwinSetupValues& NV) { if (!Weak.IsValid()) return; NV.Save(); Weak->CloseSetup(); Weak->ApplySetup(NV); },
		bAtStart ? TFunction<void()>() : TFunction<void()>([Weak]() { if (Weak.IsValid()) Weak->CloseSetup(); }),
		[Weak]() { if (Weak.IsValid()) Weak->QuitNow(); });
	VP->AddViewportWidgetContent(SetupWidget.ToSharedRef(), 100);
	if (Hud.IsValid()) Hud->SetVisibility(EVisibility::Collapsed);
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->SetShowMouseCursor(true);
		FInputModeUIOnly M; M.SetWidgetToFocus(SetupWidget); PC->SetInputMode(M);
	}
}

void APhoneTwinScanActor::CloseSetup()
{
	if (!SetupWidget.IsValid()) return;
	if (UGameViewportClient* VP = GetWorld() ? GetWorld()->GetGameViewport() : nullptr) VP->RemoveViewportWidgetContent(SetupWidget.ToSharedRef());
	SetupWidget.Reset();
	if (Hud.IsValid()) Hud->SetVisibility(bExhibitionMode && !bExhHud ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible);
	ShowMouse(bMouse);
}

void APhoneTwinScanActor::ApplySetup(const FPhoneTwinSetupValues& V)
{
	StopRuntime();   // ports and the relay may change: everything opens again with the new values
	SetSource(V.Source == 0 ? EPhoneTwinSource::Phone : EPhoneTwinSource::Esp32);
	bAutoSync = V.bAutoSync;
	bUseRelay = V.bRelay;
	UPhoneTwinSettings* S = GetMutableDefault<UPhoneTwinSettings>();
	S->RelayRoom = V.RelayRoom.IsEmpty() ? BuiltInRelayRoom : V.RelayRoom;
	S->RelayKey = V.RelayKey.IsEmpty() ? BuiltInRelayKey : V.RelayKey;
	bSendOsc = V.bOsc; OscAddress = V.OscHost; OscPort = V.OscPort;
	bUwbOscInput = V.UwbPort > 0; if (V.UwbPort > 0) UwbOscPort = V.UwbPort;
	EspAddress = V.EspAddress;
	UwbRoute = V.UwbRoute == 1 ? EPhoneTwinUwbRoute::TouchDesigner : EPhoneTwinUwbRoute::Direct;
	bListenTouchDesigner = V.TdPort > 0; if (V.TdPort > 0) TdInPort = V.TdPort;
	bUwbPhoneFallback = V.bPhoneFallback;
	SetExhibition(V.Mode == 1);
	// a scan picked on the screen stays on show; automatic = what the editor saved last, else the newest
	bScanFromCmdLine = !V.Scan.IsEmpty();
	const FString Want = V.Scan.IsEmpty() ? (bFollowEditorScan ? EditorScan() : FString()) : V.Scan;
	if (Want != LoadedScanId) LoadScan(Want);
#if !WITH_EDITOR
	if (UGameUserSettings* GS = GEngine ? GEngine->GetGameUserSettings() : nullptr)
	{
		GS->SetFullscreenMode(V.bFullscreen ? EWindowMode::WindowedFullscreen : EWindowMode::Windowed);
		if (V.bFullscreen) GS->SetScreenResolution(GS->GetDesktopResolution()); else GS->SetScreenResolution(FIntPoint(1600, 900));
		GS->ApplySettings(false);
	}
#endif
	StartRuntime();
}

void APhoneTwinScanActor::EndPlay(const EEndPlayReason::Type Reason)
{
	if (EscProcessor.IsValid() && FSlateApplication::IsInitialized()) FSlateApplication::Get().UnregisterInputPreProcessor(EscProcessor);
	EscProcessor.Reset();
	StopRuntime();
	FPhoneTwinSync::Get().OnSynced.Remove(SyncHandle);
	if (SetupWidget.IsValid()) if (UGameViewportClient* VP = GetWorld()->GetGameViewport()) VP->RemoveViewportWidgetContent(SetupWidget.ToSharedRef());
	SetupWidget.Reset();
	if (Hud.IsValid()) if (UGameViewportClient* VP = GetWorld()->GetGameViewport()) VP->RemoveViewportWidgetContent(Hud.ToSharedRef());
	Hud.Reset();
	SetHideLevelGeometry(false);
	// a light frame may still be written on a worker: wait for it, then let the buffers go after its queued game-thread work
	for (int32 i = 0; *LightWorking && i < 3000; i++) FPlatformProcess::Sleep(.001f);
	TArray<ULidarPointCloud*> Bufs; for (ULidarPointCloud* B : LightBuffers) if (B) Bufs.Add(B);
	LightBuffers.Reset(); LightBase.Reset();
	AsyncTask(ENamedThreads::GameThread, [Bufs]() { if (!UObjectInitialized() || IsEngineExitRequested()) return; for (ULidarPointCloud* B : Bufs) B->RemoveFromRoot(); });   // quitting: the objects are already gone
	Super::EndPlay(Reason);
}

// ------------------------------------------------------------------------------------------------ UDP
void APhoneTwinScanActor::OpenSocket()
{
	Socket = FUdpSocketBuilder(TEXT("PhoneTwinUdp")).AsNonBlocking().AsReusable()
		.BoundToAddress(FIPv4Address::Any).BoundToPort(ListenPort).WithReceiveBufferSize(1 << 16).WithSendBufferSize(1 << 16).WithBroadcast().Build();
	if (!Socket) { UE_LOG(LogPhoneTwin, Error, TEXT("UDP %d를 열 수 없습니다 (다른 프로그램이 사용 중?)"), ListenPort); }
	else { UE_LOG(LogPhoneTwin, Log, TEXT("UDP %d listening"), ListenPort); }
	OutSocket = FUdpSocketBuilder(TEXT("PhoneTwinOut")).AsNonBlocking().BoundToAddress(FIPv4Address::Any).BoundToPort(0)
		.WithReceiveBufferSize(1 << 16).WithSendBufferSize(1 << 18).WithBroadcast().Build();
	if (!OutSocket) UE_LOG(LogPhoneTwin, Warning, TEXT("send socket failed: sending from UDP %d"), ListenPort);
	// the gateway straight to Unreal; in the TouchDesigner route TouchDesigner listens on that port instead and passes /tag/* on
	if (bUwbOscInput && UwbRoute == EPhoneTwinUwbRoute::Direct && UwbOscPort > 0 && UwbOscPort != ListenPort)
	{
		UwbSocket = FUdpSocketBuilder(TEXT("PhoneTwinUwbOsc")).AsNonBlocking().AsReusable()
			.BoundToAddress(FIPv4Address::Any).BoundToPort(UwbOscPort).WithReceiveBufferSize(1 << 16).Build();
		if (!UwbSocket) { UE_LOG(LogPhoneTwin, Error, TEXT("OSC %d (UWB 태그)를 열 수 없습니다 (다른 프로그램이 사용 중?)"), UwbOscPort); }
		else { UE_LOG(LogPhoneTwin, Log, TEXT("OSC %d listening for the UWB tag (%s)"), UwbOscPort, *UwbOscAddress); }
	}
	if (bListenTouchDesigner && TdInPort > 0 && TdInPort != ListenPort && !(UwbSocket && TdInPort == UwbOscPort))
	{
		TdSocket = FUdpSocketBuilder(TEXT("PhoneTwinTdOsc")).AsNonBlocking().AsReusable()
			.BoundToAddress(FIPv4Address::Any).BoundToPort(TdInPort).WithReceiveBufferSize(1 << 18).Build();
		if (!TdSocket) { UE_LOG(LogPhoneTwin, Error, TEXT("OSC %d (TouchDesigner → 언리얼)를 열 수 없습니다 (다른 프로그램이 사용 중?)"), TdInPort); }
		else { UE_LOG(LogPhoneTwin, Log, TEXT("OSC %d listening for TouchDesigner (/td/*%s)"), TdInPort, UwbRoute == EPhoneTwinUwbRoute::TouchDesigner ? TEXT(" and the UWB tag's /tag/*") : TEXT("")); }
	}
}

// ------------------------------------------------------------------------------------------------ TouchDesigner -> Unreal (OSC, TdInPort)
void APhoneTwinScanActor::ReceiveTdOsc()
{
	if (!TdSocket) return;
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedRef<FInternetAddr> From = SS->CreateInternetAddr();
	uint8 Buf[4096]; int32 Read = 0; uint32 Pending = 0;
	TArray<PhoneTwin::FOscIn> Msgs;
	for (int32 Guard = 0; Guard < 4000 && TdSocket->HasPendingData(Pending); Guard++)
	{
		if (!TdSocket->RecvFrom(Buf, sizeof(Buf), Read, *From) || Read <= 0) continue;
		Msgs.Reset();
		if (!PhoneTwin::ParseOscPacket(Buf, Read, Msgs)) continue;
		const FString Ip = From->ToString(false);
		for (const PhoneTwin::FOscIn& M : Msgs) HandleTdOsc(M, Ip);
	}
}

void APhoneTwinScanActor::HandleTdOsc(const PhoneTwin::FOscIn& M, const FString& From)
{
	const double Now = GetWorld()->GetTimeSeconds();
	TdLastTime = Now; TdPackets++; TdRateCount++; TdFrom = From;
	if (M.Address.StartsWith(TEXT("/tag/")))
	{
		// the gateway's own messages, passed on by TouchDesigner: used exactly like the direct route (A·B marks, heading)
		TdTagTime = Now; TdTagCount++;
		if (UwbRoute == EPhoneTwinUwbRoute::TouchDesigner) HandleUwbOsc(M, TdUwbPeer.IsEmpty() ? FString(TEXT("TouchDesigner")) : TdUwbPeer);
		return;
	}
	if (M.Address == TEXT("/td/uwbpeer") && M.Str.Num() && !M.Str[0].IsEmpty()) TdUwbPeer = M.Str[0];   // the gateway's IP: vibration goes back there
	FTdValue& V = TdValues.FindOrAdd(M.Address);
	V.Num = M.Num; V.Str = M.Str; V.Time = Now;
}

const APhoneTwinScanActor::FTdValue* APhoneTwinScanActor::Td(const TCHAR* Address, double MaxAge) const
{
	const FTdValue* V = TdValues.Find(Address);
	return V && GetWorld() && GetWorld()->GetTimeSeconds() - V->Time <= MaxAge ? V : nullptr;
}

FString APhoneTwinScanActor::InputText() const
{
	if (bPhoneStandIn) return TEXT("휴대폰 위치 (UWB 신호 없음 → 대체 중)");
	if (Source == EPhoneTwinSource::Phone) return TEXT("휴대폰 (ARCore)");
	return UwbRoute == EPhoneTwinUwbRoute::TouchDesigner ? FString::Printf(TEXT("UWB 태그 · TouchDesigner 경유 (:%d)"), TdInPort)
		: FString::Printf(TEXT("UWB 태그 · OSC 직접 (:%d)"), UwbOscPort);
}

// ------------------------------------------------------------------------------------------------ UWB tag via the Raspberry Pi (OSC)
void APhoneTwinScanActor::ReceiveUwbOsc()
{
	if (!UwbSocket) return;
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedRef<FInternetAddr> From = SS->CreateInternetAddr();
	uint8 Buf[2048]; int32 Read = 0; uint32 Pending = 0;
	TArray<PhoneTwin::FOscIn> Msgs;
	for (int32 Guard = 0; Guard < 1024 && UwbSocket->HasPendingData(Pending); Guard++)
	{
		if (!UwbSocket->RecvFrom(Buf, sizeof(Buf), Read, *From) || Read <= 0) continue;   // a stale "port unreachable" (Windows): skip
		Msgs.Reset();
		if (!PhoneTwin::ParseOscPacket(Buf, Read, Msgs)) continue;
		const FString Ip = From->ToString(false);
		for (const PhoneTwin::FOscIn& M : Msgs) HandleUwbOsc(M, Ip);
	}
}

void APhoneTwinScanActor::HandleUwbOsc(const PhoneTwin::FOscIn& M, const FString& From)
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (M.Address == UwbOscAddress && M.Num.Num() >= 3)
	{
		const double K = UwbOscMetresPerUnit;
		if (!FMath::IsFinite(M.Num[0]) || !FMath::IsFinite(M.Num[1]) || !FMath::IsFinite(M.Num[2])) return;
		// as the gateway sent it (metres); the marks turn Apeficiation's corner frame into the scan frame R
		UwbRaw = FVector(M.Num[0] * K, M.Num[1] * K, M.Num[2] * K);
		UwbRawHist.Add({ Now, UwbRaw });
		while (UwbRawHist.Num() && Now - UwbRawHist[0].Key > 2.0) UwbRawHist.RemoveAt(0);
		UwbMarks.bMirror = bUwbMirror;
		const FVector R = UwbMarks.ToRoom(UwbRaw);
		EspPose.X = R.X; EspPose.Y = R.Y; EspPose.Z = R.Z;
		EspPose.Pitch = EspPose.Roll = 0;   // a UWB tag has no orientation; yaw comes from /tag/heading (walking direction)
		// no /tag/heading (Apeficiation's gateway): face the way the tag walks
		if (Now - UwbHeadingTime > 1.0)
		{
			if (!bUwbHeadingFrom) { UwbHeadingFrom = R; bUwbHeadingFrom = true; }
			const FVector2D D(R.X - UwbHeadingFrom.X, R.Y - UwbHeadingFrom.Y);
			if (D.Size() * 100.0 >= UwbHeadingStepCm) { EspPose.Yaw = FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X)); UwbHeadingFrom = R; }
		}
		EspPose.bValid = true; EspPose.Seq++;
		Esp.LastTime = Now; Esp.Seq = EspPose.Seq; Esp.Packets++;
		if (From != TEXT("TouchDesigner") || Esp.Address.IsEmpty()) Esp.Address = From;   // via TD: keep the gateway's IP once TD told it (/td/uwbpeer)
		bEspFromOsc = true;
	}
	else if (M.Address == TEXT("/tag/heading") && M.Num.Num() >= 1 && FMath::IsFinite(M.Num[0])) { EspPose.Yaw = UwbMarks.YawToRoom(M.Num[0]); UwbHeadingTime = Now; bUwbHeadingFrom = false; }
	else if (M.Address == TEXT("/tag/quality") && M.Num.Num() >= 1)
	{
		UwbQualityTime = Now;
		UwbResidual = M.Num[0];
		UwbAnchors = M.Num.Num() > 1 ? (int32)M.Num[1] : 0;
		if (M.Num.Num() > 2 && M.Num[2] == 0) EspPose.bValid = false;
	}
}

void APhoneTwinScanActor::MarkUwb(int32 Which)
{
	if (Which < 0)
	{
		UwbMarks.bValid = false; bUwbHalfMark = false; bUwbHeadingFrom = false;
		IFileManager::Get().Delete(*(UPhoneTwinSettings::ScanDir() / TEXT("uwb_frame.json")), false, true, true);
		UwbMarkStatus = TEXT("UWB A·B 지움 — 게이트웨이 좌표 그대로");
		UE_LOG(LogPhoneTwin, Log, TEXT("UWB marks cleared"));
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	// average of the last second: one sweep is noisy, the tag stands still on the mark
	FVector Sum = FVector::ZeroVector; int32 N = 0;
	for (const TPair<double, FVector>& P : UwbRawHist) if (Now - P.Key <= 1.0) { Sum += P.Value; N++; }
	if (N < 3) { UwbMarkStatus = TEXT("UWB 표시 실패: 최근 1초 안에 OSC 위치가 없습니다 (게이트웨이 켜졌나요?)"); return; }
	const FVector P = Sum / N;
	if (Which == 0)
	{
		UwbPendingA = P; bUwbHalfMark = true;
		UwbMarkStatus = FString::Printf(TEXT("UWB A 기록 (%.2f, %.2f) m — 이제 태그를 B 위에 두고 8"), P.X, P.Y);
	}
	else
	{
		const FVector A = bUwbHalfMark ? UwbPendingA : UwbMarks.A;
		if (!bUwbHalfMark && !UwbMarks.bValid) { UwbMarkStatus = TEXT("UWB: A를 먼저 (7)"); return; }
		if (FVector2D(P.X - A.X, P.Y - A.Y).Size() < .3) { UwbMarkStatus = TEXT("UWB 표시 실패: A와 B가 30cm보다 가깝습니다"); return; }
		UwbMarks.A = A; UwbMarks.B = P; UwbMarks.bValid = true; bUwbHalfMark = false; bUwbHeadingFrom = false;
		SaveUwbMarks();
		UwbMarkStatus = FString::Printf(TEXT("UWB A·B 맞춤 완료 · A→B 실측 %.2f m"), UwbMarks.Spacing());
	}
	UE_LOG(LogPhoneTwin, Log, TEXT("%s"), *UwbMarkStatus);
}

void APhoneTwinScanActor::SaveUwbMarks() const
{
	const FVector& A = UwbMarks.A; const FVector& B = UwbMarks.B;
	const FString J = FString::Printf(TEXT("{\n  \"note\": \"UWB OSC gateway frame (m) at the scan floor marks A and B, written by Unreal keys 7/8\",\n  \"a\": [%.4f, %.4f, %.4f],\n  \"b\": [%.4f, %.4f, %.4f]\n}\n"),
		A.X, A.Y, A.Z, B.X, B.Y, B.Z);
	FFileHelper::SaveStringToFile(J, *(UPhoneTwinSettings::ScanDir() / TEXT("uwb_frame.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void APhoneTwinScanActor::LoadUwbMarks()
{
	FString J; UwbMarks.bValid = false;
	if (!FFileHelper::LoadFileToString(J, *(UPhoneTwinSettings::ScanDir() / TEXT("uwb_frame.json")))) return;
	TSharedPtr<FJsonObject> O; const TArray<TSharedPtr<FJsonValue>>* A = nullptr; const TArray<TSharedPtr<FJsonValue>>* B = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(J), O) || !O.IsValid()
		|| !O->TryGetArrayField(TEXT("a"), A) || !O->TryGetArrayField(TEXT("b"), B) || A->Num() < 3 || B->Num() < 3) return;
	UwbMarks.A = FVector((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber());
	UwbMarks.B = FVector((*B)[0]->AsNumber(), (*B)[1]->AsNumber(), (*B)[2]->AsNumber());
	UwbMarks.bValid = UwbMarks.Spacing() >= .3;
	if (UwbMarks.bValid) UwbMarkStatus = FString::Printf(TEXT("UWB A·B 맞춤 사용 중 (uwb_frame.json) · A→B 실측 %.2f m"), UwbMarks.Spacing());
}

void APhoneTwinScanActor::Receive()
{
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedRef<FInternetAddr> From = SS->CreateInternetAddr();
	uint8 Buf[1024]; int32 Read = 0; uint32 Pending = 0;
	// the listening socket, and the send socket (a device may answer to the port it was sent from, e.g. PTA1).
	// A failed receive is a "port unreachable" left over from an earlier send (Windows): skip it, do not stop reading.
	for (FSocket* S : { Socket, OutSocket })
	{
		if (!S) continue;
		for (int32 Guard = 0; Guard < 1024 && S->HasPendingData(Pending); Guard++)
		{
			if (!S->RecvFrom(Buf, sizeof(Buf) - 1, Read, *From) || Read <= 0) continue;
			Buf[Read] = 0;
			FString Text = UTF8_TO_TCHAR((const ANSICHAR*)Buf);
			TArray<FString> Lines; Text.ParseIntoArrayLines(Lines);
			const FString Ip = From->ToString(false);
			for (const FString& L : Lines) HandleLine(L, Ip);
		}
	}
}

void APhoneTwinScanActor::HandleLine(const FString& L, const FString& From)
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (L.StartsWith(TEXT("PTP1")))
	{
		PhoneTwin::FPhonePose P;
		if (PhoneTwin::ParsePTP(L, P)) { PhonePose = P; Phone.LastTime = Now; Phone.Address = From; Phone.Seq = P.Seq; Phone.Packets++; PhoneScanId = P.ScanId; }
	}
	else if (L.StartsWith(TEXT("PTE1")))
	{
		PhoneTwin::FEspPose E;
		if (PhoneTwin::ParsePTE(L, E)) { EspPose = E; Esp.LastTime = Now; Esp.Address = From; Esp.Seq = E.Seq; Esp.Packets++; bEspFromOsc = false; }
	}
	else if (L.StartsWith(TEXT("PTA1"))) EspAckTime = Now;   // vibration packets reach the ESP32
	else if (L.StartsWith(TEXT("PTM1")))
	{
		FString Id; FVector3f A, B;
		if (PhoneTwin::ParsePTM(L, Id, A, B)) { PhoneMarkScan = Id; PhoneMarkA = A; PhoneMarkB = B; PhoneMarkTime = Now; }
	}
}

// ------------------------------------------------------------------------------------------------ internet relay (PROTOCOL.md §3)
void APhoneTwinScanActor::ConnectRelay()
{
	const UPhoneTwinSettings* S = GetDefault<UPhoneTwinSettings>();
	FString Base = S->RelayUrl.TrimStartAndEnd();
	if (!bUseRelay || Base.IsEmpty()) { RelayStatus.Reset(); UE_LOG(LogPhoneTwin, Log, TEXT("relay off (Project Settings > Phone Twin > Relay Url is empty)")); return; }
	Base.RemoveFromEnd(TEXT("/"));
	if (Base.StartsWith(TEXT("https://"))) Base = TEXT("wss://") + Base.Mid(8); else if (Base.StartsWith(TEXT("http://"))) Base = TEXT("ws://") + Base.Mid(7);
	const FString Url = FString::Printf(TEXT("%s/ws?room=%s&role=unreal&key=%s"), *Base, *FGenericPlatformHttp::UrlEncode(S->RelayRoom), *FGenericPlatformHttp::UrlEncode(S->RelayKey));
	FModuleManager::LoadModuleChecked<FWebSocketsModule>(TEXT("WebSockets"));
	Relay = FWebSocketsModule::Get().CreateWebSocket(Url, TEXT(""));
	RelayStatus = TEXT("연결 중…");
	TWeakObjectPtr<APhoneTwinScanActor> Weak(this);
	UE_LOG(LogPhoneTwin, Log, TEXT("relay connecting: %s/ws?room=%s&role=unreal"), *Base, *S->RelayRoom);
	Relay->OnConnected().AddLambda([Weak]() { if (Weak.IsValid()) { Weak->RelayStatus = TEXT("연결됨"); UE_LOG(LogPhoneTwin, Log, TEXT("relay connected")); } });
	Relay->OnConnectionError().AddLambda([Weak](const FString& Err) { if (Weak.IsValid()) { Weak->RelayStatus = TEXT("연결 실패: ") + Err; Weak->RelayRetry = 3; UE_LOG(LogPhoneTwin, Warning, TEXT("relay error: %s"), *Err); } });
	Relay->OnClosed().AddLambda([Weak](int32 Code, const FString& Reason, bool) { if (Weak.IsValid()) { Weak->RelayStatus = FString::Printf(TEXT("끊김 (%d)"), Code); Weak->RelayRetry = 2; } });
	Relay->OnMessage().AddLambda([Weak](const FString& Msg)
	{
		APhoneTwinScanActor* A = Weak.Get(); if (!A) return;
		TArray<FString> Lines; Msg.ParseIntoArrayLines(Lines);
		for (const FString& L : Lines)
		{
			if (L.StartsWith(TEXT("PTR1,peers,"))) A->RelayPeers = L.Mid(11).Replace(TEXT(","), TEXT(" "));
			else if (L.StartsWith(TEXT("PTR1,pong,")))
			{
				const double Ms = (FPlatformTime::Seconds() - FCString::Atod(*L.Mid(10))) * 1000.0;
				A->RelayRtt.Add(Ms); if (A->RelayRtt.Num() > 10) A->RelayRtt.RemoveAt(0);
			}
			else if (!L.StartsWith(TEXT("PTR1"))) A->HandleLine(L, TEXT("relay"));
		}
	});
	Relay->Connect();
}

void APhoneTwinScanActor::TickRelay(float DeltaSeconds)
{
	if (!Relay.IsValid()) return;
	if (RelayRetry > 0 && (RelayRetry -= DeltaSeconds) <= 0) { RelayRetry = 0; Relay.Reset(); ConnectRelay(); return; }
	if (Relay->IsConnected() && (RelayPing += DeltaSeconds) > 2.0)
	{
		RelayPing = 0;
		Relay->Send(FString::Printf(TEXT("PTR1,ping,%.6f"), FPlatformTime::Seconds()));
	}
}

void APhoneTwinScanActor::SendTo(const FString& Address, int32 Port, const FString& Line)
{
	FSocket* Out = OutSocket ? OutSocket : Socket;
	if (!Out || Address.IsEmpty()) return;
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedRef<FInternetAddr> To = SS->CreateInternetAddr();
	bool bValidIp = false; To->SetIp(*Address, bValidIp); To->SetPort(Port);
	if (!bValidIp) return;
	FTCHARToUTF8 U(*Line); int32 Sent = 0;
	Out->SendTo((const uint8*)U.Get(), U.Length(), Sent, *To);
}

void APhoneTwinScanActor::SendBytes(const FString& Address, int32 Port, const TArray<uint8>& Bytes)
{
	FSocket* Out = OutSocket ? OutSocket : Socket;
	if (!Out || Address.IsEmpty()) return;
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedRef<FInternetAddr> To = SS->CreateInternetAddr();
	bool bValidIp = false; To->SetIp(*Address, bValidIp); To->SetPort(Port);
	if (!bValidIp) return;
	int32 Sent = 0;
	Out->SendTo(Bytes.GetData(), Bytes.Num(), Sent, *To);
}

FVector APhoneTwinScanActor::TrackerRoomM() const { return FVector(TrackerPos.X, -TrackerPos.Y, TrackerPos.Z) / 100.0; }

void APhoneTwinScanActor::SendOsc()
{
	// PROTOCOL.md §4 — room frame R: metres, origin = floor mark A, +X towards B, +Y left, +Z up
	if (!bSendOsc || OscAddress.IsEmpty()) return;
	using PhoneTwin::FOscMessage;
	const auto Room = [](const FVector& UE) { return FVector(UE.X, -UE.Y, UE.Z) / 100.0; };
	SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/state")).Int(bTracking ? 1 : 0).Int(IsStarted() ? 1 : 0)
		.Int(ActiveSource() == EPhoneTwinSource::Phone ? 0 : 1).Int(Objects.Num()).Encode());
	SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/scan")).Str(LoadedScanId).Encode());

	// which input drives the audience, and how fresh it is (the phone standing in for a silent UWB tag says so)
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0;
	const bool bPhoneIn = ActiveSource() == EPhoneTwinSource::Phone;
	const FLink& In = bPhoneIn ? Phone : Esp;
	SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/input")).Int(bPhoneIn ? 0 : 1)
		.Str(bPhoneStandIn ? TEXT("휴대폰 (UWB 대체)") : bPhoneIn ? TEXT("휴대폰") : (bEspFromOsc ? TEXT("UWB 태그") : TEXT("ESP32"))).Float(In.Packets > 0 ? (float)(Now - In.LastTime) : -1.f).Encode());
	if (bExhibitionMode)   // exhibition: visit phase, seconds in the room, the object being zoomed on
	{
		const int32 Phase = (int32)ExhPhase;
		const float Secs = ExhFrame.Seconds;
		const bool bFocus = ExhObjs.IsValidIndex(ExhFocus) && Objects.IsValidIndex(ExhObjs[ExhFocus].Obj);
		SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/exhibition")).Int(Phase).Float(Secs).Int(bFocus ? ExhFocus : -1)
			.Str(bFocus ? Objects[ExhObjs[ExhFocus].Obj].Name : FString()).Float(bFocus ? ExhObjs[ExhFocus].Dust.EverShare() : 0.f).Encode());
	}
	if (!bPhoneIn && bEspFromOsc && !bPhoneStandIn)   // UWB gateway quality: residual m, anchors used, fresh (the Apeficiation gateway sends none -> -1 0 0)
	{
		const bool bFresh = Now - UwbQualityTime < 2.0;
		SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/uwb")).Float(bFresh ? (float)UwbResidual : -1.f).Int(bFresh ? UwbAnchors : 0).Int(bFresh ? 1 : 0).Encode());
	}
	if (Now - OscSlowTime >= 1.0)   // things that rarely change: once a second
	{
		OscSlowTime = Now;
		SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/look")).Int((int32)Look).Int(bLightUp ? 1 : 0).Str(LookText()).Encode());
		FVector MA, MB; bool bPhoneMarks = false;
		if (MarksAB(MA, MB, bPhoneMarks))
		{
			const FVector RA = Room(MA), RB = Room(MB);
			SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/marks")).Float(RA.X).Float(RA.Y).Float(RB.X).Float(RB.Y).Int(bPhoneMarks ? 2 : 1).Encode());
		}
		else SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/marks")).Float(0).Float(0).Float(0).Float(0).Int(0).Encode());
		// each object's floor footprint (room frame, m): the real collision shape's extent instead of a circle
		for (int32 i = 0; i < Objects.Num(); i++)
		{
			const FObjectUE& O = Objects[i];
			FVector2D Lo(1e9, 1e9), Hi(-1e9, -1e9);
			const double Pad = O.Cells.Num() ? O.CellR : O.R;
			if (O.Cells.Num()) for (const FVector& Cell : O.Cells) { const FVector R = Room(Cell); Lo.X = FMath::Min(Lo.X, R.X); Lo.Y = FMath::Min(Lo.Y, R.Y); Hi.X = FMath::Max(Hi.X, R.X); Hi.Y = FMath::Max(Hi.Y, R.Y); }
			else { const FVector R = Room(O.C); Lo = Hi = FVector2D(R.X, R.Y); }
			const float P = (float)(Pad / 100.0);
			SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/shape")).Int(i).Float(Lo.X - P).Float(Lo.Y - P).Float(Hi.X + P).Float(Hi.Y + P).Int(O.Cells.Num() ? 1 : 0).Encode());
		}
	}
	if (!bTracking) return;
	const FVector P = TrackerRoomM(), F = Room(TrackerRot.Vector() * 100.0);
	SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/pos")).Float(P.X).Float(P.Y).Float(P.Z).Encode());
	SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/dir")).Float(F.X).Float(F.Y).Float(F.Z).Float(-TrackerRot.Yaw).Encode());
	SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/nearest")).Int(ObjectId).Float(DistanceCm).Float(Intensity).Int(bContact ? 1 : 0).Str(ObjectName).Encode());
	for (int32 i = 0; i < Objects.Num(); i++)
	{
		// floor distance (what the audience walks) and hand distance (what the vibration uses), both to the object's surface
		const FObjectUE& O = Objects[i];
		const double Floor = O.FloorD, Hand = O.HandD;
		const FVector C = Room(O.C);
		SendBytes(OscAddress, OscPort, FOscMessage(TEXT("/phonetwin/object")).Int(i).Int(O.Id).Str(O.Name).Str(O.Label)
			.Float(Floor).Float(Hand).Float(C.X).Float(C.Y).Float(C.Z).Float(O.R).Encode());
	}
}

void APhoneTwinScanActor::SendWeb()
{
	// the web viewer listens on the relay as "viewer"; one PTU1 line shows the audience whichever device drives it
	if (!Relay.IsValid() || !Relay->IsConnected() || (!bTracking && !bWebValid)) return;
	bWebValid = bTracking;
	Relay->Send(PhoneTwin::MakePTU(++WebSeq, bTracking, ActiveSource() == EPhoneTwinSource::Phone ? TEXT("phone") : TEXT("esp32"), TrackerRoomM(), -TrackerRot.Yaw, ObjectId, DistanceCm, Intensity, LoadedScanId));
}

void APhoneTwinScanActor::SendHaptics()
{
	const FString Line = PhoneTwin::MakePTH(++SendSeq, bTracking, Intensity, bContact, ObjectId, DistanceCm < 0 ? 1e9 : DistanceCm);
	const FString EspIp = !EspAddress.IsEmpty() ? EspAddress : Esp.Address;
	if (Source == EPhoneTwinSource::Esp32 || bAlwaysVibrateEsp) SendTo(EspIp, EspHapticPort, Line);
	if (Source == EPhoneTwinSource::Phone || bAlwaysVibratePhone || bPhoneStandIn) SendTo(Phone.Address, PhoneHapticPort, Line);
	// relay: one line reaches every phone/ESP32 in the room
	if (Relay.IsValid() && Relay->IsConnected()) Relay->Send(Line);
}

bool APhoneTwinScanActor::IsSourceAlive(EPhoneTwinSource S) const
{
	const UWorld* W = GetWorld(); if (!W) return false;
	const FLink& L = S == EPhoneTwinSource::Phone ? Phone : Esp;
	const bool bValid = S == EPhoneTwinSource::Phone ? PhonePose.bValid : EspPose.bValid;
	return W->GetTimeSeconds() - L.LastTime < LinkTimeout(L) && bValid;
}

double APhoneTwinScanActor::LinkTimeout(const FLink& L) const
{
	return L.Address == TEXT("relay") ? FMath::Max(SignalTimeout, RelaySignalTimeout) : SignalTimeout;
}

// ------------------------------------------------------------------------------------------------ per frame
void APhoneTwinScanActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bRuntimeStarted)   // the start screen is up: the scan is shown, nothing listens or sends yet
	{
		TickLight(DeltaSeconds);
		if (bExhibitionMode) TickExhibition(DeltaSeconds); else UpdateOverview(DeltaSeconds);
		if (bHideLevelGeometry && (HideTimer += DeltaSeconds) > 1.0) { HideTimer = 0; HideOthers(); }
		return;
	}
	Receive();
	ReceiveUwbOsc();
	ReceiveTdOsc();
	if ((TdRateTimer += DeltaSeconds) >= 1.0) { TdRate = TdRateCount / TdRateTimer; TdTagRate = TdTagCount / TdRateTimer; TdRateCount = TdTagCount = 0; TdRateTimer = 0; }
	TickRelay(DeltaSeconds);
	HandleKeys();
	UpdateTracker();
	Measure();
	UpdateSounds();
	TickCollisionFile(DeltaSeconds);
	TickLight(DeltaSeconds);
	if (bExhibitionMode) TickExhibition(DeltaSeconds); else UpdateOverview(DeltaSeconds);
	if (bDrawDebug && !bExhibitionMode) DrawDebug();

	if (bHideLevelGeometry && (HideTimer += DeltaSeconds) > 1.0) { HideTimer = 0; HideOthers(); }   // e.g. the character the game mode spawns
	SendAccum += DeltaSeconds;
	if (SendAccum >= 1.0 / SendRateHz)
	{
		SendAccum = FMath::Fmod(SendAccum, 1.0 / SendRateHz);
		SendHaptics();
		SendOsc();
		OnProximity.Broadcast(DistanceCm, Intensity, ObjectId, ObjectName);
	}
	WebAccum += DeltaSeconds;
	if (WebAccum >= 1.0 / WebRateHz) { WebAccum = FMath::Fmod(WebAccum, 1.0 / WebRateHz); SendWeb(); }
	if (bAutoSync && !FPhoneTwinSync::Get().IsRunning())
	{
		SyncTimer += DeltaSeconds;
		if (SyncTimer > GetDefault<UPhoneTwinSettings>()->SyncIntervalSeconds) SyncNow();
	}
}

bool APhoneTwinScanActor::IsStarted() const
{
	// The phone's "걷기 테스트 시작" is the start switch for everything. Without a phone (ESP32 only) it is always on.
	const UWorld* W = GetWorld();
	const bool bPhonePresent = W && Phone.Packets > 0 && W->GetTimeSeconds() - Phone.LastTime < 2.0;
	return !bRequirePhoneWalkStart || !bPhonePresent || PhonePose.bWalk;
}

void APhoneTwinScanActor::UpdateTracker()
{
	// the UWB tag is the input but silent (not connected, gateway off, TouchDesigner closed): the phone's position stands in
	const bool bWasStandIn = bPhoneStandIn;
	bPhoneStandIn = Source == EPhoneTwinSource::Esp32 && bUwbPhoneFallback && !IsSourceAlive(EPhoneTwinSource::Esp32) && IsSourceAlive(EPhoneTwinSource::Phone);
	if (bPhoneStandIn != bWasStandIn) UE_LOG(LogPhoneTwin, Log, TEXT("%s"), bPhoneStandIn ? TEXT("UWB tag silent: the phone's position stands in") : TEXT("UWB tag back (or phone gone): the tag moves the visitor"));
	const EPhoneTwinSource Use = ActiveSource();
	bTracking = IsSourceAlive(Use) && IsStarted();
	if (!bTracking) return;
	if (Use == EPhoneTwinSource::Phone)
	{
		TrackerPos = Frame.Point(PhonePose.P);
		const FVector F = Frame.Dir(PhonePose.F), U = Frame.Dir(PhonePose.U);
		TrackerRot = FRotationMatrix::MakeFromXZ(F, U).Rotator();
	}
	else
	{
		const FRotator Yaw(0, EspYawOffset, 0);
		TrackerPos = EspOrigin + Yaw.RotateVector(PhoneTwin::RoomToUnreal(EspPose.X, EspPose.Y, EspPose.Z) * EspScale);
		TrackerRot = PhoneTwin::RoomRotToUnreal(EspPose.Yaw, EspPose.Pitch, EspPose.Roll); TrackerRot.Yaw += EspYawOffset;
	}
	Tracker->SetWorldLocationAndRotation(GetActorTransform().TransformPosition(TrackerPos), GetActorTransform().TransformRotation(TrackerRot.Quaternion()));
	Probe = TrackerPos + TrackerRot.Vector() * ProbeOffset;
}

void APhoneTwinScanActor::MeasureObjects()
{
	// every object's distance from its surface, once per frame: vibration, sound, OSC and the debug view all use these
	for (FObjectUE& O : Objects)
	{
		if (O.Cells.IsEmpty())
		{
			const FVector D = Probe - O.C; const double Len = D.Size();
			O.FloorD = FMath::Max(0.0, FVector::Dist2D(TrackerPos, O.C) - O.R); O.HandD = FMath::Max(0.0, Len - O.R);
			O.HandNear = Len > 1e-3 ? O.C + D / Len * O.R : Probe;
			const FVector F(TrackerPos.X - O.C.X, TrackerPos.Y - O.C.Y, 0); const double FLen = F.Size();
			O.FloorNear = FLen > 1e-3 ? O.C + F / FLen * FMath::Min(O.R, FLen) : O.C;
			O.FloorNear.Z = FMath::Clamp(TrackerPos.Z, O.C.Z - O.R, O.C.Z + O.R);
			continue;
		}
		double Floor2 = 1e24, Hand2 = 1e24, ZLo = 1e24, ZHi = -1e24; int32 HandAt = 0, FloorAt = 0;
		for (int32 i = 0; i < O.Cells.Num(); i++)
		{
			const FVector& C = O.Cells[i];
			const double Dx = C.X - TrackerPos.X, Dy = C.Y - TrackerPos.Y, F2 = Dx * Dx + Dy * Dy;
			if (F2 < Floor2) { Floor2 = F2; FloorAt = i; }
			ZLo = FMath::Min(ZLo, C.Z); ZHi = FMath::Max(ZHi, C.Z);
			const double H2 = FVector::DistSquared(C, Probe);
			if (H2 < Hand2) { Hand2 = H2; HandAt = i; }
		}
		O.FloorD = FMath::Max(0.0, FMath::Sqrt(Floor2) - O.CellR); O.HandD = FMath::Max(0.0, FMath::Sqrt(Hand2) - O.CellR);
		O.HandNear = O.Cells[HandAt];
		// where a touch wave starts: the nearest cell in the floor plane at the audience's height (same spot as the web's checkTouches)
		O.FloorNear = O.Cells[FloorAt]; O.FloorNear.Z = FMath::Clamp(TrackerPos.Z, ZLo - O.CellR, ZHi + O.CellR);
	}
}

void APhoneTwinScanActor::Measure()
{
	bHasNearest = false;
	if (!bTracking)
	{
		DistanceCm = -1; Intensity = 0; bContact = false; ObjectId = -1; ObjectName.Reset();
		return;
	}
	MeasureObjects();
	double Best = TNumericLimits<double>::Max(); int32 Obj = -1; FVector Near = Probe;
	if (bReactToSurfaces && !Grid.IsEmpty())
	{
		FVector P;
		const double D = Grid.Nearest(Probe, ReactRange, bIgnoreFloor ? FloorZ + FloorMargin : -1e12, P);
		if (D < ReactRange)
		{
			Best = D; Near = P; Obj = 0;
			for (const FObjectUE& O : Objects) if (O.bAi && O.Cells.IsEmpty() && FVector::Dist(P, O.C) < O.R + 10.0) { Obj = O.Id; break; }   // surface of a recognised object
		}
	}
	float BestI = Obj == -1 ? 0.f : PhoneTwin::ObjectIntensity(Best, ReactRange, ContactDistance);   // walls too: clear the moment the hand is there
	int32 Win = -1;
	for (int32 i = 0; i < Objects.Num(); i++)
	{
		const FObjectUE& O = Objects[i];
		if (O.bAi && O.Cells.IsEmpty()) continue;   // old scans: AI objects are approximate spheres, their surface comes from the scan
		const float I = PhoneTwin::ObjectIntensity(O.HandD, O.HapticRangeCm > 0 ? O.HapticRangeCm : ObjectReactRange, ContactDistance);
		// the strongest wins; a real shape lies on the scan surface, so it also wins a near tie with the surface (name, sound)
		if (I > 0 && (I > BestI || (Obj == 0 && I > BestI - .05f))) { BestI = FMath::Max(BestI, I); Best = O.HandD; Obj = O.Id; Near = O.HandNear; Win = i; }
	}
	if (Win >= 0)
	{
		const FObjectUE& O = Objects[Win];
		if (O.Haptic != PhoneTwin::EHaptic::Steady)
		{
			HapticPhase += GetWorld()->GetDeltaSeconds() * PhoneTwin::HapticRate(O.Haptic, BestI);
			BestI *= PhoneTwin::HapticShape(O.Haptic, HapticPhase);
		}
		BestI = FMath::Clamp(BestI * O.HapticGain, 0.f, 1.f);
	}
	Intensity = BestI;
	bContact = Obj != -1 && Best <= FMath::Min<double>(ContactDistance, ReactRange * .9);
	if (Obj == -1) { DistanceCm = -1; } else { DistanceCm = Best; NearestPoint = Near; bHasNearest = true; }
	ObjectId = Obj; ObjectName.Reset();
	if (Obj == 0) ObjectName = TEXT("스캔 표면");
	for (const FObjectUE& O : Objects) if (O.Id == Obj) ObjectName = O.Name;
}

USoundBase* APhoneTwinScanActor::LoadUserSound(const FString& Ref, bool bLoop)
{
	if (Ref.IsEmpty()) return nullptr;
	USoundBase* Out = nullptr;
	if (Ref.StartsWith(TEXT("/")))
	{
		Out = LoadObject<USoundBase>(nullptr, *Ref);
		if (!Out) UE_LOG(LogPhoneTwin, Warning, TEXT("sound asset not found: %s"), *Ref);
	}
	else
	{
		UPhoneTwinFileWave* W = NewObject<UPhoneTwinFileWave>(this); FString Err;
		if (W->LoadFile(UPhoneTwinSettings::ScanDir() / TEXT("sounds") / FPaths::GetCleanFilename(Ref), bLoop, Err)) Out = W;
		else UE_LOG(LogPhoneTwin, Warning, TEXT("sound %s: %s"), *Ref, *Err);
	}
	if (Out) UserSounds.Add(Out);
	return Out;
}

APhoneTwinScanActor::FObjSound APhoneTwinScanActor::MakeObjSound(const FString& Label, const FString& Name, const FVector& Where, USoundBase* NearAsset, const FString& TouchRef)
{
	FObjSound S;
	auto NewComp = [&](USoundBase* Snd)
	{
		UAudioComponent* A = NewObject<UAudioComponent>(this);
		A->bAutoActivate = false; A->bAllowSpatialization = false; A->SetSound(Snd);
		A->SetupAttachment(Root); A->RegisterComponent(); A->SetRelativeLocation(Where);
		ObjectAudio.Add(A);
		return A;
	};
	USoundBase* EditorTouch = LoadUserSound(TouchRef, false);
	if (UPhoneTwinFileWave* W = Cast<UPhoneTwinFileWave>(EditorTouch)) { S.TouchWave = W; S.TouchComp = NewComp(W); }
	else S.TouchAsset = EditorTouch;
	if (!S.TouchAsset && !S.TouchWave) if (const TObjectPtr<USoundBase>* T = TouchSounds.Find(Label)) S.TouchAsset = *T;
	if (!S.TouchAsset && !S.TouchWave) if (const TObjectPtr<USoundBase>* T = TouchSounds.Find(Name)) S.TouchAsset = *T;
	if (!S.TouchAsset && !S.TouchWave) S.TouchAsset = DefaultTouchSound;
	if (NearAsset) S.Near = NewComp(NearAsset);
	if (bBuiltinBeep && (!NearAsset || (!S.TouchAsset && !S.TouchWave)))
	{
		// the calm voice is made from what the object is: its pad for approaching, its chime for touching
		const PhoneTwin::FCalmVoice V = PhoneTwin::CalmVoiceFor(Label);
		S.Wave = NewObject<UPhoneTwinCalmWave>(this);
		S.Wave->Configure(V); S.Idea = V.Idea;
		S.Calm = NewComp(S.Wave);
		if (!S.Near) S.Near = S.Calm;
	}
	return S;
}

void APhoneTwinScanActor::DriveSound(FObjSound& S, float NearGain, bool bTouchNow, bool bReleased, int32 Index)
{
	const double Now = GetWorld()->GetTimeSeconds();
	S.Gain = NearGain;
	// touch: one chime when it starts, then a softer one every TouchRepeatSeconds while it lasts
	if (bTouchNow && Now - S.LastStrike > (S.bTouching ? (double)TouchRepeatSeconds : .8))
	{
		const float Strength = S.bTouching ? .55f : 1.f;
		S.bTouching = true; S.LastStrike = Now;
		if (S.TouchWave)
		{
			S.TouchComp->SetVolumeMultiplier(MasterVolume * Strength * S.Volume);
			S.TouchWave->Restart();
			if (!S.TouchComp->IsPlaying()) S.TouchComp->Play();
		}
		else if (S.TouchAsset) UGameplayStatics::PlaySound2D(this, S.TouchAsset, MasterVolume * Strength * S.Volume);
		else if (S.Wave) S.Wave->Touch(Strength);
		if (bSendOsc && !OscAddress.IsEmpty())
		{
			const bool bObj = Objects.IsValidIndex(Index);
			SendBytes(OscAddress, OscPort, PhoneTwin::FOscMessage(TEXT("/phonetwin/touch")).Int(Index).Int(bObj ? Objects[Index].Id : 0)
				.Str(bObj ? Objects[Index].Name : FString(TEXT("스캔 표면"))).Float(Strength).Encode());
		}
	}
	else if (bReleased) S.bTouching = false;

	// approach layer: the user's looping sound, or the calm pad
	if (S.Wave) S.Wave->SetNear(S.Near == S.Calm ? NearGain : 0.f);
	if (S.Near && S.Near != S.Calm)
	{
		const float V = NearGain * MasterVolume;
		if (V > .01f) { S.Near->SetVolumeMultiplier(V); if (!S.Near->IsPlaying()) S.Near->Play(); }
		else if (S.Near->IsPlaying()) S.Near->Stop();
	}
	// the calm wave runs while its pad or a chime can be heard; the synth fades by itself, so stopping 3 s later is silent
	if (S.Calm)
	{
		if ((S.Near == S.Calm && NearGain > .005f) || (!S.TouchAsset && !S.TouchWave && Now - S.LastStrike < 9.0)) S.LastLoud = Now;
		if (Now - S.LastLoud < 3.0) { S.Calm->SetVolumeMultiplier(MasterVolume); if (!S.Calm->IsPlaying()) S.Calm->Play(); }
		else if (S.Calm->IsPlaying()) S.Calm->Stop();
	}
}

void APhoneTwinScanActor::UpdateSounds()
{
	const double Now = GetWorld()->GetTimeSeconds();
	// scan surface (walls, furniture without a label): the hand coming close to it
	const bool bSurface = bTracking && ObjectId == 0;
	DriveSound(SurfaceSnd, bSurface ? Intensity * .7f : 0.f, bSurface && bContact, !(bSurface && bContact), -1);

	// object sounds: nearest MaxSimultaneousSounds within SoundRange, louder when closer, 30% when behind
	TArray<TPair<double, int32>> Near;
	TArray<double> FloorD; FloorD.Init(1e12, Objects.Num());
	if (bTracking)
		for (int32 i = 0; i < Objects.Num(); i++)
		{
			const double D = bSoundsFromHand ? Objects[i].HandD : Objects[i].FloorD;   // just before the hand reaches it
			FloorD[i] = D;
			if (D < (Objects[i].MaxCm >= 0 ? Objects[i].MaxCm : SoundRange) && !Objects[i].bMuted) Near.Add({D, i});
		}
	Near.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; });
	TArray<float> Gain; Gain.SetNumZeroed(Objects.Num());
	const FVector Fwd = FVector(TrackerRot.Vector().X, TrackerRot.Vector().Y, 0).GetSafeNormal();
	for (int32 k = 0; k < FMath::Min(MaxSimultaneousSounds, Near.Num()); k++)
	{
		const int32 i = Near[k].Value; const double D = Near[k].Key;
		// same formula as distanceGain() in web/collision_core.js
		const double Full = Objects[i].FullCm >= 0 ? Objects[i].FullCm : SoundFullDistance, Max = Objects[i].MaxCm >= 0 ? Objects[i].MaxCm : SoundRange;
		const double G = D <= Full ? 1.0 : FMath::Clamp((Max - D) / FMath::Max(1.0, Max - Full), 0.0, 1.0);
		const FVector To = FVector(Objects[i].C.X - TrackerPos.X, Objects[i].C.Y - TrackerPos.Y, 0).GetSafeNormal();
		const double Front = Fwd.IsNearlyZero() || To.IsNearlyZero() ? 1.0 : FVector::DotProduct(Fwd, To);
		Gain[i] = (float)(G * G * Objects[i].Volume * (Front >= 0 ? 1.0 : FMath::Lerp(1.0, .3, -Front)));
	}
	SoundNow.Reset(); float Loudest = .05f;
	for (int32 i = 0; i < Sounds.Num() && i < Objects.Num(); i++)
	{
		const bool bHand = bTracking && bContact && ObjectId == Objects[i].Id;
		// the chime: the hand touching (or, without bSoundsFromHand, the audience standing within TouchDistance)
		const bool bAt = bSoundsFromHand ? FloorD[i] <= ContactDistance : FloorD[i] <= TouchDistance;
		const bool bTouch = bTracking && !Objects[i].bMuted && (bHand || bAt);
		const bool bRelease = !bTracking || (!bHand && FloorD[i] > (bSoundsFromHand ? ContactDistance + 5.0 : TouchDistance + 15.0));
		DriveSound(Sounds[i], Gain[i], bTouch, bRelease, i);
		// the light of a touch starts the moment the hand feels the object (where its vibration sets in), at the spot nearest the hand;
		// while the hand stays, a softer one follows from wherever it is now. Same rule in web/exhibition.js.
		FObjSound& Lit = Sounds[i];
		const double D = bSoundsFromHand ? Objects[i].HandD : FloorD[i];
		const double On = bSoundsFromHand ? FMath::Max3((double)ContactDistance, (double)ObjectReactRange, bExhibitionMode ? (double)ExhTouchDistance : 0.0) : (double)TouchDistance;
		if (bTracking && (bHand || D <= On))
		{
			if (!Lit.bLit || Now - Lit.LitAt >= FMath::Max(1.f, TouchRepeatSeconds))
			{
				StartTouchWave(bHand || bSoundsFromHand ? Objects[i].HandNear : Objects[i].FloorNear, Lit.bLit ? .55f : 1.f);
				LastWaveName = Objects[i].Name; Lit.LitAt = Now;
			}
			Lit.bLit = true;
		}
		else if (!bTracking || D > On + (bSoundsFromHand ? 5.0 : 15.0)) Lit.bLit = false;
		const float Shown = Now - Sounds[i].LastStrike < 2.0 ? 1.f : Gain[i];
		if (Shown > Loudest && !Sounds[i].Idea.IsEmpty()) { Loudest = Shown; SoundNow = FString::Printf(TEXT("%s%s — %s"), Now - Sounds[i].LastStrike < 2.0 ? TEXT("닿음 ") : TEXT(""), *Objects[i].Name, *Sounds[i].Idea); }
	}
}

void APhoneTwinScanActor::DrawDebug() const
{
	const UWorld* W = GetWorld(); const FTransform& T = GetActorTransform();
	for (const FObjectUE& O : Objects)
	{
		// only the object being approached gets an outline, so the point cloud stays the picture
		const bool bHot = O.Id == ObjectId;
		if (O.Cells.Num())
		{
			if (bHot || bShowCollisions)
				for (int32 i = 0; i < O.Cells.Num(); i += FMath::Max(1, O.Cells.Num() / 1500))
					DrawDebugPoint(W, T.TransformPosition(O.Cells[i]), bHot ? 6.f : 4.f, bHot ? FColor(255, 120, 80) : FColor(103, 232, 249), false, -1);
		}
		else if (bHot || (!bHideLevelGeometry && !O.bAi)) DrawDebugSphere(W, T.TransformPosition(O.C), O.R, 16, bHot ? FColor(255, 120, 80) : FColor::Yellow, false, -1, 0, bHot ? 1.f : .5f);
		DrawDebugString(W, T.TransformPosition(O.C + FVector(0, 0, O.R + 10)), O.Name, nullptr, FColor::White, 0, true, 1.1f);
	}
	// floor marks A (green, the middle of the floor) and B (blue); the arrow A->B is +X, the way the model faces
	FVector MA, MB; bool bPhoneMarks = false;
	if (MarksAB(MA, MB, bPhoneMarks))
	{
		const FVector Up(0, 0, 1), A0 = T.TransformPosition(MA), B0 = T.TransformPosition(MB);
		DrawDebugCircle(W, A0 + Up, 15, 32, FColor(50, 255, 100), false, -1, 0, 2.f, T.GetUnitAxis(EAxis::X), T.GetUnitAxis(EAxis::Y), false);
		DrawDebugLine(W, A0, A0 + T.TransformVector(Up * 35), FColor(50, 255, 100), false, -1, 0, 2.f);
		DrawDebugString(W, A0 + T.TransformVector(Up * 42), TEXT("A"), nullptr, FColor(50, 255, 100), 0, true, 1.4f);
		DrawDebugCircle(W, B0 + Up, 15, 32, FColor(80, 150, 255), false, -1, 0, 2.f, T.GetUnitAxis(EAxis::X), T.GetUnitAxis(EAxis::Y), false);
		DrawDebugLine(W, B0, B0 + T.TransformVector(Up * 35), FColor(80, 150, 255), false, -1, 0, 2.f);
		DrawDebugString(W, B0 + T.TransformVector(Up * 42), TEXT("B (+X)"), nullptr, FColor(80, 150, 255), 0, true, 1.4f);
		DrawDebugDirectionalArrow(W, A0 + T.TransformVector(Up * 2), B0 + T.TransformVector(Up * 2), 25, FColor::White, false, -1, 0, 2.f);
	}
	if (!bTracking) return;
	// the audience as a standing figure (floor -> device) so it reads from far away, and a line + distance to every object
	const double FootZ = FMath::Min(FloorZ, TrackerPos.Z - 20);
	const FVector Foot = T.TransformPosition(FVector(TrackerPos.X, TrackerPos.Y, FootZ));
	DrawDebugCylinder(W, Foot, T.TransformPosition(TrackerPos), 16, 16, FColor(40, 220, 255), false, -1, 0, 1.5f);
	DrawDebugCircle(W, Foot, 30, 32, FColor(40, 220, 255), false, -1, 0, 2.f, T.GetUnitAxis(EAxis::X), T.GetUnitAxis(EAxis::Y), false);
	if (View == EPhoneTwinView::Overview)
		for (const FObjectUE& O : Objects)
		{
			const double D = O.FloorD;
			if (D > (O.MaxCm >= 0 ? O.MaxCm : SoundRange)) continue;
			const FVector A = T.TransformPosition(FVector(TrackerPos.X, TrackerPos.Y, FootZ + 2)), B = T.TransformPosition(FVector(O.C.X, O.C.Y, FootZ + 2));
			DrawDebugLine(W, A, B, O.Id == ObjectId ? FColor::Red : FColor(255, 200, 60), false, -1, 0, .8f);
			DrawDebugString(W, (A + B) * .5, FString::Printf(TEXT("%.0f cm"), D), nullptr, FColor::White, 0, true, 1.f);
		}
	const FVector P = T.TransformPosition(TrackerPos), H = T.TransformPosition(Probe);
	const FColor C = bContact ? FColor::Red : Intensity > 0 ? FColor::Orange : FColor(40, 220, 255);
	DrawDebugSphere(W, H, 4 + 6 * Intensity, 12, C, false, -1, 0, 1.2f);
	DrawDebugDirectionalArrow(W, P, P + T.TransformVector(TrackerRot.Vector()) * 40, 12, FColor(40, 220, 255), false, -1, 0, 1.2f);
	DrawDebugSphere(W, H, ReactRange, 20, FColor(255, 160, 40, 60), false, -1, 0, .3f);
	if (bHasNearest) DrawDebugLine(W, H, T.TransformPosition(NearestPoint), FColor::Orange, false, -1, 0, 1.5f);
}

bool APhoneTwinScanActor::MarksAB(FVector& OutA, FVector& OutB, bool& bFromPhone) const
{
	// the phone's marks while it sends them for this scan (they follow its "스캔 A·B 자동"), else the scan's meta
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0;
	bFromPhone = Now - PhoneMarkTime < 5.0 && (PhoneMarkScan.IsEmpty() || PhoneMarkScan == LoadedScanId);
	if (bFromPhone) { OutA = Frame.Point(PhoneMarkA); OutB = Frame.Point(PhoneMarkB); return true; }
	if (!LoadedMeta.bHasAB) return false;
	OutA = Frame.Point(LoadedMeta.A); OutB = Frame.Point(LoadedMeta.B);
	return FVector::Dist2D(OutA, OutB) > 5.0;
}

void APhoneTwinScanActor::HandleKeys()
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController(); if (!PC) return;
	if (SetupWidget.IsValid()) return;
	if (PC->WasInputKeyJustPressed(EKeys::F6)) { ShowSetup(false); return; }
	if (PC->WasInputKeyJustPressed(EKeys::One)) SetSource(EPhoneTwinSource::Phone);
	if (PC->WasInputKeyJustPressed(EKeys::Two)) SetSource(EPhoneTwinSource::Esp32);
	if (PC->WasInputKeyJustPressed(EKeys::C)) SetFollowTracker(!bFollowTracker);
	if (PC->WasInputKeyJustPressed(EKeys::H)) SetHideLevelGeometry(!bHideLevelGeometry);
	if (PC->WasInputKeyJustPressed(EKeys::N)) LoadNextScan();
	if (PC->WasInputKeyJustPressed(EKeys::G)) SyncNow();
	if (PC->WasInputKeyJustPressed(EKeys::M)) ShowMouse(!bMouse);
	if (PC->WasInputKeyJustPressed(EKeys::V)) CycleView();
	if (PC->WasInputKeyJustPressed(EKeys::LeftBracket)) SetPointSize(PointSize / 1.2f);
	if (PC->WasInputKeyJustPressed(EKeys::RightBracket)) SetPointSize(PointSize * 1.2f);
	if (PC->WasInputKeyJustPressed(EKeys::K)) SetLightUp(!bLightUp);
	if (PC->WasInputKeyJustPressed(EKeys::L)) SetLook((EPhoneTwinLook)(((uint8)Look + 1) % 4));
	if (PC->WasInputKeyJustPressed(EKeys::B)) bShowCollisions = !bShowCollisions;
	if (PC->WasInputKeyJustPressed(EKeys::P)) SetExhibition(!bExhibitionMode);
	if (PC->WasInputKeyJustPressed(EKeys::U) && bExhibitionMode)
	{
		bExhHud = !bExhHud;
		if (Hud.IsValid()) Hud->SetVisibility(bExhHud ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
	}
	if (PC->WasInputKeyJustPressed(EKeys::R) && bExhibitionMode) ExhShowReview(ExhPhase != EExhPhase::Review);
	if (PC->WasInputKeyJustPressed(EKeys::Seven)) MarkUwb(0);
	if (PC->WasInputKeyJustPressed(EKeys::Eight)) MarkUwb(1);
	if (PC->WasInputKeyJustPressed(EKeys::Nine)) MarkUwb(-1);
}

void APhoneTwinScanActor::SetLightUp(bool bOn)
{
	bLightUp = bOn;
	LightTimer = 1e9;   // next frame right away
	if (!bLightUp && StaticCloud) Cloud->SetPointCloud(StaticCloud);
	ApplyLook();
}

void APhoneTwinScanActor::SetLook(EPhoneTwinLook NewLook)
{
	Look = NewLook;
	LightTimer = 1e9;
	ApplyLook();
}

void APhoneTwinScanActor::StartTouchWave(FVector Where, float Amp)
{
	PhoneTwin::FTouchWave& W = Waves[WaveNext];
	W.At = FVector3f(Where); W.Start = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0; W.Amp = Amp;
	WaveNext = (WaveNext + 1) % 4;
	LastWaveTime = W.Start;
	LightTimer = 1e9;   // show it on the next light frame
	if (bTrace) UE_LOG(LogPhoneTwin, Log, TEXT("touch wave %.2f at %s"), Amp, *Where.ToString());
}

FString APhoneTwinScanActor::LookText() const
{
	switch (Look)
	{
	case EPhoneTwinLook::Memory: return TEXT("기억");
	case EPhoneTwinLook::Wave: return TEXT("물결");
	case EPhoneTwinLook::Starlight: return TEXT("별빛");
	default: return TEXT("예전 빛");
	}
}

void APhoneTwinScanActor::TickLight(float DeltaSeconds)
{
	// the sharp area follows the audience and fades in / out over a second when tracking starts or stops
	if (bTracking) RevealCenter = TrackerPos;
	Reveal = FMath::FInterpConstantTo(Reveal, bTracking ? 1.f : 0.f, DeltaSeconds, 1.f);
	if (Trail.IsValid()) Trail->Update(DeltaSeconds, FVector2f(RevealCenter.X, RevealCenter.Y), RevealRadius, TrailSeconds, bTracking);
	if (UsingShaderLook()) { TrailUploadTimer += DeltaSeconds; TickShaderLook(); return; }
	if (UsingExhPoints()) return;   // the exhibition's point material draws the scan as loaded
	if (!bLightUp || !LightBase.IsValid() || bLightPending || LightBuffers.Num() < 2) return;
	if ((LightTimer += DeltaSeconds) < 1.0 / LightRateHz) return;
	LightTimer = 0;

	PhoneTwin::FGlowParams P;
	P.LitRadius = LitRadius; P.FadeRadius = FadeRadius; P.NearBrightness = NearBrightness; P.FarBrightness = FarBrightness;
	P.IdleBrightness = IdleBrightness; P.NearWhite = NearWhite; P.Twinkle = Twinkle; P.Reveal = Reveal; P.MaxPoints = LightMaxPoints;
	ULidarPointCloud* Target = LightBuffers[LightNext];
	const int32 Buffer = LightNext; const uint32 Gen = LightGen;
	const FVector3f Center(RevealCenter); const double Time = GetWorld()->GetTimeSeconds();
	TSharedPtr<const TArray<FLidarPointCloudPoint>> Base = LightBase;
	TSharedRef<FThreadSafeBool> Working = LightWorking;
	TWeakObjectPtr<APhoneTwinScanActor> Weak(this);
	// immersive look = the web's shader; the worker gets its own copy of the trail so the game thread keeps updating this one
	const bool bImmersive = Look != EPhoneTwinLook::Classic;
	PhoneTwin::FImmersiveParams I;
	I.Mode = Look == EPhoneTwinLook::Memory ? 0 : Look == EPhoneTwinLook::Wave ? 1 : 2;
	I.RadiusCm = RevealRadius; I.ScatterM = Scatter; I.Reveal = Reveal; I.Gain = DensityGain; I.FloorZ = (float)FloorZ; I.WaveSpeed = WaveSpeed;
	for (int32 k = 0; k < 4; k++) I.Waves[k] = Waves[k];
	if (bImmersive && Trail.IsValid() && TrailSeconds > 0) I.Memory = MakeShared<PhoneTwin::FTrailMemory>(*Trail);
	I.MaxPoints = LightMaxPoints;
	bLightPending = true; *Working = true;
	// build the frame and its octree off the game thread into the cloud that is not on screen
	Async(EAsyncExecution::ThreadPool, [Weak, Target, Base, P, I, bImmersive, Center, Time, Buffer, Gen, Working]()
	{
		const double T0 = FPlatformTime::Seconds();
		TArray<FLidarPointCloudPoint> Out;
		if (bImmersive) PhoneTwin::BuildImmersive(*Base, I, Center, Time, Out);
		else PhoneTwin::BuildGlow(*Base, P, Center, Time, Out);
		const double T1 = FPlatformTime::Seconds();
		const bool bOk = Out.Num() > 0 && Target->SetData(Out);
		const float Ms = (float)((FPlatformTime::Seconds() - T0) * 1000.0), BuildMs = (float)((T1 - T0) * 1000.0); const int32 Num = Out.Num();
		*Working = false;
		AsyncTask(ENamedThreads::GameThread, [Weak, Buffer, Gen, bOk, Ms, BuildMs, Num]() { if (APhoneTwinScanActor* A = Weak.Get()) { A->LightBuildMs = BuildMs; A->OnLightBuilt(bOk ? Buffer : -1, Gen, Ms, Num); } });
	});
}

void APhoneTwinScanActor::TickShaderLook()
{
	// the same inputs BuildImmersive / BuildGlow got, as material parameters (actor frame, cm); see PhoneTwinMaterial.cpp
	const double Now = GetWorld()->GetTimeSeconds();
	const FTransform& T = Cloud->GetComponentTransform();
	const FVector O = T.GetLocation();
	LookMID->SetVectorParameterValue(TEXT("PT_Org"), FLinearColor(O.X, O.Y, O.Z, FMath::DegreesToRadians(T.Rotator().Yaw)));
	const int32 Mode = !bLightUp ? 4 : Look == EPhoneTwinLook::Classic ? 3 : Look == EPhoneTwinLook::Memory ? 0 : Look == EPhoneTwinLook::Wave ? 1 : 2;
	LookMID->SetVectorParameterValue(TEXT("PT_A"), FLinearColor(RevealCenter.X, RevealCenter.Y, Reveal, RevealRadius));
	LookMID->SetVectorParameterValue(TEXT("PT_B"), FLinearColor(Scatter, DensityGain, FloorZ, FMath::Fmod(Now, 10000.0)));
	LookMID->SetVectorParameterValue(TEXT("PT_C"), FLinearColor(Mode, WaveSpeed, 0, 0));
	static const FName WName[4] = { TEXT("PT_W0"), TEXT("PT_W1"), TEXT("PT_W2"), TEXT("PT_W3") };
	FLinearColor Amps(0, 0, 0, 0);
	for (int32 k = 0; k < 4; k++)
	{
		const PhoneTwin::FTouchWave& W = Waves[k];
		const double Age = Now - W.Start;
		const bool bOn = W.Amp > 0 && Age >= 0 && Age <= 14.0;
		LookMID->SetVectorParameterValue(WName[k], FLinearColor(W.At.X, W.At.Y, W.At.Z, bOn ? (float)Age : -1.f));
		Amps.Component(k) = bOn ? W.Amp : 0.f;
	}
	LookMID->SetVectorParameterValue(TEXT("PT_WA"), Amps);
	LookMID->SetVectorParameterValue(TEXT("PT_G1"), FLinearColor(LitRadius, FadeRadius, NearBrightness, FarBrightness));
	LookMID->SetVectorParameterValue(TEXT("PT_G2"), FLinearColor(IdleBrightness, NearWhite, Twinkle, 0));
	if (Trail.IsValid()) LookMID->SetVectorParameterValue(TEXT("PT_Mem"), FLinearColor(Trail->Min.X, Trail->Min.Y, Trail->Extent.X, Trail->Extent.Y));

	// the trail memory (128x128, 64 KB) at 30 Hz; it changes slowly
	if (!TrailTex || !Trail.IsValid() || TrailUploadTimer < 1.0 / 30.0) return;
	TrailUploadTimer = 0;
	const int32 N = PhoneTwin::FTrailMemory::Size;
	const bool bMem = TrailSeconds > 0 && Mode <= 2 && Trail->V.Num() == N * N;
	uint8* Data = (uint8*)FMemory::Malloc(N * N * 4);
	for (int32 i = 0; i < N * N; i++)
	{
		const uint8 V = bMem ? (uint8)FMath::RoundToInt(FMath::Clamp(Trail->V[i], 0.f, 1.f) * 255.f) : 0;
		Data[i * 4] = V; Data[i * 4 + 1] = V; Data[i * 4 + 2] = V; Data[i * 4 + 3] = 255;
	}
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, N, N);
	TrailTex->UpdateTextureRegions(0, 1, Region, N * 4, 4, Data, [](uint8* D, const FUpdateTextureRegion2D* R) { FMemory::Free(D); delete R; });
}

void APhoneTwinScanActor::OnLightBuilt(int32 Buffer, uint32 Gen, float Ms, int32 Num)
{
	bLightPending = false;
	LightMs = Ms;
	const double Now = FPlatformTime::Seconds();
	if (Now - LightLogTime > 10.0) { LightLogTime = Now; UE_LOG(LogPhoneTwin, Log, TEXT("light frame: %d points, %.1f ms (colours %.1f ms) (reveal %.2f) · game %.1f fps"), Num, Ms, LightBuildMs, Reveal, 1.0 / FMath::Max(1e-4, FApp::GetDeltaTime())); }
	if (Buffer < 0 || Gen != LightGen || !bLightUp || !LightBuffers.IsValidIndex(Buffer) || UsingExhPoints()) return;
	Cloud->SetPointCloud(LightBuffers[Buffer]);
	ApplyLook();
	LightNext = 1 - Buffer;
}

void APhoneTwinScanActor::SetPointSize(float NewSize)
{
	PointSize = FMath::Clamp(NewSize, .05f, 20.f);
	const bool bSmall = bLightUp && Look != EPhoneTwinLook::Classic;   // the web draws fine grains with dark gaps between them
	const float Size = PointSize * (UsingExhPoints() ? ExhPointK() / PointSize * 2.f * FMath::Max(ExhDustPointCm, ExhBarePointCm) : bSmall ? ImmersivePointScale : 1.f);
	if (Cloud && Cloud->PointSize != Size) { Cloud->PointSize = Size; Cloud->MarkRenderStateDirty(); }
	const float FillSize = Size * 2.f;   // its points lie closer, so the renderer's own sprites are smaller
	if (ExhFillCloud && ExhFillCloud->PointSize != FillSize) { ExhFillCloud->PointSize = FillSize; ExhFillCloud->MarkRenderStateDirty(); }
}

void APhoneTwinScanActor::UpdateOverview(float DeltaSeconds)
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController(); if (!PC) return;
	// the level's game mode possesses its character after BeginPlay and takes the view: take it back
	const bool bBlendingHere = PC->PlayerCameraManager && PC->PlayerCameraManager->PendingViewTarget.Target == this;
	if (View != EPhoneTwinView::Player && PC->GetViewTarget() != this && !bBlendingHere) PC->SetViewTarget(this);
	if (View != EPhoneTwinView::Overview) return;

	if (PC->IsInputKeyDown(EKeys::Q)) OverviewYaw -= 70.f * DeltaSeconds;
	if (PC->IsInputKeyDown(EKeys::E)) OverviewYaw += 70.f * DeltaSeconds;
	if (PC->IsInputKeyDown(EKeys::Z) || PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)) OverviewDistance /= PC->IsInputKeyDown(EKeys::Z) ? FMath::Pow(1.8f, DeltaSeconds) : 1.1f;
	if (PC->IsInputKeyDown(EKeys::X) || PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)) OverviewDistance *= PC->IsInputKeyDown(EKeys::X) ? FMath::Pow(1.8f, DeltaSeconds) : 1.1f;
	OverviewDistance = FMath::Clamp(OverviewDistance, .3f, 6.f);

	// frame the whole scan: look at its centre from OverviewPitch above, far enough for its largest side to fit
	const FVector Size = ScanBounds.GetSize();
	const double Span = FMath::Max3(Size.X, Size.Y, 300.0);
	const FRotator Rot(-OverviewPitch, OverviewYaw, 0);
	const FVector Want = ScanBounds.GetCenter() - Rot.Vector() * Span * OverviewDistance;
	const FTransform& T = GetActorTransform();
	const FVector Cur = T.InverseTransformPosition(OverviewCamera->GetComponentLocation());
	const FVector Loc = Cur.Equals(FVector::ZeroVector) ? Want : FMath::VInterpTo(Cur, Want, DeltaSeconds, 6.f);
	OverviewCamera->SetWorldLocationAndRotation(T.TransformPosition(Loc), T.TransformRotation((ScanBounds.GetCenter() - Loc).Rotation().Quaternion()));
}

void APhoneTwinScanActor::SetView(EPhoneTwinView NewView)
{
	View = NewView;
	bFollowTracker = View == EPhoneTwinView::Tracker;
	TrackerCamera->SetActive(View == EPhoneTwinView::Tracker);
	OverviewCamera->SetActive(View == EPhoneTwinView::Overview);
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr; if (!PC) return;
	AActor* Target = View == EPhoneTwinView::Player ? (AActor*)PC->GetPawn() : (AActor*)this;
	if (Target) PC->SetViewTargetWithBlend(Target, .35f);
}

void APhoneTwinScanActor::CycleView()
{
	SetView(View == EPhoneTwinView::Overview ? EPhoneTwinView::Tracker : View == EPhoneTwinView::Tracker ? EPhoneTwinView::Player : EPhoneTwinView::Overview);
}

// ------------------------------------------------------------------------------------------------ switches
void APhoneTwinScanActor::SetSource(EPhoneTwinSource NewSource)
{
	if (Source == NewSource) return;
	// stop the device that is no longer driven
	const bool bOld = bTracking; bTracking = false; Intensity = 0; bContact = false; SendHaptics(); bTracking = bOld;
	Source = NewSource;
	UE_LOG(LogPhoneTwin, Log, TEXT("source -> %s"), *SourceText(Source));
}
void APhoneTwinScanActor::ToggleSource() { SetSource(Source == EPhoneTwinSource::Phone ? EPhoneTwinSource::Esp32 : EPhoneTwinSource::Phone); }

void APhoneTwinScanActor::SetFollowTracker(bool bFollow)
{
	SetView(bFollow ? EPhoneTwinView::Tracker : StartView == EPhoneTwinView::Tracker ? EPhoneTwinView::Overview : StartView);
}

void APhoneTwinScanActor::SetHideLevelGeometry(bool bHide)
{
	bHideLevelGeometry = bHide;
	for (TWeakObjectPtr<AActor>& A : HiddenActors) if (A.IsValid()) A->SetActorHiddenInGame(false);
	HiddenActors.Reset();
	for (TWeakObjectPtr<AActor>& A : DisabledVolumes) if (APostProcessVolume* V = Cast<APostProcessVolume>(A.Get())) V->bEnabled = true;
	DisabledVolumes.Reset();
	if (bHide) HideOthers();
}

void APhoneTwinScanActor::HideOthers()
{
	// everything but the scan: meshes, sky, fog, lights, the level's character (also ones spawned after Play started)
	if (!GetWorld()) return;
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		AActor* A = *It;
		if (A == this) continue;
		if (APostProcessVolume* V = Cast<APostProcessVolume>(A)) { if (V->bEnabled) { V->bEnabled = false; DisabledVolumes.Add(V); } continue; }
		if (A->IsHidden()) continue;
		A->SetActorHiddenInGame(true); HiddenActors.Add(A);
	}
}

void APhoneTwinScanActor::ApplyLook()
{
	// points as light on a dark background: emissive gain above 1 + bloom, fixed exposure so the darkness does not get brightened
	SetPointSize(PointSize);
	if (Cloud) { Cloud->Gain = FVector4(1, 1, 1, !bLightUp ? 1.f : Look == EPhoneTwinLook::Classic ? LightGain : ImmersiveGain); Cloud->ApplyRenderingParameters(); }
	for (UCameraComponent* C : {TrackerCamera.Get(), OverviewCamera.Get()})
	{
		if (!C) continue;
		FPostProcessSettings& S = C->PostProcessSettings; C->PostProcessBlendWeight = 1;
		S.bOverride_AutoExposureMethod = true; S.AutoExposureMethod = AEM_Manual;
		S.bOverride_AutoExposureApplyPhysicalCameraExposure = true; S.AutoExposureApplyPhysicalCameraExposure = false;
		S.bOverride_AutoExposureBias = true; S.AutoExposureBias = 0;
		S.bOverride_BloomIntensity = true; S.BloomIntensity = BloomIntensity;
		S.bOverride_BloomThreshold = true; S.BloomThreshold = .9f;
		S.bOverride_VignetteIntensity = true; S.VignetteIntensity = .55f;
	}
	ExhApplyPostProcess();
}

void APhoneTwinScanActor::ShowMouse(bool bShow)
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController(); if (!PC) return;
	bMouse = bShow; PC->SetShowMouseCursor(bShow);
	if (bShow) { FInputModeGameAndUI M; M.SetHideCursorDuringCapture(false); PC->SetInputMode(M); }
	else PC->SetInputMode(FInputModeGameOnly());
}

void APhoneTwinScanActor::SyncNow() { SyncTimer = 0; FPhoneTwinSync::Get().Run(); }

void APhoneTwinScanActor::OnSynced(bool bNewFiles, const FString& Status)
{
	SyncTimer = 0;
	if (bNewFiles && ScanId.IsEmpty()) LoadScan(FString());   // follow the newest scan
}

FTransform APhoneTwinScanActor::GetTrackerTransform() const { return FTransform(TrackerRot, TrackerPos) * GetActorTransform(); }

FString APhoneTwinScanActor::SourceText(EPhoneTwinSource S) const { return S == EPhoneTwinSource::Phone ? TEXT("휴대폰") : TEXT("UWB 태그"); }

FString APhoneTwinScanActor::HudText() const
{
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0;
	auto Link = [&](const FLink& L, bool bValid, const TCHAR* Name) {
		if (L.Packets == 0) return FString::Printf(TEXT("%s: 신호 없음 (UDP %d)"), Name, ListenPort);
		const double Age = Now - L.LastTime;
		return FString::Printf(TEXT("%s: %s · %s · %.0f ms 전%s"), Name, *L.Address, Age < LinkTimeout(L) ? (bValid ? TEXT("추적 중") : TEXT("정렬/추적 대기")) : TEXT("끊김"),
			Age * 1000.0, Age > 5 ? TEXT(" (오래됨)") : TEXT(""));
	};
	FString S = FString::Printf(TEXT("입력: %s\n%s\n%s"), *InputText(), *Link(Phone, PhonePose.bValid, TEXT("휴대폰")), *Link(Esp, EspPose.bValid, bEspFromOsc ? TEXT("UWB 태그 (Pi OSC)") : TEXT("UWB 태그")));
	if (Esp.Packets == 0 && UwbSocket) S += FString::Printf(TEXT(" · OSC %d %s 대기"), UwbOscPort, *UwbOscAddress);
	if (Esp.Packets == 0 && UwbRoute == EPhoneTwinUwbRoute::TouchDesigner) S += FString::Printf(TEXT(" · TouchDesigner 경유 대기 (TD의 uwb_in :%d → 언리얼 :%d)"), UwbOscPort, TdInPort);
	if (TdSocket) S += FString::Printf(TEXT("\nTouchDesigner → 언리얼 :%d · %s"), TdInPort, Now - TdLastTime < 1.5 ? *FString::Printf(TEXT("수신 중 %.0f/s%s"), TdRate, TdTagRate > 0 ? *FString::Printf(TEXT(" · UWB %.0f Hz"), TdTagRate) : TEXT("")) : TEXT("신호 없음"));
	if (UwbRoute == EPhoneTwinUwbRoute::Direct && Now - TdTagTime < 2.0) S += TEXT("\n⚠ TouchDesigner도 UWB를 받아 넘기고 있습니다 — 시작 화면에서 'TouchDesigner 경유'를 고르거나 TD의 Uwbin을 끄세요");
	if (bPhoneStandIn) S += TEXT("\n⚑ UWB 신호 없음 → 휴대폰 위치로 대체 중");
	if (bExhibitionMode) S += TEXT("\n전시 모드: ") + ExhStatus;
	if (bEspFromOsc && UwbAnchors > 0) S += FString::Printf(TEXT(" · 앵커 %d개 · 오차 %.0f cm"), UwbAnchors, UwbResidual * 100.0);
	if (Now - EspAckTime < 1.5) S += TEXT(" · 진동 응답 OK");
	if (bEspFromOsc)
	{
		// Apeficiation's gateway sends only /tag/position (no quality, no heading) in its corner frame
		const bool bUpstream = Now - UwbQualityTime > 3.0;
		S += FString::Printf(TEXT("\n  UWB 원 좌표 (%.2f, %.2f, %.2f) m%s"), UwbRaw.X, UwbRaw.Y, UwbRaw.Z, bUpstream ? TEXT(" · Apeficiation 게이트웨이 형식") : TEXT(""));
		if (!UwbMarkStatus.IsEmpty()) S += TEXT("\n  ") + UwbMarkStatus;
		else if (bUpstream && !UwbMarks.bValid) S += TEXT("\n  ⚠ 스캔과 좌표 맞추기: 태그를 바닥 A 위에 두고 7, B 위에 두고 8");
	}
	if (!RelayStatus.IsEmpty())
	{
		TArray<double> R = RelayRtt; R.Sort();
		S += TEXT("\n릴레이: ") + RelayStatus;
		if (!RelayPeers.IsEmpty()) S += TEXT(" · ") + RelayPeers;
		if (R.Num()) S += FString::Printf(TEXT(" · 왕복 %.0f ms"), R[R.Num() / 2]);
	}
	if (!IsSourceAlive(Source))
	{
		// the other device is moving while this one is silent: say which key to press
		const EPhoneTwinSource Other = Source == EPhoneTwinSource::Phone ? EPhoneTwinSource::Esp32 : EPhoneTwinSource::Phone;
		if (IsSourceAlive(Other)) S += FString::Printf(TEXT("\n⚠ 신호는 %s에서 오고 있습니다 — [%d]을 누르세요"), *SourceText(Other), Other == EPhoneTwinSource::Phone ? 1 : 2);
	}
	if (!IsStarted()) S += TEXT("\n대기 중 — 휴대폰에서 '걷기 테스트 시작'을 누르면 진동·소리가 시작됩니다");
	else if (!bTracking) S += TEXT("\n추적 대기 중 — 선택한 장치에서 신호가 오면 시작합니다");
	else if (DistanceCm < 0) S += FString::Printf(TEXT("\n범위 밖 (사물 %.0f cm · 표면 %.0f cm 이내에 반응)"), ObjectReactRange, ReactRange);
	else S += FString::Printf(TEXT("\n%s %s  %.1f cm  · 세기 %d%%"), bContact ? TEXT("▶ 접촉") : TEXT("근접"), *ObjectName, DistanceCm, FMath::RoundToInt(Intensity * 100));
	if (!SoundNow.IsEmpty()) S += TEXT("\n♪ ") + SoundNow;
	S += FString::Printf(TEXT("\n스캔: %s"), *ScanStatus);
	if (!CollisionStatus.IsEmpty()) S += TEXT("\n콜리전: ") + CollisionStatus;
	if (!bLightUp) S += TEXT("\n점구름: 원본 색 [K]");
	else if (Look == EPhoneTwinLook::Classic) S += FString::Printf(TEXT("\n점구름: 예전 빛 · 관객 %.0f cm 안이 가장 밝고 %.0f cm 밖은 어둡게 [K 끄기 · L 모양]"), LitRadius, FadeRadius);
	else
	{
		S += FString::Printf(TEXT("\n점구름: 몰입 보기 '%s' · 반경 %.1f m · 흔적 %.0f초 [K 끄기 · L 모양]"), *LookText(), RevealRadius / 100.f, TrailSeconds);
		if (Look == EPhoneTwinLook::Wave && Now - LastWaveTime < 3.0) S += FString::Printf(TEXT(" · ✦ %s 물결"), *LastWaveName);
	}
	if (bLightUp) S += UsingShaderLook() ? FString(TEXT(" · GPU")) : FString::Printf(TEXT(" · CPU %.0f ms"), LightMs);
	if (bHideLevelGeometry) S += TEXT(" · 점구름만 [H]");
	{
		FVector MA, MB; bool bPhoneMarks = false;
		if (MarksAB(MA, MB, bPhoneMarks))
			S += FString::Printf(TEXT("\nA·B (%s): A 초록 · B 파랑 · 화살표 A→B = 앞(+X) · 간격 %.2f m"), bPhoneMarks ? TEXT("휴대폰") : TEXT("스캔 파일"), FVector::Dist2D(MA, MB) / 100.0);
	}
	S += FString::Printf(TEXT("\n보기: %s · 점 크기 %.2f%s"), View == EPhoneTwinView::Overview ? TEXT("전체 (멀리서)") : View == EPhoneTwinView::Tracker ? TEXT("장치 시점") : TEXT("레벨 캐릭터"),
		PointSize, bSendOsc ? *FString::Printf(TEXT(" · OSC → %s:%d"), *OscAddress, OscPort) : TEXT(""));
	if (!PhoneScanId.IsEmpty() && !LoadedScanId.IsEmpty() && PhoneScanId != LoadedScanId && Now - Phone.LastTime < 2)
		S += FString::Printf(TEXT("\n⚠ 휴대폰은 다른 스캔(%s)을 쓰고 있습니다"), *PhoneScanId);
	S += TEXT("\nGitHub: ") + FPhoneTwinSync::Get().GetStatus();
	return S;
}

// ------------------------------------------------------------------------------------------------ scans
FString APhoneTwinScanActor::EditorScan() const
{
	FString Id;
	if (!FFileHelper::LoadFileToString(Id, *(UPhoneTwinSettings::ScanDir() / TEXT("collisions/last_saved.txt")))) return FString();
	Id.TrimStartAndEndInline();
	const TArray<FPhoneTwinLocalScan> L = FPhoneTwinSync::LocalScans();
	return L.ContainsByPredicate([&Id](const FPhoneTwinLocalScan& S) { return S.Id == Id; }) ? Id : FString();
}

void APhoneTwinScanActor::LoadNextScan()
{
	const TArray<FPhoneTwinLocalScan> L = FPhoneTwinSync::LocalScans();
	if (L.Num() == 0) { ScanStatus = TEXT("ARKO_PROJECT/PhoneTwinScans 에 스캔이 없습니다"); return; }
	int32 i = L.IndexOfByPredicate([this](const FPhoneTwinLocalScan& S) { return S.Id == LoadedScanId; });
	ScanId = L[(i + 1) % L.Num()].Id;
	LoadScan(ScanId);
}

void APhoneTwinScanActor::LoadScan(const FString& Id)
{
	if (bLoading) return;
	const TArray<FPhoneTwinLocalScan> L = FPhoneTwinSync::LocalScans();
	const FPhoneTwinLocalScan* Scan = Id.IsEmpty() ? (L.Num() ? &L[0] : nullptr) : L.FindByPredicate([&Id](const FPhoneTwinLocalScan& S) { return S.Id == Id; });
	if (!Scan) { ScanStatus = Id.IsEmpty() ? TEXT("ARKO_PROJECT/PhoneTwinScans 에 스캔이 없습니다 (GitHub 동기화 대기)") : FString::Printf(TEXT("%s 없음"), *Id); return; }
	if (Scan->Id == LoadedScanId) return;
	bLoading = true; ScanStatus = FString::Printf(TEXT("불러오는 중: %s"), *Scan->Id);

	TWeakObjectPtr<APhoneTwinScanActor> Weak(this);
	const FPhoneTwinLocalScan Copy = *Scan;
	Async(EAsyncExecution::ThreadPool, [Weak, Copy]()
	{
		// parse, convert and index off the game thread
		TSharedPtr<FPhoneTwinLoaded> R = MakeShared<FPhoneTwinLoaded>();
		TArray<FVector3f> S; TArray<FColor> C;
		PhoneTwin::LoadPly(Copy.PlyPath, S, C, R->Error);
		FString J; if (!Copy.MetaPath.IsEmpty() && FFileHelper::LoadFileToString(J, *Copy.MetaPath)) PhoneTwin::ParseMeta(J, R->Meta);
		R->Frame = PhoneTwin::FScanFrame::FromMeta(R->Meta);
		TArray<FVector> UE;
		PhoneTwin::ToCloudPoints(S, C, R->Frame, R->Points, &UE);
		R->Grid.Build(UE, 3.0);
		R->Bounds = RobustBounds(UE);
		R->FloorZ = R->Frame.bAligned ? 0.0 : PhoneTwin::EstimateFloorZ(UE);
		AsyncTask(ENamedThreads::GameThread, [Weak, Copy, R]() { if (APhoneTwinScanActor* A = Weak.Get()) A->ApplyScan(Copy.Id, R); });
	});
}

void APhoneTwinScanActor::ApplyScan(const FString& Id, TSharedPtr<FPhoneTwinLoaded> Data)
{
	bLoading = false;
	const FString& Error = Data->Error;
	if (Data->Points.Num() == 0) { ScanStatus = FString::Printf(TEXT("%s 읽기 실패: %s"), *Id, *Error); return; }
	Frame = Data->Frame; Grid = MoveTemp(Data->Grid); FloorZ = Data->FloorZ; PointCount = Data->Points.Num();
	const PhoneTwin::FScanMeta& Meta = Data->Meta;

	ULidarPointCloud* PC = ULidarPointCloud::CreateFromData(Data->Points, false);
	StaticCloud = PC;
	LightBase = MakeShared<TArray<FLidarPointCloudPoint>>(MoveTemp(Data->Points));   // light frames are made from these
	LightGen++; LightTimer = 1e9;
	Cloud->SetPointCloud(PC);
	if (LookMID && Cloud->GetMaterial(0) != LookMID) Cloud->SetMaterial(0, LookMID);
	if (bExhibitionMode) { ExhScanData = nullptr; ExhSetupCloudLook(); }   // the exhibition's point material (or the cloud hidden behind the solid shapes)
	Cloud->ScalingMethod = PointScaling;
	Cloud->SetPointShape(bRoundPoints ? ELidarPointCloudSpriteShape::Circle : ELidarPointCloudSpriteShape::Square);
	SetPointSize(PointSize);
	ApplyLook();
	if (Data->Bounds.IsValid) ScanBounds = Data->Bounds;
	{
		// the web's memRect (scan + 1 m around) and uGain (dense scans fainter so they do not pile up into a wall)
		const FVector Sz = ScanBounds.GetSize();
		Trail = MakeShared<PhoneTwin::FTrailMemory>();
		Trail->Reset(FVector2f(ScanBounds.Min.X - 100.0, ScanBounds.Min.Y - 100.0), FVector2f(Sz.X + 200.0, Sz.Y + 200.0));
		const double Area = FMath::Max(1.0, Sz.X * Sz.Y / 1e4);
		DensityGain = (float)FMath::Clamp(FMath::Sqrt(20000.0 / FMath::Max(1.0, PointCount / Area)), .45, 1.0);
		for (PhoneTwin::FTouchWave& W : Waves) W = PhoneTwin::FTouchWave();
	}

	LoadedMeta = Meta; LoadedScanId = Id;
	RebuildObjects();
	ScanStatus = FString::Printf(TEXT("%s · %s점 · 사물 %d%s%s"), *Id, *FText::AsNumber(PointCount).ToString(), Objects.Num(),
		Frame.bAligned ? TEXT(" · A·B 정렬") : TEXT(" · A·B 없음(스캔 원점 기준)"), Error.IsEmpty() ? TEXT("") : *(TEXT(" · 경고: ") + Error));
	UE_LOG(LogPhoneTwin, Log, TEXT("loaded %s"), *ScanStatus);
}

void APhoneTwinScanActor::RebuildObjects()
{
	// objects + their sounds. The collision file made in editor.html wins over the spheres of the scan's meta.
	for (FObjSound& Old : Sounds)
		for (UAudioComponent* A : {Old.Near, Old.Calm, Old.TouchComp})
			if (A && ObjectAudio.Remove(A) > 0) A->DestroyComponent();
	Sounds.Reset(); Objects.Reset(); UserSounds.Reset();

	const FString File = UPhoneTwinSettings::ScanDir() / TEXT("collisions") / (LoadedScanId + TEXT(".json"));
	CollisionStamp = IFileManager::Get().GetTimeStamp(*File);
	TArray<PhoneTwin::FScanObject> Shapes; FString Json;
	const bool bFile = FFileHelper::LoadFileToString(Json, *File) && PhoneTwin::ParseCollisions(Json, Shapes);
	int32 WithSound = 0;
	for (const PhoneTwin::FScanObject& O : bFile ? Shapes : LoadedMeta.Objects)
	{
		FObjectUE U;
		U.Id = O.Id; U.Label = O.Label; U.Name = O.Name.IsEmpty() ? O.Label : O.Name; U.C = Frame.Point(O.C); U.R = O.R * 100.0; U.bAi = O.bAi;
		U.CellR = O.Voxel * 50.0; U.Volume = O.Volume; U.bMuted = O.bMuted;
		U.Haptic = PhoneTwin::HapticFromName(O.Haptic); U.HapticRangeCm = O.HapticRange > 0 ? O.HapticRange * 100.0 : -1.0; U.HapticGain = O.HapticGain;
		U.FullCm = O.FullDistance < 0 ? -1.f : O.FullDistance * 100.f; U.MaxCm = O.MaxDistance < 0 ? -1.f : O.MaxDistance * 100.f;
		U.Cells.Reserve(O.Cells.Num());
		for (const FVector3f& C : O.Cells) U.Cells.Add(Frame.Point(C));
		USoundBase* Snd = LoadUserSound(O.NearSound, true);
		if (Snd || !O.TouchSound.IsEmpty()) WithSound++;
		if (!Snd) if (const TObjectPtr<USoundBase>* Found = ObjectSounds.Find(O.Label)) Snd = *Found;
		if (!Snd) if (const TObjectPtr<USoundBase>* Found = ObjectSounds.Find(O.Name)) Snd = *Found;
		if (!Snd) Snd = DefaultObjectSound;
		FObjSound S = MakeObjSound(O.Label, U.Name, U.C, Snd, O.TouchSound);
		S.Volume = O.Volume;
		Objects.Add(MoveTemp(U)); Sounds.Add(S);
	}
	CollisionStatus = bFile ? FString::Printf(TEXT("실제 형태 %d개 · 소리 지정 %d개 [B 보기]"), Objects.Num(), WithSound)
		: FString::Printf(TEXT("구 모양 %d개 (콜리전_편집기.bat을 실행하면 실제 형태가 만들어집니다)"), Objects.Num());
	UE_LOG(LogPhoneTwin, Log, TEXT("collisions of %s: %s"), *LoadedScanId, *CollisionStatus);
	if (bExhibitionMode) BuildExhibition();   // the solid objects follow the shapes (also when the editor saves while playing)
}

void APhoneTwinScanActor::TickCollisionFile(float DeltaSeconds)
{
	// the editor's Save reaches a running game within a second — and if it saved another scan, that scan opens
	if ((CollisionTimer += DeltaSeconds) < 1.0) return;
	CollisionTimer = 0;
	if (bFollowEditorScan && !bScanFromCmdLine)
	{
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*(UPhoneTwinSettings::ScanDir() / TEXT("collisions/last_saved.txt")));
		if (Stamp != EditorScanStamp)
		{
			EditorScanStamp = Stamp;
			const FString Id = EditorScan();
			if (!Id.IsEmpty() && Id != LoadedScanId)
			{
				UE_LOG(LogPhoneTwin, Log, TEXT("collision editor saved %s: switching to it"), *Id);
				ScanId = Id; LoadScan(Id);
				return;
			}
		}
	}
	if (LoadedScanId.IsEmpty()) return;
	if (bTrace && bEspFromOsc)
		UE_LOG(LogPhoneTwin, Log, TEXT("trace uwb raw (%.3f, %.3f, %.3f) m -> room (%.3f, %.3f, %.3f) m yaw %.0f%s, tracking %d"), UwbRaw.X, UwbRaw.Y, UwbRaw.Z,
			EspPose.X, EspPose.Y, EspPose.Z, EspPose.Yaw, UwbMarks.bValid ? TEXT(" (A·B marks)") : TEXT(""), bTracking ? 1 : 0);
	if (bTrace && bTracking)
		for (int32 i = 0; i < Objects.Num() && i < Sounds.Num(); i++)
			UE_LOG(LogPhoneTwin, Log, TEXT("trace %s: floor %.1f cm, hand %.1f cm, gain %.3f, near %s"), *Objects[i].Name, Objects[i].FloorD, Objects[i].HandD, Sounds[i].Gain,
				Sounds[i].Near && Sounds[i].Near != Sounds[i].Calm ? (Sounds[i].Near->IsPlaying() ? TEXT("file playing") : TEXT("file stopped")) : TEXT("calm"));
	const FString File = UPhoneTwinSettings::ScanDir() / TEXT("collisions") / (LoadedScanId + TEXT(".json"));
	if (IFileManager::Get().GetTimeStamp(*File) != CollisionStamp) RebuildObjects();
}
