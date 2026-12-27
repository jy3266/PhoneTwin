// Phone Twin v4 — the scanned space inside Unreal.
//  * shows the newest scan from <Project>/PhoneTwinScans (downloaded from GitHub) as a point cloud
//  * receives the phone pose (PTP1) and the ESP32 UWB+IMU pose (PTE1) on UDP 7777; a switch picks the source
//  * measures the distance from the tracked hand to the scanned surfaces / objects every frame
//  * sends vibration strength (PTH1) back to the ESP32 (4210) and the phone (4211), and plays per-object sounds
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PhoneTwinCore.h"
#include "LidarPointCloudShared.h"
#include "PhoneTwinCloud.h"
#include "PhoneTwinExhibition.h"
#include "PhoneTwinScanActor.generated.h"

class ULidarPointCloudComponent;
class UProceduralMeshComponent;
class UPointLightComponent;
class ULidarPointCloud;
class UPhoneTwinCalmWave;
class UPhoneTwinFileWave;
class UCameraComponent;
class UAudioComponent;
class USoundBase;
class UMaterialInstanceDynamic;
class UTexture2D;
class FSocket;
class SWidget;
class IWebSocket;
struct FPhoneTwinLoaded;
struct FPhoneTwinExhBuild;
bool PhoneTwinIsRoomShell(const FString& Name, const FString& Label);

UENUM(BlueprintType)
enum class EPhoneTwinSource : uint8
{
	Phone UMETA(DisplayName = "휴대폰 (ARCore)"),
	Esp32 UMETA(DisplayName = "UWB tag (Pi OSC / ESP32)")
};

UENUM(BlueprintType)
enum class EPhoneTwinLook : uint8
{
	Classic UMETA(DisplayName = "Glow (old)"),
	Memory UMETA(DisplayName = "Memory (web 기억)"),
	Wave UMETA(DisplayName = "Wave (web 물결)"),
	Starlight UMETA(DisplayName = "Starlight (web 별빛)")
};

UENUM(BlueprintType)
enum class EPhoneTwinView : uint8
{
	Overview UMETA(DisplayName = "전체 보기 (멀리서)"),
	Tracker UMETA(DisplayName = "장치 시점"),
	Player UMETA(DisplayName = "레벨 캐릭터")
};

/** How the UWB tag reaches Unreal: straight from the gateway, or through TouchDesigner (which shows the values and passes them on). */
UENUM(BlueprintType)
enum class EPhoneTwinUwbRoute : uint8
{
	Direct UMETA(DisplayName = "OSC direct (gateway -> Unreal, UwbOscPort)"),
	TouchDesigner UMETA(DisplayName = "Via TouchDesigner (gateway -> TD -> Unreal, TdInPort)")
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FPhoneTwinProximity, float, DistanceCm, float, Intensity01, int32, ObjectId, const FString&, ObjectName);

struct FPhoneTwinSetupValues;

UCLASS(Blueprintable, meta = (DisplayName = "Phone Twin Scan"))
class PHONETWINLINK_API APhoneTwinScanActor : public AActor
{
	GENERATED_BODY()
public:
	APhoneTwinScanActor();

	// ---------------------------------------------------------------- scan
	/** Scan to show (file name without .ply in <Project>/PhoneTwinScans). Empty = always the newest. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Scan")
	FString ScanId;

	/** Open the scan last saved in the collision editor (콜리전_편집기, collisions/last_saved.txt) instead of the newest,
	 *  and switch to whichever scan the editor saves while playing. Off, or -PhoneTwinScan=<id>, keeps ScanId. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Scan")
	bool bFollowEditorScan = true;

	/** Download new scans from GitHub at start and every SyncIntervalSeconds (Project Settings > Phone Twin). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Scan")
	bool bAutoSync = true;

	/** Point size. With Per Point scaling it follows each point's spacing (1 = touching neighbours); keys [ and ] change it while playing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Scan", meta = (ClampMin = "0.05"))
	float PointSize = 0.7f;

	/** Per Point keeps the most detail (edges of objects stay sharp); Per Node Adaptive fills gaps more but rounds shapes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Scan")
	ELidarPointCloudScalingMethod PointScaling = ELidarPointCloudScalingMethod::PerPoint;

	/** Round points instead of squares. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Scan")
	bool bRoundPoints = true;

	// ---------------------------------------------------------------- light (points brighten as the audience comes closer)
	/** The point cloud glows brighter around the audience and stays dim far away. Off = the plain scan colours. Key K. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light")
	bool bLightUp = true;

	/** Full brightness within this floor distance (cm) of the audience. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0"))
	float LitRadius = 120.f;

	/** Dim beyond this distance (cm); in between it fades. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "1"))
	float FadeRadius = 450.f;

	/** Brightness (0..1) near the audience, far away, and everywhere while nobody is tracked. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0", ClampMax = "1"))
	float NearBrightness = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0", ClampMax = "1"))
	float FarBrightness = .18f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0", ClampMax = "1"))
	float IdleBrightness = .35f;

	/** Near points also turn towards white light (0 = keep the scan colour). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0", ClampMax = "1"))
	float NearWhite = .35f;

	/** Dim points shimmer softly like faint lights (0 = steady). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0", ClampMax = "1"))
	float Twinkle = .2f;

	/** Emissive strength of the points: above 1 the bright points bloom (glow) on the dark background. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0.1", ClampMax = "20"))
	float LightGain = 2.5f;

	/** Glow around bright points (camera post process). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0", ClampMax = "8"))
	float BloomIntensity = 1.2f;

	/** Draw the light / immersive look in a GPU material on the scan as loaded: every frame, nothing rebuilt (smooth).
	 *  Off = the older way, rebuilding the whole cloud on the CPU a few times a second (LightRateHz, LightMaxPoints). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Light")
	bool bShaderLook = true;

	/** CPU look only: brightness updates per second (each one rebuilds the cloud on a worker thread). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Light", meta = (ClampMin = "2", ClampMax = "30"))
	float LightRateHz = 20.f;

	/** CPU look only: most points drawn while Light Up is on (larger scans are thinned evenly). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Light", meta = (ClampMin = "10000"))
	int32 LightMaxPoints = 500000;

	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetLightUp(bool bOn);

	// ---------------------------------------------------------------- immersive look (same as the web's 몰입 보기)
	/** How the lit point cloud looks. Wave/Memory/Starlight = the web page immersive.html (real colours around the audience,
	 *  far points drift as blue dust, a trail stays where the audience walked); Wave adds a gold wave from every collision touch.
	 *  Classic = the older glow. Key L cycles. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light")
	EPhoneTwinLook Look = EPhoneTwinLook::Wave;

	/** Immersive: real colours within this floor distance (cm) of the audience (web 드러나는 반경 1.6 m). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "20", ClampMax = "600"))
	float RevealRadius = 160.f;

	/** Immersive: how far the far points drift as dust, in metres (web 흩어짐 0.6). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0", ClampMax = "1.5"))
	float Scatter = .6f;

	/** Immersive: half-life (s) of the trail left where the audience walked, 0 = none (web 흔적 유지 8 s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0", ClampMax = "30"))
	float TrailSeconds = 8.f;

	/** Immersive: emissive strength (the Classic look uses Light Gain). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0.1", ClampMax = "20"))
	float ImmersiveGain = 1.3f;

	/** Immersive: points are drawn this much smaller than Point Size (the web's fine grains with dark gaps). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "0.1", ClampMax = "2"))
	float ImmersivePointScale = .55f;

	/** Wave look: speed of the touch wave (cm/s, web 1.8 m/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Light", meta = (ClampMin = "10"))
	float WaveSpeed = 55.f;

	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetLook(EPhoneTwinLook NewLook);
	/** Start a touch wave at a point (actor space, cm). Amp 1 = first touch, .55 = still touching. */
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void StartTouchWave(FVector Where, float Amp = 1.f);

	// ---------------------------------------------------------------- input switch
	/** Which device moves the hand in the scan: the phone (ARCore) or the ESP32 (UWB position + IMU rotation). Keys 1 / 2. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Input")
	EPhoneTwinSource Source = EPhoneTwinSource::Phone;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	int32 ListenPort = 7777;

	/** Receive the UWB tag position from the Raspberry Pi gateway as OSC (/tag/position x y z in cm, room frame R;
	 *  /tag/heading yaw deg; /tag/quality residual anchors valid). Counts as input [2]. See pi/phonetwin_gateway.py. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	bool bUwbOscInput = true;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input", meta = (EditCondition = "bUwbOscInput"))
	int32 UwbOscPort = 8000;

	/** OSC address of the tag position (the Apeficiation gateway and ours both use /tag/position). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input", meta = (EditCondition = "bUwbOscInput"))
	FString UwbOscAddress = TEXT("/tag/position");

	/** Unit of the OSC position: 0.01 = centimetres (default, as the gateway sends), 1 = metres. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input", meta = (EditCondition = "bUwbOscInput", ClampMin = "0.0001"))
	float UwbOscMetresPerUnit = 0.01f;

	/** Apeficiation's own pi_gateway.py sends its room corner frame, not the scan's. Keys 7 / 8 (or PhoneTwin.UwbMark A|B)
	 *  record where the tag is while it stands on the scan's floor marks A and B; from then on positions are turned into
	 *  the scan frame. Saved in <Project>/PhoneTwinScans/uwb_frame.json, 9 / "PhoneTwin.UwbMark clear" forgets it.
	 *  Turn this on if the tag moves mirrored (left and right swapped) after marking. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input", meta = (EditCondition = "bUwbOscInput"))
	bool bUwbMirror = false;

	/** Direct: Unreal listens for the gateway on UwbOscPort. Via TouchDesigner: TouchDesigner listens there (uwb_in), shows the
	 *  values and passes /tag/* on to Unreal's TdInPort; Unreal then does not open UwbOscPort. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	EPhoneTwinUwbRoute UwbRoute = EPhoneTwinUwbRoute::TouchDesigner;

	/** OSC from TouchDesigner (its /td/* output, shown in the exhibition overlay, and in the TD route the tag's /tag/*). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	bool bListenTouchDesigner = true;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input", meta = (EditCondition = "bListenTouchDesigner"))
	int32 TdInPort = 7001;

	/** While the UWB tag is the input but sends nothing, the phone's position moves the visitor instead (same packets as always). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Input")
	bool bUwbPhoneFallback = true;

	/** A tag without /tag/heading (Apeficiation) faces where it walks: the heading follows each move of at least this many cm. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input", meta = (EditCondition = "bUwbOscInput", ClampMin = "1"))
	float UwbHeadingStepCm = 15.f;

	/** ESP32 / UWB gateway address for vibration. Empty = learn it from its PTE1 or OSC packets (the Pi gateway answers PTH1 on 4210). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	FString EspAddress;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	int32 EspHapticPort = 4210;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	int32 PhoneHapticPort = 4211;

	/** Vibrate the ESP32 wristband even while the phone is the source. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	bool bAlwaysVibrateEsp = true;

	/** Vibrate the phone even while the ESP32 is the source. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	bool bAlwaysVibratePhone = false;

	/** While a phone is connected, nothing (vibration, sound, ESP32) runs until the phone's walking test is started. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Input")
	bool bRequirePhoneWalkStart = true;

	/** Also connect to the internet relay set in Project Settings > Phone Twin > Relay (both paths work at the same time). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input")
	bool bUseRelay = true;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input", meta = (ClampMin = "5", ClampMax = "120"))
	float SendRateHz = 30.f;

	/** A source counts as lost when no packet arrived for this long. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input", meta = (ClampMin = "0.1"))
	float SignalTimeout = .5f;

	/** The same over the internet relay, whose packets come in bursts (a short gap must not stop the audience). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Input", meta = (ClampMin = "0.1"))
	float RelaySignalTimeout = 1.5f;

	/** ESP32 room frame (R) -> scan: where R's origin is (cm), extra yaw (deg) and scale. Zero/0/1 when UWB anchor 0 is on floor mark A and anchor 1 is towards B. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|ESP32 Frame")
	FVector EspOrigin = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|ESP32 Frame")
	float EspYawOffset = 0.f;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|ESP32 Frame", meta = (ClampMin = "0.01"))
	float EspScale = 1.f;

	// ---------------------------------------------------------------- reaction
	/** Vibration starts at this distance (cm) and is strongest at ContactDistance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Reaction", meta = (ClampMin = "1"))
	float ReactRange = 8.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Reaction", meta = (ClampMin = "0"))
	float ContactDistance = 4.f;

	/** The hand feels a shape only when it is this close (cm): a clear vibration at once, full at ContactDistance.
	 *  Each shape may set its own (editor: 진동 시작 거리). Identification comes from the shape's vibration character. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Reaction", meta = (ClampMin = "5"))
	float ObjectReactRange = 8.f;

	/** Object sounds and the touch chime follow the hand (3D distance to the shape) instead of the audience's floor position:
	 *  they rise just before the hand reaches the object and the chime rings when it touches (ContactDistance). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound")
	bool bSoundsFromHand = true;

	/** Hand = tracked point + this many cm along its forward direction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Reaction")
	float ProbeOffset = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Reaction")
	bool bReactToSurfaces = true;

	/** Ignore scan points less than FloorMargin above the floor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Reaction")
	bool bIgnoreFloor = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Reaction")
	float FloorMargin = 10.f;

	// ---------------------------------------------------------------- sound
	/** Sound per object when the collision editor names none: key = AI label ("chair", "potted plant"…) or the placed object's name ("사물 1"). Looping sounds work best. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound")
	TMap<FString, TObjectPtr<USoundBase>> ObjectSounds;

	/** Used for objects without an entry in ObjectSounds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound")
	TObjectPtr<USoundBase> DefaultObjectSound;

	/** Built-in calm sounds made from each recognised object (cup = singing bowl, keyboard = soft rain …): a pad while coming closer, a chime on touch.
	 *  Used wherever ObjectSounds / TouchSounds give nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound", meta = (DisplayName = "Builtin Calm Sounds"))
	bool bBuiltinBeep = true;

	/** Sound played once when the audience touches an object: key = AI label or object name. Empty = the built-in chime. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound")
	TMap<FString, TObjectPtr<USoundBase>> TouchSounds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound")
	TObjectPtr<USoundBase> DefaultTouchSound;

	/** Touch = the hand touches the object (ContactDistance) or the audience stands within this floor distance (cm) of it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound", meta = (ClampMin = "0"))
	float TouchDistance = 35.f;

	/** While the touch lasts, ring again softly every this many seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound", meta = (ClampMin = "0.5"))
	float TouchRepeatSeconds = 4.f;

	/** Object sounds start at this distance (cm) and reach full volume at SoundFullDistance. A collision's own values from the editor win. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound")
	float SoundRange = 35.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound")
	float SoundFullDistance = 6.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound", meta = (ClampMin = "1"))
	int32 MaxSimultaneousSounds = 6;

	/** Optional looping sound for "close to any surface": volume follows the vibration strength. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound")
	TObjectPtr<USoundBase> SurfaceSound;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Sound", meta = (ClampMin = "0"))
	float MasterVolume = 1.f;

	// ---------------------------------------------------------------- OSC (TouchDesigner etc.)
	/** Send the audience position and the distance to every object as OSC (PROTOCOL.md §4) at SendRateHz. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|OSC")
	bool bSendOsc = true;

	/** OSC receiver (TouchDesigner). 127.0.0.1 = this PC. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|OSC")
	FString OscAddress = TEXT("127.0.0.1");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|OSC")
	int32 OscPort = 7000;

	/** Also publish the audience position to the relay (PTU1) so the web viewer can show it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|OSC", meta = (ClampMin = "1", ClampMax = "30"))
	float WebRateHz = 15.f;

	// ---------------------------------------------------------------- view
	/** View when Play starts: the whole scan from a distance, through the tracked device, or the level's own character. Key V cycles. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|View")
	EPhoneTwinView StartView = EPhoneTwinView::Overview;

	/** Overview camera: distance as a multiple of the scan size (mouse wheel / Z X while playing). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|View", meta = (ClampMin = "0.3", ClampMax = "6"))
	float OverviewDistance = 1.25f;

	/** Overview camera angle: looking down by this many degrees, and turned around the room (Q / E). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|View", meta = (ClampMin = "10", ClampMax = "89"))
	float OverviewPitch = 50.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|View")
	float OverviewYaw = -135.f;

	/** Look through the tracked device (key C). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|View")
	bool bFollowTracker = false;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|View")
	bool bShowHud = true;

	/** The packaged game opens with a start screen (input, scan, relay, OSC, ports, window) and nothing listens or connects
	 *  before [시작]. Also here in the editor when this is on. -PhoneTwinSetup / -NoPhoneTwinSetup force it; F6 opens it again. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|View")
	bool bSetupInEditor = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|View")
	bool bDrawDebug = true;

	/** Draw every collision shape, not only the one being approached (key B). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|View")
	bool bShowCollisions = false;

	/** Play shows only the point cloud: every other actor of the level (meshes, sky, fog, lights, characters) is hidden and
	 *  the background is dark (key H). Collision stays. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|View", meta = (DisplayName = "Point Cloud Only (hide level)"))
	bool bHideLevelGeometry = true;

	// ---------------------------------------------------------------- exhibition (전시 모드)
	/** Exhibition: a dark room with floating dust, the visitor drawn as a light that lights what is around it. The scan is shown
	 *  as a point cloud under grey dust (bExhPointCloud; off = every collision shape as a solid object under dust), its holes
	 *  filled with points on the shapes the objects' names predict; each shape keeps its own collision.
	 *  The hand coming close zooms the camera onto the object and sweeps the dust off; it settles back once the visitor moves on.
	 *  Thin lines with the distance in numbers join the visitor to the objects. After the visit: seconds spent, what was touched
	 *  and uncovered. Key P, console PhoneTwin.Exhibition, start screen, -PhoneTwinExhibition. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition")
	bool bExhibitionMode = false;

	/** The camera moves in on an object when the hand is this close to it (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "5"))
	float ExhZoomDistance = 45.f;

	/** Dust is swept off around the hand: this radius (cm) when the hand arrives, growing to ExhRevealRadius while it stays. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "2"))
	float ExhRevealStart = 14.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "2"))
	float ExhRevealRadius = 34.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.1"))
	float ExhRevealGrowSeconds = 2.5f;

	/** After the hand has left an object the dust waits this long, then settles back over ExhRefillSeconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhRefillDelay = 1.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.5"))
	float ExhRefillSeconds = 7.f;

	/** Lines with the distance are drawn to objects closer than this (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "20"))
	float ExhLineRange = 320.f;

	/** The visit ends (review) when the visitor has been lost this long, or at once when the phone stops its walking test. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.5"))
	float ExhEndSeconds = 3.f;

	/** The visitor's light (candela) and how far it reaches (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhLightIntensity = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "50"))
	float ExhLightRadius = 340.f;

	/** Dust motes floating in the air, and clinging to the objects (blown off by the hand). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "200000"))
	int32 ExhAirDust = 28000;

	UPROPERTY(EditAnywhere, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "200000"))
	int32 ExhSurfaceDust = 24000;

	/** Brightness of the air dust far from the light, and near it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhDustBrightness = .05f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhDustLitGain = 1.2f;

	/** Smoothing steps of the object shapes (0 = the voxel steps stay visible). */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "8"))
	int32 ExhSmoothSteps = 3;

	/** Shapes that look like the object: the name decides the kind (침대/장롱/화장대/책 = box with its details, 사진/표창장/달력/
	 *  거울/문 = thin panel, 휴지통/휴지/병 = turned shape, anything else = its scan points as a surface) and the scan points fit
	 *  it. Off = every object is the smoothed blob of its collision cells. Console PhoneTwin.ExhShapes 0|1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition")
	bool bExhFittedShapes = true;

	/** Review camera: degrees per second around the room. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition")
	float ExhOrbitDegPerSec = 4.f;

	/** The exhibition draws the scan as a point cloud (as the web's 몰입 보기 does): every point under grey dust, the scan's own
	 *  colours where the visitor's hand sweeps it off. The objects' shapes (from their names) stay as invisible collision and
	 *  fill the holes of the scan with points. Off = the solid shapes of December 2026. Console PhoneTwin.ExhPoints 0|1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition")
	bool bExhPointCloud = true;

	/** Holes of the scan filled with points: on each object's predicted shape where the scan saw nothing (its back, its underside,
	 *  a mirror's glass) and in the floor. 0 off, 1 on, 2 on with the made points lit white to check them. Console PhoneTwin.ExhFill. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "2"))
	int32 ExhFillMode = 1;

	/** Size of all exhibition points at once (the keys [ ] change it too, through Point Size). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.1", ClampMax = "3"))
	float ExhPointScale = 1.f;

	/** Radius of a point in cm, under dust and bare. On the objects points are .6 to .9 cm apart (dense, so they close into surfaces), on walls and floor 1.5. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.1", ClampMax = "5"))
	float ExhDustPointCm = .55f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.1", ClampMax = "5"))
	float ExhBarePointCm = .62f;

	/** Points are drawn as clusters of square grains of this size (cm): smaller = finer, like dust; larger = like tiles. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.05", ClampMax = "3"))
	float ExhGrainCm = .2f;

	/** How much shapes are drawn: shade per face (0..1) and the brightness of the edges (0 = none). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "1"))
	float ExhFormShade = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "4"))
	float ExhFormEdges = 1.f;

	/** At full interaction the object in the hand stays lit and the room around it steps back into the dark (0 = all alike). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "1"))
	float ExhFocusLight = 1.f;

	/** Depth shading: edges and folds get darker, so the shapes read (0 = off). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhDepthShade = 90.f;

	/** Full interaction: the hand stays at an object this long and the colours glow, the dust comes off this far around the
	 *  hand, squares in the object's colours come loose and drift, and only the object is in focus. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.5"))
	float ExhFullSeconds = 4.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "10", ClampMax = "300"))
	float ExhFullRadius = 120.f;

	/** At full interaction: extra glow, saturation, contrast, and how far lights turn warm and shadows teal (0 = the scan's own colours). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhFullGlow = .8f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "3"))
	float ExhFullSaturation = .6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "2"))
	float ExhFullContrast = .12f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "1"))
	float ExhFullTone = .75f;

	/** The loose squares: how many over the whole room, how far they drift (cm), their size and brightness. */
	UPROPERTY(EditAnywhere, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "200000"))
	int32 ExhBits = 120000;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhBitsDrift = 75.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhBitsSize = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhBitsGain = 1.8f;

	/** Dreaminess at full interaction (0..1): most points go dark and a few shine, points drift off the surfaces, the dusty room sinks away. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "1"))
	float ExhDream = 1.f;

	/** The shining points: share of all points, brightness; and how far (cm) points drift off the surfaces. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "0.3"))
	float ExhShineShare = .01f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhShineGain = 7.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "80"))
	float ExhScatterCm = 6.f;

	/** Focus blur at full interaction as a camera f-stop: smaller = softer in front and behind (0 = everything sharp, always). Real
	 *  lenses end near 1; .4 melts what is half a metre off the object. Less of it while a touch begins and on the whole room. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "22"))
	float ExhFocusStop = .6f;

	/** Brightness of the dust on the points far from the visitor's light, and how much the light brightens it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhPointDust = .24f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhPointDustLit = .3f;

	/** Strength of the scan's colours where the dust is off (above 1 they glow), and their gamma (1 = as the web draws them). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhPointGain = 1.35f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.3", ClampMax = "3"))
	float ExhPointGamma = 1.f;

	/** A thin white light along the edge of the swept area. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhEdgeGlow = .6f;

	/** Dusty points stir by this many cm (the bare ones keep still). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0", ClampMax = "5"))
	float ExhDustStir = .12f;

	/** Touching an object's collision: light spreads slowly from that spot. How far (cm), in how many seconds, how long it stays
	 *  behind its front, and its brightness (0 = off). It lifts the dust it passes; staying in touch sends a softer one every TouchRepeatSeconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "1"))
	float ExhTouchDistance = 12.f;   // cm from the hand (its tracker) to the shape that counts as touching it: light and the full picture start here

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "20"))
	float ExhTouchReach = 260.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.5"))
	float ExhTouchSeconds = 12.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0.1"))
	float ExhTouchLinger = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Phone Twin|Exhibition", meta = (ClampMin = "0"))
	float ExhTouchGain = 1.f;

	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetExhPoints(bool bOn);
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetExhFill(int32 Mode);

	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetExhibition(bool bOn);
	/** Preview: all the dust off and the room lit, to look at every shape at once (console PhoneTwin.ExhPreview, -PhoneTwinExhPreview). */
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Phone Twin|Exhibition")
	bool bExhPreview = false;
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetExhPreview(bool bOn);
	/** Fitted shapes on/off (bExhFittedShapes); the exhibition scene is rebuilt. */
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetExhFittedShapes(bool bOn);

	// ---------------------------------------------------------------- live readouts
	UPROPERTY(BlueprintReadOnly, Category = "Phone Twin|State") bool bTracking = false;
	UPROPERTY(BlueprintReadOnly, Category = "Phone Twin|State") float DistanceCm = -1.f;
	UPROPERTY(BlueprintReadOnly, Category = "Phone Twin|State") float Intensity = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Phone Twin|State") bool bContact = false;
	UPROPERTY(BlueprintReadOnly, Category = "Phone Twin|State") int32 ObjectId = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Phone Twin|State") FString ObjectName;
	UPROPERTY(BlueprintReadOnly, Category = "Phone Twin|State") FString LoadedScanId;

	/** Fires at SendRateHz with the current distance/strength — hook your own sounds or effects here. */
	UPROPERTY(BlueprintAssignable, Category = "Phone Twin")
	FPhoneTwinProximity OnProximity;

	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetSource(EPhoneTwinSource NewSource);
	/** ESC: every motor to 0, then the program closes. */
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void QuitNow();
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void ToggleSource();
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetFollowTracker(bool bFollow);
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetView(EPhoneTwinView NewView);
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void CycleView();
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetPointSize(float NewSize);
	UFUNCTION(BlueprintPure, Category = "Phone Twin") EPhoneTwinView GetView() const { return View; }
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SetHideLevelGeometry(bool bHide);
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void SyncNow();
	/** Load a scan by id (empty = newest). */
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void LoadScan(const FString& Id);
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void LoadNextScan();
	UFUNCTION(BlueprintPure, Category = "Phone Twin") FTransform GetTrackerTransform() const;
	/** UWB OSC frame: 0 = the tag stands on scan mark A now, 1 = on B, -1 = forget the marks. */
	UFUNCTION(BlueprintCallable, Category = "Phone Twin") void MarkUwb(int32 Which);

	/** Multi-line status for the HUD. */
	FString HudText() const;
	FString SourceText(EPhoneTwinSource S) const;
	bool IsSourceAlive(EPhoneTwinSource S) const;
	/** False while a connected phone has not started its walking test. */
	UFUNCTION(BlueprintPure, Category = "Phone Twin") bool IsStarted() const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(VisibleAnywhere, Category = "Phone Twin") TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Phone Twin") TObjectPtr<ULidarPointCloudComponent> Cloud;
	UPROPERTY(VisibleAnywhere, Category = "Phone Twin") TObjectPtr<USceneComponent> Tracker;
	UPROPERTY(VisibleAnywhere, Category = "Phone Twin") TObjectPtr<UCameraComponent> TrackerCamera;
	UPROPERTY(VisibleAnywhere, Category = "Phone Twin") TObjectPtr<UCameraComponent> OverviewCamera;
	UPROPERTY() TArray<TObjectPtr<UAudioComponent>> ObjectAudio;
	UPROPERTY() TObjectPtr<ULidarPointCloud> StaticCloud;
	UPROPERTY() TArray<TObjectPtr<ULidarPointCloud>> LightBuffers;
	UPROPERTY() TArray<TObjectPtr<USoundBase>> UserSounds;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> LookMID;   // GPU look (bShaderLook)
	UPROPERTY() TObjectPtr<UTexture2D> TrailTex;                // the trail memory for LookMID
	// exhibition: one mesh per object (section 0 drawn, section 1 its collision), the floor, the dust, the visitor's light
	UPROPERTY(VisibleAnywhere, Category = "Phone Twin") TObjectPtr<USceneComponent> ExhRoot;
	UPROPERTY() TArray<TObjectPtr<UProceduralMeshComponent>> ExhMeshes;
	UPROPERTY() TObjectPtr<UProceduralMeshComponent> ExhFloor;
	UPROPERTY() TObjectPtr<UProceduralMeshComponent> ExhDust;
	UPROPERTY() TObjectPtr<UProceduralMeshComponent> ExhHalo;
	UPROPERTY() TObjectPtr<UProceduralMeshComponent> ExhBitsMesh;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ExhBitsMID;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ExhShadeMID;   // post process
	UPROPERTY() TObjectPtr<UPointLightComponent> ExhLight;
	UPROPERTY() TObjectPtr<UPointLightComponent> ExhFill;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ExhSurfaceMID;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ExhFloorMID;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ExhDustMID;
	// exhibition as a point cloud: the scan under dust (Cloud with ExhPointsMID) and the points made in its holes
	UPROPERTY() TObjectPtr<ULidarPointCloudComponent> ExhFillCloud;
	UPROPERTY() TObjectPtr<ULidarPointCloud> ExhFillData;
	UPROPERTY() TObjectPtr<ULidarPointCloud> ExhScanData;   // the scan without the reflections behind mirrors (null: the scan as loaded)
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ExhPointsMID;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ExhFillMID;
	UPROPERTY() TObjectPtr<UTexture2D> ExhRevealTex;

private:
	struct FObjectUE
	{
		int32 Id = 0; FString Label, Name; FVector C = FVector::ZeroVector; double R = 0; bool bAi = false;
		TArray<FVector> Cells; double CellR = 0;              // real shape; no cells = sphere C, R
		float Volume = 1, FullCm = -1, MaxCm = -1; bool bMuted = false;
		PhoneTwin::EHaptic Haptic = PhoneTwin::EHaptic::Steady; double HapticRangeCm = -1; float HapticGain = 1;   // vibration character (editor)
		double FloorD = 1e12, HandD = 1e12; FVector HandNear = FVector::ZeroVector, FloorNear = FVector::ZeroVector;   // refreshed every frame
	};
	/** Sounds of one object (or of the scan surface): an approach layer and a touch layer. Pointers are kept alive by ObjectAudio / the sound maps. */
	struct FObjSound
	{
		UAudioComponent* Near = nullptr;        // user's looping sound (ObjectSounds) or the calm wave
		UAudioComponent* Calm = nullptr;        // calm wave (pad + chime); == Near when no user sound
		UPhoneTwinCalmWave* Wave = nullptr;
		USoundBase* TouchAsset = nullptr;       // TouchSounds / DefaultTouchSound / /Game asset from the editor
		UAudioComponent* TouchComp = nullptr;   // the editor's touch WAV
		UPhoneTwinFileWave* TouchWave = nullptr;
		float Volume = 1;
		FString Idea;
		bool bTouching = false; double LastStrike = -1e9, LastLoud = -1e9; float Gain = 0;
		bool bLit = false; double LitAt = -1e9;   // light of a touch: the hand feels the object, and when light last left it
	};
	FObjSound MakeObjSound(const FString& Label, const FString& Name, const FVector& Where, USoundBase* NearAsset, const FString& TouchRef = FString());
	USoundBase* LoadUserSound(const FString& Ref, bool bLoop);
	void RebuildObjects();
	void MeasureObjects();
	void TickCollisionFile(float DeltaSeconds);
	void DriveSound(FObjSound& S, float NearGain, bool bTouchNow, bool bReleased, int32 Index);
	struct FLink { double LastTime = -1e9; FString Address; uint32 Seq = 0; int64 Packets = 0; };

	void OpenSocket();
	bool bQuitting = false;
	TSharedPtr<class IInputProcessor> EscProcessor;   // ESC quits, whatever has the keyboard focus
	double HapticPhase = 0;
	void ShowSetup(bool bAtStart);
	void CloseSetup();
	void ApplySetup(const FPhoneTwinSetupValues& V);
	void StartRuntime();
	void StopRuntime();
	TSharedPtr<SWidget> SetupWidget; bool bRuntimeStarted = false; FString BuiltInRelayKey, BuiltInRelayRoom;
	void HandleLine(const FString& Line, const FString& From);
	void ConnectRelay();
	void TickRelay(float DeltaSeconds);
	void Receive();
	void SendHaptics();
	void SendOsc();
	void SendWeb();
	void SendTo(const FString& Address, int32 Port, const FString& Line);
	void SendBytes(const FString& Address, int32 Port, const TArray<uint8>& Bytes);
	void UpdateOverview(float DeltaSeconds);
	FVector TrackerRoomM() const;
	void UpdateTracker();
	void Measure();
	void UpdateSounds();
	void DrawDebug() const;
	void HandleKeys();
	void ApplyScan(const FString& Id, TSharedPtr<FPhoneTwinLoaded> Data);
	void OnSynced(bool bNewFiles, const FString& Status);
	void ShowMouse(bool bShow);
	void HideOthers();
	void ApplyLook();

	FString EditorScan() const;
	FDateTime EditorScanStamp; bool bScanFromCmdLine = false;
	void ReceiveUwbOsc();
	void HandleUwbOsc(const PhoneTwin::FOscIn& M, const FString& From);

	FSocket* Socket = nullptr;
	/** Everything Unreal sends (PTH1, OSC) goes out of its own socket: on Windows a datagram to a closed port (TouchDesigner
	 *  not running) comes back as a failed receive on the sending socket, and those used to hold up the phone's packets. */
	FSocket* OutSocket = nullptr;
	FSocket* UwbSocket = nullptr;
	double OscSlowTime = -1e9;   // last /phonetwin/look · marks · shape (sent once a second)
	bool bEspFromOsc = false; double UwbHeadingTime = -1e9, UwbResidual = -1, UwbQualityTime = -1e9; int32 UwbAnchors = 0;
	PhoneTwin::FUwbMarks UwbMarks; bool bUwbHalfMark = false; FVector UwbPendingA = FVector::ZeroVector; FString UwbMarkStatus;
	FVector UwbRaw = FVector::ZeroVector; TArray<TPair<double, FVector>> UwbRawHist;   // gateway frame, metres (last 2 s)
	FVector UwbHeadingFrom = FVector::ZeroVector; bool bUwbHeadingFrom = false;
	void LoadUwbMarks(); void SaveUwbMarks() const;
	FLink Phone, Esp; double EspAckTime = -1e9;
	PhoneTwin::FPhonePose PhonePose; PhoneTwin::FEspPose EspPose;
	uint32 SendSeq = 0, WebSeq = 0; double SendAccum = 0, WebAccum = 0, SyncTimer = 0;
	EPhoneTwinView View = EPhoneTwinView::Overview;
	FBox ScanBounds = FBox(FVector(-200, -200, 0), FVector(200, 200, 250));
	bool bWebValid = false;

	PhoneTwin::FScanFrame Frame; PhoneTwin::FPointGrid Grid; double FloorZ = 0; int32 PointCount = 0;
	TArray<FObjectUE> Objects;
	PhoneTwin::FScanMeta LoadedMeta; FDateTime CollisionStamp; double CollisionTimer = 0; FString CollisionStatus; bool bTrace = false;
	FVector NearestPoint = FVector::ZeroVector; bool bHasNearest = false;
	FVector TrackerPos = FVector::ZeroVector; FRotator TrackerRot = FRotator::ZeroRotator; FVector Probe = FVector::ZeroVector;
	bool bLoading = false, bMouse = false;
	FString ScanStatus = TEXT("스캔 없음"), PhoneScanId;
	FDelegateHandle SyncHandle;
	TSharedPtr<SWidget> Hud;
	TArray<TWeakObjectPtr<AActor>> HiddenActors, DisabledVolumes; double HideTimer = 0;

	TArray<FObjSound> Sounds; FObjSound SurfaceSnd; FString SoundNow;
	void TickLight(float DeltaSeconds);
	void OnLightBuilt(int32 Buffer, uint32 Gen, float Ms, int32 Num);
	TSharedPtr<const TArray<FLidarPointCloudPoint>> LightBase;
	TSharedRef<FThreadSafeBool> LightWorking = MakeShared<FThreadSafeBool>(false);
	bool bLightPending = false; int32 LightNext = 0; uint32 LightGen = 0; double LightTimer = 0;
	float Reveal = 0, LightMs = 0, LightBuildMs = 0; FVector RevealCenter = FVector::ZeroVector; double LightLogTime = 0;
	PhoneTwin::FTouchWave Waves[4]; int32 WaveNext = 0; double LastWaveTime = -1e9; FString LastWaveName;
	TSharedPtr<PhoneTwin::FTrailMemory> Trail; float DensityGain = 1;
	FString LookText() const;
	bool UsingShaderLook() const { return bShaderLook && LookMID != nullptr; }
	void TickShaderLook();
	double TrailUploadTimer = 0;
	double LinkTimeout(const FLink& L) const;

	// the phone's scan A·B (PTM1): drawn so the direction A→B (+X) can be checked
	FString PhoneMarkScan; FVector3f PhoneMarkA = FVector3f::ZeroVector, PhoneMarkB = FVector3f::ZeroVector; double PhoneMarkTime = -1e9;
	bool MarksAB(FVector& OutA, FVector& OutB, bool& bFromPhone) const;

	TSharedPtr<IWebSocket> Relay;
	FString RelayStatus, RelayPeers;
	double RelayRetry = 0, RelayPing = 0;
	TArray<double> RelayRtt;

	// ---- input: TouchDesigner (port TdInPort) and the phone standing in for a silent UWB tag
	FSocket* TdSocket = nullptr;
	void ReceiveTdOsc();
	void HandleTdOsc(const PhoneTwin::FOscIn& M, const FString& From);
	struct FTdValue { TArray<double> Num; TArray<FString> Str; double Time = -1e9; };
	TMap<FString, FTdValue> TdValues;
	double TdLastTime = -1e9, TdTagTime = -1e9, TdRateTimer = 0; int64 TdPackets = 0; int32 TdRateCount = 0, TdTagCount = 0; float TdRate = 0, TdTagRate = 0;
	FString TdFrom, TdUwbPeer;
	bool bPhoneStandIn = false;   // UWB chosen but silent: the phone moves the visitor
	EPhoneTwinSource ActiveSource() const { return bPhoneStandIn ? EPhoneTwinSource::Phone : Source; }
	FString InputText() const;
	const FTdValue* Td(const TCHAR* Address, double MaxAge = 2.0) const;

	// ---- exhibition (PhoneTwinExhibitionActor.cpp)
	struct FExhObj
	{
		bool bHeld = false;   // touched since the hand came near
		int32 Obj = -1;                 // index in Objects
		TArray<FVector> Pos; TArray<FVector2D> UV;
		PhoneTwin::FRevealField Dust;
		FBox Box = FBox(ForceInit);
		double NearSince = -1, LastNear = -1e9, NearSec = 0, ContactSec = 0;
		bool bDirty = false, bShell = false;   // bShell: a wall / floor drawn in the editor (collision only, not drawn)
		TArray<int32> Voxels;   // point cloud: the dust voxels its points (scan and made) are in
		float Share = 0;        // share uncovered (ever), refreshed a few times a second
		FString Guess;          // a name guessed from its points when the editor's says nothing (새 사물)
		int32 Made = 0;         // points made in its holes
	};
	TArray<FExhObj> ExhObjs;
	PhoneTwin::FRevealVolume ExhVol;
	double ExhRevealUpload = 0, ExhShareTimer = 0, ExhFpsTime = 0; int32 ExhFpsFrames = 0;
	bool UsingExhPoints() const { return bExhibitionMode && bExhPointCloud && ExhPointsMID != nullptr; }
	void ExhSetupCloudLook();
	void ExhUploadReveal(bool bAll);
	void ExhUpdatePointParams();
	float ExhShare(const FExhObj& X) const;
	/** Touched: the hand was at it (not only swept from next door by a wide sweep) and dust came off, or it was in contact. */
	static bool ExhTouched(const FExhObj& X, float Share) { return X.ContactSec > .2 || (Share > .02f && X.NearSec > .5); }
	FString ExhObjName(const FExhObj& X) const;
	enum class EExhPhase : uint8 { Waiting, Visiting, Review };
	EExhPhase ExhPhase = EExhPhase::Waiting;
	uint32 ExhGen = 0; bool bExhBuilding = false; FString ExhStatus;
	double ExhVisitStart = 0, ExhVisitEnd = 0, ExhLostSince = -1, ExhSeenSince = -1, ExhPathTimer = 0, ExhUploadTimer = 0, ExhFocusSeen = 0;
	int32 ExhFocus = -1;
	FVector ExhLightPos = FVector::ZeroVector; bool bExhLightInit = false;
	float ExhFade = 0, ExhReview = 0, ExhSweep = 0, ExhZoom = 0;
	FVector ExhFocusMid = FVector::ZeroVector, ExhFocusHalf = FVector::ZeroVector;   // box of the object in the hand (the last one while it fades)
	float ExhFull = 0;   // full interaction, 0..1 in time (ExhFullEase = eased)
	double ExhSweepDt = 0;
	FVector ExhFocusPt = FVector::ZeroVector;
	float ExhFullEase() const { return FMath::SmoothStep(0.f, 1.f, ExhFull); }
	float ExhFullShown() const { return FMath::Max(ExhFullEase(), .6f * ExhReview); }   // what was uncovered keeps some of it afterwards
	TSet<FString> ExhWebTried;   // -PhoneTwinWebBake: scans already asked for
	double ExhTouchFront() const;   // cm the light of the last touches has come by now (0 = none on its way)
	void ExhTouchLight(UMaterialInstanceDynamic* M, bool bWorld) const;   // the waves of touches as PT_W0..3, PT_WA, PT_WP
	float ExhPointK() const { return ExhPointScale * PointSize / .7f; }
	TArray<FVector> ExhPath;
	FVector ExhCamPos = FVector::ZeroVector, ExhCamAim = FVector::ZeroVector; bool bExhCamInit = false; float ExhFov = 55.f;
	PhoneTwin::FExhOverlayFrame ExhFrame;
	TSharedPtr<SWidget> ExhOverlay;
	bool bExhHud = false;
	FString ExhSavedFile;
	void BuildExhibition();
	void ApplyExhibitionBuild(uint32 Gen, TSharedPtr<FPhoneTwinExhBuild> Built);
	void ClearExhibitionScene();
	void TickExhibition(float DeltaSeconds);
	void ExhUpdateDust(float DeltaSeconds);
	void ExhUpdateCamera(float DeltaSeconds);
	void ExhUpdateOverlay();
	void ExhStartVisit();
	void ExhEndVisit();
	void ExhShowReview(bool bShow);
	void ExhSaveVisit();
	void ExhApplyPostProcess();
};
