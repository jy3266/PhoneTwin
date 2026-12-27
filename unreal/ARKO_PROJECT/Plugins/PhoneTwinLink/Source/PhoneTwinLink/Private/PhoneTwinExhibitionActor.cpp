// Exhibition mode of APhoneTwinScanActor (PhoneTwinExhibition.h): the dark room, the objects under dust, the visitor's light,
// the visit (seconds, what was touched), the camera that moves in on a touched object, and the black-and-white overlay.
#include "PhoneTwinScanActor.h"
#include "PhoneTwinExhibition.h"
#include "PhoneTwinSync.h"
#include "ProceduralMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Engine/CollisionProfile.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "LidarPointCloudComponent.h"
#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SWidget.h"
#include "InputCoreTypes.h"
#include "RenderTimer.h"
#include "DynamicRHI.h"

DEFINE_LOG_CATEGORY_STATIC(LogPhoneTwinExh, Log, All);

/** Walls, floor and ceiling drawn in the collision editor: part of the room, not objects (named 벽 / 바닥 / 천장, or labelled so). */
bool PhoneTwinIsRoomShell(const FString& Name, const FString& Label)
{
	const FString N = Name.TrimStartAndEnd().ToLower(), L = Label.TrimStartAndEnd().ToLower();
	for (const TCHAR* W : { TEXT("벽"), TEXT("바닥"), TEXT("천장"), TEXT("wall"), TEXT("floor"), TEXT("ceiling") })
		if (N.StartsWith(W) || L == W) return true;
	return false;
}

/** Work of one exhibition build: the shapes going to the worker, the meshes coming back. */
struct FPhoneTwinExhBuild
{
	struct FShape
	{
		TArray<FVector> Cells; double CellSize = 4; FVector C = FVector::ZeroVector; double R = 0; bool bSphere = false, bShell = false; int32 Obj = -1, Id = 0;
		FString Name, Label;
		TArray<FVector> Points; TArray<FColor> Cols;              // its own scan points (worker)
		PhoneTwin::EExhShape Kind = PhoneTwin::EExhShape::Cells; FString Style, Info;   // what it was drawn as (worker)
		FString Guess;                                           // a name guessed from its points (the editor's says nothing)
		TArray<FVector> FillPos; TArray<FColor> FillCol; TArray<uint8> FillCls;   // points made on its shape (worker)
		TArray<int32> Idx; TArray<uint8> Cls;                     // its scan points: place in the scan, shade / edge class (worker)
		TArray<int32> Voxels;                                    // dust voxels of its points (worker)
	};
	TArray<FShape> Shapes;
	TSharedPtr<const TArray<FLidarPointCloudPoint>> Points;
	double FloorZ = 0; int32 Smooth = 3; bool bFit = true; FVector RoomCentre = FVector::ZeroVector;
	bool bPoints = true; int32 FillMode = 1; FBox VolBox = FBox(ForceInit); FBox2D RoomBox = FBox2D(ForceInit);
	FString WebDir, Id; FTransform Frame; FBox Bounds = FBox(ForceInit);   // -PhoneTwinWebBake=<dir>: the finished points for the web page
	TArray<int16> Owner;                                         // web bake: the shape each visible point belongs to (-1 = the room)
	FString DumpDir;                                             // -PhoneTwinExhDump=<dir>: each shape as OBJ, fitted and old, for comparing
	TArray<PhoneTwin::FExhMesh> Meshes; TArray<bool> bOk;
	TArray<FLidarPointCloudPoint> Fill;                          // every made point (objects, then the floor)
	TArray<FLidarPointCloudPoint> Visible; int32 Hidden = 0;     // the scan without the reflections behind mirrors (empty: none hidden)
	int32 FloorMade = 0; double FillMs = 0;
	PhoneTwin::FRevealVolume Vol;
	double Ms = 0; int64 Verts = 0;
};

/** Binary PLY (x y z in cm, actor frame, Z up; r g b), for looking at the made points outside Unreal. */
static void PhoneTwinWritePly(const FString& File, const TArray<FLidarPointCloudPoint>& Pts)
{
	const FString Head = FString::Printf(TEXT("ply\nformat binary_little_endian 1.0\nelement vertex %d\nproperty float x\nproperty float y\nproperty float z\nproperty uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n"), Pts.Num());
	TArray<uint8> Bytes;
	const FTCHARToUTF8 H(*Head); Bytes.Append((const uint8*)H.Get(), H.Length());
	Bytes.Reserve(Bytes.Num() + Pts.Num() * 15);
	for (const FLidarPointCloudPoint& P : Pts)
	{
		const float V[3] = { P.Location.X, P.Location.Y, P.Location.Z };
		Bytes.Append((const uint8*)V, 12);
		Bytes.Add(P.Color.R); Bytes.Add(P.Color.G); Bytes.Add(P.Color.B);
	}
	FFileHelper::SaveArrayToFile(Bytes, *File);
}

/** The finished exhibition points for the web page (web/exhibition.js), read by tools/bake_exhibition.mjs:
 *  "PTX1", uint32 length of the JSON, the JSON, then per point uint16 x y z (in the JSON's box, cm, actor frame), then r g b, then the class.
 *  The room comes first, then object after object (scan points and made points together); the JSON holds the counts. */
static void PhoneTwinWriteWeb(const FPhoneTwinExhBuild& B)
{
	const int32 Ns = B.Shapes.Num();
	TArray<TArray<const FLidarPointCloudPoint*>> Parts; Parts.SetNum(Ns + 1);
	FBox Box(ForceInit);
	for (int32 i = 0; i < B.Visible.Num(); i++) { Parts[(B.Owner.IsValidIndex(i) ? B.Owner[i] : -1) + 1].Add(&B.Visible[i]); Box += FVector(B.Visible[i].Location); }
	int32 f = 0;
	for (int32 s = 0; s < Ns; s++) for (int32 k = 0; k < B.Shapes[s].FillPos.Num() && f < B.Fill.Num(); k++) Parts[s + 1].Add(&B.Fill[f++]);
	while (f < B.Fill.Num()) Parts[0].Add(&B.Fill[f++]);   // the floor's holes
	for (const FLidarPointCloudPoint& P : B.Fill) Box += FVector(P.Location);
	if (!Box.IsValid) return;
	auto Vec = [](const FVector& V) { TArray<TSharedPtr<FJsonValue>> A; for (int32 k = 0; k < 3; k++) A.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(V[k] * 1000.0) / 1000.0)); return A; };
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
	J->SetNumberField(TEXT("version"), 1); J->SetStringField(TEXT("scan"), B.Id);
	J->SetArrayField(TEXT("min"), Vec(Box.Min)); J->SetArrayField(TEXT("max"), Vec(Box.Max));
	J->SetArrayField(TEXT("boundsMin"), Vec(B.Bounds.Min)); J->SetArrayField(TEXT("boundsMax"), Vec(B.Bounds.Max));
	J->SetNumberField(TEXT("floor"), B.FloorZ);
	const FVector Ax = B.Frame.GetUnitAxis(EAxis::X);
	J->SetArrayField(TEXT("origin"), Vec(B.Frame.GetLocation())); J->SetNumberField(TEXT("cos"), Ax.X); J->SetNumberField(TEXT("sin"), Ax.Y);
	J->SetNumberField(TEXT("room"), Parts[0].Num());
	TArray<TSharedPtr<FJsonValue>> Objs;
	int32 N = Parts[0].Num();
	for (int32 s = 0; s < Ns; s++)
	{
		const FPhoneTwinExhBuild::FShape& S = B.Shapes[s];
		if (!B.bOk[s]) { Parts[0].Append(Parts[s + 1]); N += Parts[s + 1].Num(); Parts[s + 1].Reset(); continue; }
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetNumberField(TEXT("id"), S.Id); O->SetStringField(TEXT("name"), S.Name); O->SetStringField(TEXT("guess"), S.Guess);
		O->SetStringField(TEXT("kind"), PhoneTwin::ExhShapeWord(S.Kind, S.Style)); O->SetBoolField(TEXT("shell"), S.bShell);
		O->SetNumberField(TEXT("points"), Parts[s + 1].Num()); O->SetNumberField(TEXT("made"), S.FillPos.Num());
		O->SetArrayField(TEXT("min"), Vec(B.Meshes[s].Box.Min)); O->SetArrayField(TEXT("max"), Vec(B.Meshes[s].Box.Max));
		Objs.Add(MakeShared<FJsonValueObject>(O));
		N += Parts[s + 1].Num();
	}
	J->SetNumberField(TEXT("room"), Parts[0].Num()); J->SetNumberField(TEXT("points"), N);
	J->SetArrayField(TEXT("objects"), Objs);
	FString Text; { const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Text); FJsonSerializer::Serialize(J, W); }
	const FTCHARToUTF8 U(*Text); const uint32 Len = U.Length();
	TArray<uint8> Out; Out.Reserve(8 + Len + N * 10);
	Out.Append((const uint8*)"PTX1", 4); Out.Append((const uint8*)&Len, 4); Out.Append((const uint8*)U.Get(), Len);
	const FVector Sz = Box.GetSize().ComponentMax(FVector(.001));
	for (const auto& Part : Parts) for (const FLidarPointCloudPoint* P : Part)
	{
		const FVector T = (FVector(P->Location) - Box.Min) / Sz * 65535.0;
		const uint16 Q[3] = { (uint16)FMath::Clamp(FMath::RoundToInt(T.X), 0, 65535), (uint16)FMath::Clamp(FMath::RoundToInt(T.Y), 0, 65535), (uint16)FMath::Clamp(FMath::RoundToInt(T.Z), 0, 65535) };
		Out.Append((const uint8*)Q, 6);
	}
	for (const auto& Part : Parts) for (const FLidarPointCloudPoint* P : Part) { Out.Add(P->Color.R); Out.Add(P->Color.G); Out.Add(P->Color.B); }
	for (const auto& Part : Parts) for (const FLidarPointCloudPoint* P : Part) Out.Add(P->ClassificationID);
	const bool bSaved = FFileHelper::SaveArrayToFile(Out, *(B.WebDir / (B.Id + TEXT(".exhraw"))));
	UE_LOG(LogPhoneTwinExh, Log, TEXT("web bake %s: %d points, %d objects%s"), *B.Id, N, Objs.Num(), bSaved ? TEXT("") : TEXT(" — COULD NOT WRITE"));
}

/** OBJ with vertex colours (v x y z r g b), for looking at the shapes outside Unreal. */
static void PhoneTwinWriteObj(const FString& File, const PhoneTwin::FExhMesh& M)
{
	FString S; S.Reserve(M.Pos.Num() * 48 + M.Tri.Num() * 8);
	for (int32 v = 0; v < M.Pos.Num(); v++)
	{
		const FColor C = M.Col.IsValidIndex(v) ? M.Col[v] : FColor(160, 160, 160);
		S += FString::Printf(TEXT("v %.2f %.2f %.2f %.3f %.3f %.3f\n"), M.Pos[v].X, M.Pos[v].Y, M.Pos[v].Z, C.R / 255.f, C.G / 255.f, C.B / 255.f);
	}
	for (int32 t = 0; t + 2 < M.Tri.Num(); t += 3) S += FString::Printf(TEXT("f %d %d %d\n"), M.Tri[t] + 1, M.Tri[t + 1] + 1, M.Tri[t + 2] + 1);
	FFileHelper::SaveStringToFile(S, *File);
}

static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinExhShapesCmd(TEXT("PhoneTwin.ExhShapes"), TEXT("PhoneTwin.ExhShapes 0|1 — exhibition objects shaped by their name and scan points (1) or as the blob of their cells (0)"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (World) for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It)
		{
			It->SetExhFittedShapes(Args.Num() ? FCString::Atoi(*Args[0]) != 0 : !It->bExhFittedShapes);
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinExhPointsCmd(TEXT("PhoneTwin.ExhPoints"), TEXT("PhoneTwin.ExhPoints 0|1 — exhibition as the point cloud under dust (1) or as solid shapes (0)"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (World) for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It) It->SetExhPoints(Args.Num() ? FCString::Atoi(*Args[0]) != 0 : !It->bExhPointCloud);
	}));

static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinExhFillCmd(TEXT("PhoneTwin.ExhFill"), TEXT("PhoneTwin.ExhFill 0|1|2 — holes of the scan filled with points on the predicted shapes: off, on, on with the made points lit white"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (World) for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It) It->SetExhFill(Args.Num() ? FCString::Atoi(*Args[0]) : (It->ExhFillMode + 1) % 3);
	}));

static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinExhCmd(TEXT("PhoneTwin.Exhibition"), TEXT("PhoneTwin.Exhibition 0|1 — exhibition mode: the scan under dust, the visitor as a light (no argument = toggle)"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (World) for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It) It->SetExhibition(Args.Num() ? FCString::Atoi(*Args[0]) != 0 : !It->bExhibitionMode);
	}));

// ------------------------------------------------------------------------------------------------ on / off
void APhoneTwinScanActor::SetExhibition(bool bOn)
{
	if (bOn == bExhibitionMode && bOn == ExhOverlay.IsValid()) return;
	bExhibitionMode = bOn;
	UGameViewportClient* VP = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	if (bOn)
	{
		if (!ExhOverlay.IsValid() && VP)
		{
			TWeakObjectPtr<APhoneTwinScanActor> Weak(this);
			ExhOverlay = PhoneTwin::MakeExhOverlay([Weak]() -> const PhoneTwin::FExhOverlayFrame* { return Weak.IsValid() ? &Weak->ExhFrame : nullptr; });
			VP->AddViewportWidgetContent(ExhOverlay.ToSharedRef(), 40);
		}
		ExhPhase = EExhPhase::Waiting; ExhFade = 0; ExhReview = 0; ExhSweep = 0; ExhFocus = -1;
		bExhCamInit = false; bExhLightInit = false; ExhSeenSince = ExhLostSince = -1;
		ExhSetupCloudLook();   // the scan under dust at once, while the shapes and the made points are worked out
		BuildExhibition();
	}
	else
	{
		if (ExhOverlay.IsValid() && VP) VP->RemoveViewportWidgetContent(ExhOverlay.ToSharedRef());
		ExhOverlay.Reset();
		ExhGen++;   // a build still running is dropped
		bExhBuilding = false;
		ClearExhibitionScene();
		ExhSetupCloudLook();
		ExhFrame = PhoneTwin::FExhOverlayFrame();
		if (OverviewCamera) OverviewCamera->SetFieldOfView(60.f);
		SetView(View);
	}
	if (Hud.IsValid() && !SetupWidget.IsValid()) Hud->SetVisibility(bOn && !bExhHud ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible);
	ApplyLook();
	UE_LOG(LogPhoneTwinExh, Log, TEXT("exhibition mode %s"), bOn ? TEXT("on") : TEXT("off"));
}

static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinExhPreviewCmd(TEXT("PhoneTwin.ExhPreview"), TEXT("PhoneTwin.ExhPreview 0|1 — exhibition: every object uncovered and the room lit, to look at the shapes"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (World) for (TActorIterator<APhoneTwinScanActor> It(World); It; ++It) It->SetExhPreview(Args.Num() ? FCString::Atoi(*Args[0]) != 0 : !It->bExhPreview);
	}));

void APhoneTwinScanActor::SetExhPreview(bool bOn)
{
	if (bOn == bExhPreview) return;
	bExhPreview = bOn;
	if (!bOn) for (FExhObj& X : ExhObjs) if (!X.bShell) { X.Dust.Clear(); X.bDirty = true; }   // the dust is back (the point cloud's preview is a shader switch)
}

void APhoneTwinScanActor::SetExhFittedShapes(bool bOn)
{
	bExhFittedShapes = bOn;
	if (bExhibitionMode) BuildExhibition();
}

void APhoneTwinScanActor::SetExhPoints(bool bOn)
{
	if (bOn == bExhPointCloud) return;
	bExhPointCloud = bOn;
	if (!bExhibitionMode) return;
	ExhSetupCloudLook();
	ExhApplyPostProcess();
	BuildExhibition();
}

void APhoneTwinScanActor::SetExhFill(int32 Mode)
{
	const int32 Old = ExhFillMode;
	ExhFillMode = FMath::Clamp(Mode, 0, 2);
	// 1 <-> 2 only lights the made points up; 0 <-> on makes them (or not)
	if (bExhibitionMode && bExhPointCloud && (Old == 0) != (ExhFillMode == 0)) BuildExhibition();
	UE_LOG(LogPhoneTwinExh, Log, TEXT("made points: %s"), ExhFillMode == 0 ? TEXT("off") : ExhFillMode == 1 ? TEXT("on") : TEXT("on, lit white"));
}

/** Which material the scan's cloud wears: the point cloud under dust in the exhibition, else the look (몰입 보기 / glow). */
/** A cloud drawn with the exhibition points: each point's class (shade, edge) reaches the material as the vertex colour's alpha. */
static void ExhFormLook(ULidarPointCloudComponent* C)
{
	C->ColorSource = ELidarPointCloudColorationMode::DataWithClassificationAlpha;
	C->ClassificationColors.Reset();
	for (int32 i = 0; i < 32; i++) C->ClassificationColors.Add(i, FLinearColor(1, 1, 1, PhoneTwin::ExhFormAlpha(i)));
	C->SetPointShape(ELidarPointCloudSpriteShape::Square);   // the material cuts the points out itself
	C->MarkRenderStateDirty();
}

void APhoneTwinScanActor::ExhSetupCloudLook()
{
	if (!Cloud) return;
	const bool bPoints = bExhibitionMode && bExhPointCloud;
	if (bPoints && !ExhPointsMID)
		if (UMaterialInterface* Mat = PhoneTwin::GetExhPointsMaterial())
		{
			ExhPointsMID = UMaterialInstanceDynamic::Create(Mat, this);
			ExhFillMID = UMaterialInstanceDynamic::Create(Mat, this);
		}
	if (bPoints && !ExhShadeMID)
		if (UMaterialInterface* Mat = PhoneTwin::GetExhShadeMaterial()) ExhShadeMID = UMaterialInstanceDynamic::Create(Mat, this);
	if (bPoints && ExhPointsMID)
	{
		ULidarPointCloud* Want = ExhScanData ? ExhScanData.Get() : StaticCloud.Get();   // not a CPU light frame
		if (Want && Cloud->GetPointCloud() != Want) Cloud->SetPointCloud(Want);
		Cloud->SetMaterial(0, ExhPointsMID);
		ExhFormLook(Cloud);
		Cloud->SetVisibility(true);
		ExhUpdatePointParams();
	}
	else
	{
		Cloud->SetMaterial(0, LookMID ? (UMaterialInterface*)LookMID : nullptr);
		Cloud->ColorSource = ELidarPointCloudColorationMode::Data;
		Cloud->SetPointShape(bRoundPoints ? ELidarPointCloudSpriteShape::Circle : ELidarPointCloudSpriteShape::Square);
		Cloud->SetVisibility(!bExhibitionMode);   // the solid shapes hide the cloud
	}
	SetPointSize(PointSize);
}

FString APhoneTwinScanActor::ExhObjName(const FExhObj& X) const
{
	if (!Objects.IsValidIndex(X.Obj)) return FString();
	return X.Guess.IsEmpty() ? Objects[X.Obj].Name : FString::Printf(TEXT("%s (예측)"), *X.Guess);
}

float APhoneTwinScanActor::ExhShare(const FExhObj& X) const
{
	return UsingExhPoints() && ExhVol.IsValid() ? ExhVol.EverShare(X.Voxels) : X.Dust.EverShare();
}

void APhoneTwinScanActor::ClearExhibitionScene()
{
	for (UProceduralMeshComponent* M : ExhMeshes) if (M) M->DestroyComponent();
	ExhMeshes.Reset(); ExhObjs.Reset();
	if (ExhFillCloud) { ExhFillCloud->DestroyComponent(); ExhFillCloud = nullptr; }
	ExhFillData = nullptr;
	if (ExhScanData && Cloud && Cloud->GetPointCloud() == ExhScanData && StaticCloud) Cloud->SetPointCloud(StaticCloud);
	ExhScanData = nullptr;
	for (UProceduralMeshComponent* M : { ExhFloor.Get(), ExhDust.Get(), ExhHalo.Get(), ExhBitsMesh.Get() }) if (M) M->DestroyComponent();
	ExhFloor = ExhDust = ExhHalo = ExhBitsMesh = nullptr;
	for (UPointLightComponent* L : { ExhLight.Get(), ExhFill.Get() }) if (L) L->DestroyComponent();
	ExhLight = ExhFill = nullptr;
}

// ------------------------------------------------------------------------------------------------ the scene: shapes off the game thread
void APhoneTwinScanActor::BuildExhibition()
{
	if (!bExhibitionMode || LoadedScanId.IsEmpty() || !LightBase.IsValid()) return;
	const uint32 Gen = ++ExhGen;
	bExhBuilding = true;
	ExhStatus = TEXT("사물 모양을 만드는 중…");
	TSharedPtr<FPhoneTwinExhBuild> B = MakeShared<FPhoneTwinExhBuild>();
	B->Points = LightBase; B->FloorZ = FloorZ; B->Smooth = ExhSmoothSteps; B->bFit = bExhFittedShapes;
	B->RoomCentre = FVector(ScanBounds.GetCenter().X, ScanBounds.GetCenter().Y, FloorZ + 100.0);
	B->bPoints = bExhPointCloud; B->FillMode = ExhFillMode;
	B->RoomBox = FBox2D(FVector2D(ScanBounds.Min.X, ScanBounds.Min.Y), FVector2D(ScanBounds.Max.X, ScanBounds.Max.Y));
	B->VolBox = FBox(FVector(ScanBounds.Min.X - 60.0, ScanBounds.Min.Y - 60.0, FloorZ - 20.0), FVector(ScanBounds.Max.X + 60.0, ScanBounds.Max.Y + 60.0, FMath::Max(ScanBounds.Max.Z, FloorZ + 260.0) + 20.0));
	FParse::Value(FCommandLine::Get(), TEXT("PhoneTwinExhDump="), B->DumpDir);
	FParse::Value(FCommandLine::Get(), TEXT("PhoneTwinWebBake="), B->WebDir);
	B->Id = LoadedScanId; B->Bounds = ScanBounds;
	if (Frame.bAligned) B->Frame = FTransform(FRotationMatrix::MakeFromXZ(FVector(Frame.Cos, Frame.Sin, 0), FVector::UpVector).ToQuat(), Frame.Origin);
	for (int32 i = 0; i < Objects.Num(); i++)
	{
		const FObjectUE& O = Objects[i];
		FPhoneTwinExhBuild::FShape S; S.Obj = i; S.C = O.C; S.R = O.R; S.bShell = PhoneTwinIsRoomShell(O.Name, O.Label);
		S.Name = O.Name; S.Label = O.Label; S.Id = O.Id;
		if (O.Cells.Num()) { S.Cells = O.Cells; S.CellSize = FMath::Max(.5, O.CellR * 2.0); }
		else { S.bSphere = true; S.CellSize = 3.0; }
		B->Shapes.Add(MoveTemp(S));
	}
	TWeakObjectPtr<APhoneTwinScanActor> Weak(this);
	Async(EAsyncExecution::ThreadPool, [Weak, Gen, B]()
	{
		const double T0 = FPlatformTime::Seconds();
		FBox All(ForceInit);
		for (const FPhoneTwinExhBuild::FShape& S : B->Shapes)
			if (S.bSphere) All += FBox(S.C - FVector(S.R), S.C + FVector(S.R)); else for (const FVector& C : S.Cells) All += C;
		All = All.ExpandBy(15.0);
		// the scan's colours around the shapes; objects without a shape take the scan points inside their sphere as 3 cm cubes.
		// Every object also gets its own scan points (inside one of its cells, above the floor) for fitting its shape.
		PhoneTwin::FColorGrid Colors; Colors.Reset(2.5);
		TArray<TSet<FIntVector>> SphereCells; SphereCells.SetNum(B->Shapes.Num());
		TArray<TMap<FIntVector, FVector>> CellKeys; CellKeys.SetNum(B->Shapes.Num());
		TArray<FBox> CellBox; CellBox.Init(FBox(ForceInit), B->Shapes.Num());
		for (int32 s = 0; s < B->Shapes.Num(); s++)
		{
			const FPhoneTwinExhBuild::FShape& S = B->Shapes[s];
			if (S.bShell || S.bSphere) continue;
			for (const FVector& C : S.Cells)
			{
				CellKeys[s].Add(FIntVector(FMath::FloorToInt(C.X / S.CellSize), FMath::FloorToInt(C.Y / S.CellSize), FMath::FloorToInt(C.Z / S.CellSize)), C);
				CellBox[s] += C;
			}
			CellBox[s] = CellBox[s].ExpandBy(S.CellSize);
		}
		// the point cloud: every scan point on a grid (is a spot on a predicted shape seen?), and the floor's own points
		const bool bFill = B->bPoints && B->FillMode > 0;
		PhoneTwin::FPointHash Hash;
		TArray<FVector> FloorPts; TArray<FColor> FloorCols;
		if (B->Points.IsValid())
			for (int32 pi = 0; pi < B->Points->Num(); pi++)
			{
				const FLidarPointCloudPoint& P = (*B->Points)[pi];
				const FVector L(P.Location);
				if (bFill)
				{
					Hash.Add(L);
					if (FMath::Abs(L.Z - B->FloorZ) < 3.0) { FloorPts.Add(L); FloorCols.Add(P.Color); }
				}
				if (!All.IsInsideOrOn(L)) continue;
				Colors.Add(L, P.Color);
				if (L.Z < B->FloorZ + 1.5) continue;
				for (int32 s = 0; s < B->Shapes.Num(); s++)
				{
					FPhoneTwinExhBuild::FShape& S = B->Shapes[s];
					if (S.bShell) continue;
					if (S.bSphere)
					{
						if (L.Z < B->FloorZ + 3.0 || FVector::DistSquared(L, S.C) > S.R * S.R) continue;
						SphereCells[s].Add(FIntVector(FMath::FloorToInt(L.X / 3.0), FMath::FloorToInt(L.Y / 3.0), FMath::FloorToInt(L.Z / 3.0)));
						S.Points.Add(L); S.Cols.Add(P.Color); S.Idx.Add(pi);
						continue;
					}
					if (!CellBox[s].IsInside(L)) continue;
					const double Cs = S.CellSize, Reach2 = FMath::Square(Cs * .75);
					const FIntVector K(FMath::FloorToInt(L.X / Cs), FMath::FloorToInt(L.Y / Cs), FMath::FloorToInt(L.Z / Cs));
					bool bIn = false;
					for (int32 dz = -1; dz <= 1 && !bIn; dz++) for (int32 dy = -1; dy <= 1 && !bIn; dy++) for (int32 dx = -1; dx <= 1 && !bIn; dx++)
						if (const FVector* C = CellKeys[s].Find(K + FIntVector(dx, dy, dz))) bIn = FVector::DistSquared(*C, L) <= Reach2;
					if (bIn) { S.Points.Add(L); S.Cols.Add(P.Color); S.Idx.Add(pi); }
				}
			}
		for (int32 s = 0; s < B->Shapes.Num(); s++)
			for (const FIntVector& K : SphereCells[s]) B->Shapes[s].Cells.Add(FVector(K) * 3.0 + FVector(1.5));
		CellKeys.Empty();
		if (B->bPoints) B->Vol.Init(B->VolBox);
		B->Meshes.SetNum(B->Shapes.Num());
		B->bOk.Init(false, B->Shapes.Num());
		if (!B->DumpDir.IsEmpty()) IFileManager::Get().MakeDirectory(*B->DumpDir, true);
		PhoneTwin::FExhFillParams FP; FP.Spacing = 1.5; FP.FloorZ = B->FloorZ; FP.RoomCentre = B->RoomCentre; FP.RoomBox = B->RoomBox;
		ParallelFor(B->Shapes.Num(), [&B, &Colors, &Hash, &FP, bFill](int32 s)
		{
			FPhoneTwinExhBuild::FShape& S = B->Shapes[s];
			if (S.bShell)   // walls only need their collision: a coarser grid, no colours
			{
				B->bOk[s] = PhoneTwin::BuildShapeMesh(S.Cells, S.CellSize, nullptr, 1, B->Meshes[s], 400000);
				return;
			}
			// the shape its name says, fitted to its scan points; the blob of its cells when that does not work out.
			// A placeholder name (새 사물) says nothing: then the AI label, or a guess from the size and form of the points.
			FString Style;
			PhoneTwin::EExhShape Kind = B->bFit ? PhoneTwin::ExhShapeFor(S.Name, S.Label, Style) : PhoneTwin::EExhShape::Cells;
			if (B->bFit && PhoneTwin::ExhIsGenericName(S.Name))
			{
				if (Kind == PhoneTwin::EExhShape::Surface) Kind = PhoneTwin::ExhGuessShape(S.Points, B->FloorZ, Style, S.Guess);
				else S.Guess = PhoneTwin::ExhStyleWord(Style);
			}
			if (Kind != PhoneTwin::EExhShape::Cells)
			{
				PhoneTwin::FExhFitIn In; In.Points = S.Points; In.Cells = S.Cells; In.CellSize = S.CellSize; In.FloorZ = B->FloorZ; In.RoomCentre = B->RoomCentre;
				FString Info;
				if (PhoneTwin::BuildFittedMesh(Kind, Style, In, &Colors, B->Meshes[s], Info)) { B->bOk[s] = true; S.Kind = Kind; S.Style = Style; S.Info = Info; }
			}
			if (!B->bOk[s] || !B->DumpDir.IsEmpty())
			{
				PhoneTwin::FExhMesh Old;
				const bool bOld = PhoneTwin::BuildShapeMesh(S.Cells, S.CellSize, &Colors, B->Smooth, Old);
				if (!B->DumpDir.IsEmpty() && bOld) PhoneTwinWriteObj(B->DumpDir / FString::Printf(TEXT("%d_old.obj"), S.Id), Old);
				if (!B->bOk[s])
				{
					B->bOk[s] = bOld; B->Meshes[s] = MoveTemp(Old); S.Kind = PhoneTwin::EExhShape::Cells; S.Style.Reset();
					S.Info = B->bFit ? FString::Printf(TEXT("점 %d개 — 맞출 수 없어 칸 모양"), S.Points.Num()) : FString(TEXT("칸 모양 (맞춤 꺼짐)"));
				}
			}
			// the shape its name says, drawn in small dense points: laid on the relief of the scan where there is one, coloured from
			// it, with a shade per face and its edges marked; what the scan never saw is filled the same way
			S.Cls.Init(PhoneTwin::ExhFormClass(.6, 0), S.Points.Num());
			if (bFill && B->bOk[s] && S.Kind != PhoneTwin::EExhShape::Cells)
			{
				PhoneTwin::FColorGrid Own; Own.Reset(2.5);
				for (int32 i = 0; i < S.Points.Num(); i++) Own.Add(S.Points[i], S.Cols[i]);
				FColor Mid(128, 128, 128, 255);
				if (S.Cols.Num())
				{
					TArray<uint8> R, G, Bl;
					for (int32 i = 0; i < S.Cols.Num(); i += FMath::Max(1, S.Cols.Num() / 3000)) { R.Add(S.Cols[i].R); G.Add(S.Cols[i].G); Bl.Add(S.Cols[i].B); }
					R.Sort(); G.Sort(); Bl.Sort();
					Mid = FColor(R[R.Num() / 2], G[G.Num() / 2], Bl[Bl.Num() / 2], 255);
				}
				const PhoneTwin::FExhMesh& M = B->Meshes[s];
				FBox Mb(ForceInit); for (const FVector& V : M.Pos) Mb += V;
				const double Big = Mb.GetSize().GetMax();
				double Area = 0;
				for (int32 t = 0; t + 2 < M.Tri.Num(); t += 3) Area += FVector::CrossProduct(M.Pos[M.Tri[t + 1]] - M.Pos[M.Tri[t]], M.Pos[M.Tri[t + 2]] - M.Pos[M.Tri[t]]).Size() * .5;
				PhoneTwin::FExhFillParams Fs = FP; Fs.bWallMounted = S.Kind == PhoneTwin::EExhShape::Panel; Fs.bDense = true; Fs.Jitter = .08;
				Fs.Spacing = FMath::Max(Big < 45.0 ? .55 : .85, FMath::Sqrt(Area / 160000.0));   // small things finer, at most 160 000 points each
				TArray<FVector> Nrm;
				const double Step = Fs.Spacing; Fs.Spacing = Step / 2.4; Fs.MinDist = Step * .6;   // more than needed, then thinned to an even spacing
				PhoneTwin::FillMeshHoles(M, Hash, &Own, &Colors, Mid, Fs, 7919u * (uint32)(S.Id + 1), S.FillPos, S.FillCol, &Nrm);
				PhoneTwin::ExhEven(S.FillPos, Nrm, S.FillCol, Step * .55);
				const bool bSoft = S.Kind == PhoneTwin::EExhShape::Surface || S.Style == TEXT("bed") || S.Style == TEXT("couch") || S.Style == TEXT("chair");
				TArray<float> Edge; PhoneTwin::ExhEdges(S.FillPos, Nrm, FMath::Clamp(Big * .025, 1.2, 2.5) * (bSoft ? 1.8 : 1.0), Edge);   // (bedding has rounder edges)
				// edges are drawn as lines: points close enough together to run into one another
				FRandomStream Rs(S.Id * 31 + 7);
				for (int32 i = 0, Ne = S.FillPos.Num(); i < Ne; i++)
				{
					if (Edge[i] < .5f) continue;
					for (int32 k = 0; k < 2; k++)
					{
						const FVector D = FVector::VectorPlaneProject(Rs.GetUnitVector(), Nrm[i]) * Step * .7;
						S.FillPos.Add(FVector(S.FillPos[i]) + D); S.FillCol.Add(FColor(S.FillCol[i])); Nrm.Add(FVector(Nrm[i])); Edge.Add((float)Edge[i]);
					}
				}
				const int32 LineStart = S.FillPos.Num();
				for (const PhoneTwin::FExhLineFeature& L : M.Lines)
				{
					const FVector Dir = (L.B - L.A).GetSafeNormal(), Side = FVector::CrossProduct(Dir, L.N).GetSafeNormal();
					for (double t = 0, Len = FVector::Dist(L.A, L.B); t < Len; t += .22)
					{
						const FVector P = L.A + Dir * t + Side * Rs.FRandRange(-.35f, .35f);
						FColor C = Mid; if (!Own.Sample(P, 4.0, C)) Own.Pick(P, L.N, 40.0, Rs, C);
						S.FillPos.Add(P); S.FillCol.Add(C); Nrm.Add(L.N); Edge.Add(.8f);
					}
				}
				TArray<int32> On; PhoneTwin::ExhConform(S.FillPos, Nrm, S.Points, On, bSoft ? 7.0 : 1.0);
				for (int32 i = LineStart; i < S.FillPos.Num(); i++) S.FillPos[i] += Nrm[i] * .9;   // in front of the scan's own noise
				const float Ke = S.Kind == PhoneTwin::EExhShape::Surface ? .5f : 1.f;   // clothes, charcoal: no drawn lines
				S.FillCls.SetNumUninitialized(S.FillPos.Num());
				for (int32 i = 0; i < S.FillPos.Num(); i++) S.FillCls[i] = PhoneTwin::ExhFormClass(PhoneTwin::ExhShade(Nrm[i]), Edge[i] * Ke);
				for (int32 i = 0; i < S.Points.Num(); i++) if (On[i] >= 0) S.Cls[i] = S.FillCls[On[i]];
			}
			if (!B->DumpDir.IsEmpty() && B->bOk[s])
			{
				PhoneTwinWriteObj(B->DumpDir / FString::Printf(TEXT("%d_new.obj"), S.Id), B->Meshes[s]);
				FFileHelper::SaveStringToFile(FString::Printf(TEXT("%s · %s%s · 채운 점 %d"), *PhoneTwin::ExhShapeWord(S.Kind, S.Style), *S.Info,
					S.Guess.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" · 예측 이름 %s"), *S.Guess), S.FillPos.Num()), *(B->DumpDir / FString::Printf(TEXT("%d_new.txt"), S.Id)), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			}
			// the dust voxels of everything that is this object (scan and made points), for "how much was uncovered"
			if (B->Vol.IsValid())
			{
				TSet<int32> V;
				for (const FVector& P : S.Points) { const int32 I = B->Vol.VoxelAt(P); if (I >= 0) V.Add(I); }
				for (const FVector& P : S.FillPos) { const int32 I = B->Vol.VoxelAt(P); if (I >= 0) V.Add(I); }
				S.Voxels = V.Array();
			}
			S.Cols.Empty();
		});
		// the scan as it is drawn: the objects' points on their shapes with shade and edges, the room itself darker, so the objects stand out
		if (B->bPoints && B->Points.IsValid())
		{
			B->Visible = *B->Points;
			const uint8 Floor = PhoneTwin::ExhFormClass(.3, 0), Wall = PhoneTwin::ExhFormClass(.2, 0);
			for (FLidarPointCloudPoint& P : B->Visible) P.ClassificationID = FMath::Abs(P.Location.Z - B->FloorZ) < 4.0 ? Floor : Wall;
			if (!B->WebDir.IsEmpty())
			{
				B->Owner.Init(-1, B->Visible.Num());
				for (int32 s = 0; s < B->Shapes.Num(); s++) if (!B->Shapes[s].bShell) for (const int32 i : B->Shapes[s].Idx) B->Owner[i] = (int16)s;
			}
			for (FPhoneTwinExhBuild::FShape& S : B->Shapes)
			{
				if (!S.bShell && S.Cls.Num() == S.Idx.Num())
					for (int32 i = 0; i < S.Idx.Num(); i++) { FLidarPointCloudPoint& P = B->Visible[S.Idx[i]]; P.Location = FVector3f(S.Points[i]); P.ClassificationID = S.Cls[i]; }
				S.Points.Empty(); S.Idx.Empty(); S.Cls.Empty();
			}
		}
		// a mirror shows the room reflected as points behind its glass: those are hidden (the glass is filled instead)
		if (bFill && B->Points.IsValid())
		{
			TArray<PhoneTwin::FExhGlass> Glass;
			for (int32 s = 0; s < B->Shapes.Num(); s++)
			{
				PhoneTwin::FExhGlass G;
				if (B->bOk[s] && !B->Shapes[s].bShell && G.Make(B->Meshes[s])) Glass.Add(MoveTemp(G));
			}
			if (Glass.Num())
			{
				auto Mirrored = [&Glass](const FLidarPointCloudPoint& P)
				{
					const FVector L(P.Location);
					for (const PhoneTwin::FExhGlass& G : Glass) if (G.Behind(L)) return true;
					return false;
				};
				if (B->Owner.Num())
				{
					TArray<int16> Kept; Kept.Reserve(B->Owner.Num());
					for (int32 i = 0; i < B->Visible.Num(); i++) if (!Mirrored(B->Visible[i])) Kept.Add(B->Owner[i]);
					B->Owner = MoveTemp(Kept);
				}
				B->Hidden = B->Visible.RemoveAll(Mirrored);   // keeps the order (Owner)
			}
		}
		// holes in the floor, not under the objects nor in the walls
		const double TF = FPlatformTime::Seconds();
		if (bFill)
		{
			TSet<FIntPoint> Under, Blocked;
			const double Fc = PhoneTwin::ExhFloorCell;
			for (const FPhoneTwinExhBuild::FShape& S : B->Shapes)
				for (const FVector& C : S.Cells)
					if (S.bShell || C.Z < B->FloorZ + 60.0) Under.Add(FIntPoint(FMath::FloorToInt(C.X / Fc), FMath::FloorToInt(C.Y / Fc)));
			for (const FIntPoint& K : Under) for (int32 dy = -1; dy <= 1; dy++) for (int32 dx = -1; dx <= 1; dx++) Blocked.Add(K + FIntPoint(dx, dy));
			TArray<FVector> Fp; TArray<FColor> Fcol;
			B->FloorMade = PhoneTwin::FillFloorHoles(FloorPts, FloorCols, Blocked, Hash, FP, 4241u, Fp, Fcol);
			for (const FPhoneTwinExhBuild::FShape& S : B->Shapes)
				for (int32 i = 0; i < S.FillPos.Num(); i++) { FLidarPointCloudPoint Q = FLidarPointCloudPoint(FVector3f(S.FillPos[i])); Q.Color = S.FillCol[i]; Q.ClassificationID = S.FillCls[i]; B->Fill.Add(Q); }
			for (int32 i = 0; i < Fp.Num(); i++) { FLidarPointCloudPoint Q = FLidarPointCloudPoint(FVector3f(Fp[i])); Q.Color = Fcol[i]; Q.ClassificationID = PhoneTwin::ExhFormClass(.3, 0); B->Fill.Add(Q); }
			if (!B->DumpDir.IsEmpty())
			{
				PhoneTwinWritePly(B->DumpDir / TEXT("fill.ply"), B->Fill);
				if (B->Points.IsValid()) PhoneTwinWritePly(B->DumpDir / TEXT("scan.ply"), *B->Points);
			}
		}
		if (!B->WebDir.IsEmpty()) PhoneTwinWriteWeb(*B);
		B->FillMs = (FPlatformTime::Seconds() - TF) * 1000.0;
		for (const PhoneTwin::FExhMesh& M : B->Meshes) B->Verts += M.Pos.Num();
		B->Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		AsyncTask(ENamedThreads::GameThread, [Weak, Gen, B]() { if (APhoneTwinScanActor* A = Weak.Get()) A->ApplyExhibitionBuild(Gen, B); });
	});
}

void APhoneTwinScanActor::ApplyExhibitionBuild(uint32 Gen, TSharedPtr<FPhoneTwinExhBuild> B)
{
	if (Gen != ExhGen || !bExhibitionMode) return;
	bExhBuilding = false;
	if (!B->WebDir.IsEmpty())   // baking for the web: scan after scan, then done
	{
		for (const FPhoneTwinLocalScan& S : FPhoneTwinSync::LocalScans())
			if (!IFileManager::Get().FileExists(*(B->WebDir / (S.Id + TEXT(".exhraw")))) && !ExhWebTried.Contains(S.Id)) { ExhWebTried.Add(S.Id); ScanId = S.Id; LoadScan(S.Id); return; }
		UE_LOG(LogPhoneTwinExh, Log, TEXT("web bake finished"));
		FPlatformMisc::RequestExit(false);
		return;
	}
	ClearExhibitionScene();
	const bool bPoints = B->bPoints && bExhPointCloud;
	ExhSetupCloudLook();
	UMaterialInterface* SurfMat = PhoneTwin::GetExhSurfaceMaterial();
	UMaterialInterface* DustMat = PhoneTwin::GetExhDustMaterial();
	ExhSurfaceMID = SurfMat ? UMaterialInstanceDynamic::Create(SurfMat, this) : nullptr;
	ExhFloorMID = SurfMat ? UMaterialInstanceDynamic::Create(SurfMat, this) : nullptr;
	ExhDustMID = DustMat ? UMaterialInstanceDynamic::Create(DustMat, this) : nullptr;
	UMaterialInterface* BitsMat = bPoints ? PhoneTwin::GetExhBitsMaterial() : nullptr;
	ExhBitsMID = BitsMat ? UMaterialInstanceDynamic::Create(BitsMat, this) : nullptr;

	// the point cloud: the dust grid as a texture, and the points made in the holes as a second cloud with the same look
	if (bPoints)
	{
		if (B->Visible.Num())
		{
			ExhScanData = ULidarPointCloud::CreateFromData(B->Visible, false);   // the scan without what a mirror reflected
			if (Cloud && ExhScanData) Cloud->SetPointCloud(ExhScanData);
		}
		ExhVol = MoveTemp(B->Vol);
		if (ExhVol.IsValid())
		{
			if (!ExhRevealTex || ExhRevealTex->GetSizeX() != ExhVol.W || ExhRevealTex->GetSizeY() != ExhVol.H)
			{
				ExhRevealTex = UTexture2D::CreateTransient(ExhVol.W, ExhVol.H, PF_B8G8R8A8);
				ExhRevealTex->SRGB = false; ExhRevealTex->Filter = TF_Bilinear; ExhRevealTex->AddressX = TA_Clamp; ExhRevealTex->AddressY = TA_Clamp;
				ExhRevealTex->NeverStream = true;
				ExhRevealTex->UpdateResource();
			}
			ExhUploadReveal(true);
			for (UMaterialInstanceDynamic* Mid : { ExhPointsMID.Get(), ExhFillMID.Get(), ExhBitsMID.Get() }) if (Mid) Mid->SetTextureParameterValue(TEXT("PT_Reveal"), ExhRevealTex);
		}
		if (B->Fill.Num())
		{
			ExhFillData = ULidarPointCloud::CreateFromData(B->Fill, false);
			ExhFillCloud = NewObject<ULidarPointCloudComponent>(this, MakeUniqueObjectName(this, ULidarPointCloudComponent::StaticClass(), TEXT("ExhFillCloud")));
			ExhFillCloud->SetupAttachment(Cloud);   // the same frame as the scan's points
			ExhFillCloud->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			ExhFillCloud->RegisterComponent();
			ExhFillCloud->SetPointCloud(ExhFillData);
			if (ExhFillMID) ExhFillCloud->SetMaterial(0, ExhFillMID);
			ExhFillCloud->ScalingMethod = PointScaling;
			ExhFormLook(ExhFillCloud);
			ExhFillCloud->SetVisibility(ExhFillMode > 0);
		}
		SetPointSize(PointSize);
	}
	auto NewMesh = [this](const TCHAR* Name)
	{
		UProceduralMeshComponent* M = NewObject<UProceduralMeshComponent>(this, MakeUniqueObjectName(this, UProceduralMeshComponent::StaticClass(), Name));
		M->SetupAttachment(ExhRoot);
		M->bUseAsyncCooking = true;
		M->RegisterComponent();
		return M;
	};

	// the objects: drawn (section 0, dust per vertex in TexCoord0) and their collision of exactly that shape (section 1, not drawn)
	int32 Made = 0;
	for (int32 s = 0; s < B->Shapes.Num(); s++)
	{
		if (!B->bOk[s]) continue;
		PhoneTwin::FExhMesh& Mesh = B->Meshes[s];
		UProceduralMeshComponent* PM = NewMesh(TEXT("ExhObject"));
		PM->bUseComplexAsSimpleCollision = true;
		if (bPoints && !B->Shapes[s].bShell)
		{
			// the point cloud shows the object: its shape stays as collision only (the camera keeps clear of it)
			PM->CreateMeshSection(0, Mesh.Pos, Mesh.Tri, Mesh.Nrm, TArray<FVector2D>(), TArray<FColor>(), TArray<FProcMeshTangent>(), true);
			PM->SetMeshSectionVisible(0, false);
			PM->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			PM->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			PM->SetCastShadow(false);
			PM->ComponentTags.Add(*FString::Printf(TEXT("PhoneTwinObject_%d"), Objects.IsValidIndex(B->Shapes[s].Obj) ? Objects[B->Shapes[s].Obj].Id : 0));
			ExhMeshes.Add(PM);
			FExhObj X; X.Obj = B->Shapes[s].Obj; X.Box = Mesh.Box;
			X.Voxels = MoveTemp(B->Shapes[s].Voxels); X.Guess = B->Shapes[s].Guess; X.Made = B->Shapes[s].FillPos.Num();
			ExhObjs.Add(MoveTemp(X));
			Made++;
			continue;
		}
		if (B->Shapes[s].bShell)
		{
			// walls / floor / ceiling drawn in the editor: the room stays dark, but they keep their collision (not for the camera)
			PM->CreateMeshSection(0, Mesh.Pos, Mesh.Tri, Mesh.Nrm, TArray<FVector2D>(), TArray<FColor>(), TArray<FProcMeshTangent>(), true);
			PM->SetMeshSectionVisible(0, false);
			PM->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			PM->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			PM->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
			PM->SetCastShadow(false);
			ExhMeshes.Add(PM);
			FExhObj X; X.Obj = B->Shapes[s].Obj; X.bShell = true; X.Box = Mesh.Box;
			ExhObjs.Add(MoveTemp(X));
			continue;
		}
		TArray<FVector2D> UV; UV.Init(FVector2D::ZeroVector, Mesh.Pos.Num());
		PM->CreateMeshSection(0, Mesh.Pos, Mesh.Tri, Mesh.Nrm, UV, Mesh.Col, TArray<FProcMeshTangent>(), false);
		PM->CreateMeshSection(1, Mesh.Pos, Mesh.Tri, Mesh.Nrm, TArray<FVector2D>(), TArray<FColor>(), TArray<FProcMeshTangent>(), true);
		PM->SetMeshSectionVisible(1, false);
		if (ExhSurfaceMID) { PM->SetMaterial(0, ExhSurfaceMID); PM->SetMaterial(1, ExhSurfaceMID); }
		PM->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		PM->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		PM->SetCastShadow(true);
		PM->ComponentTags.Add(*FString::Printf(TEXT("PhoneTwinObject_%d"), Objects.IsValidIndex(B->Shapes[s].Obj) ? Objects[B->Shapes[s].Obj].Id : 0));
		ExhMeshes.Add(PM);
		FExhObj X; X.Obj = B->Shapes[s].Obj; X.Pos = Mesh.Pos; X.UV = MoveTemp(UV); X.Box = Mesh.Box;
		X.Dust.Init(Mesh.Pos.Num());
		ExhObjs.Add(MoveTemp(X));
		Made++;
	}

	// the floor: dark, dusty, it catches the visitor's light (the point cloud has its own floor)
	if (!bPoints)
	{
		const FBox Fb = ScanBounds.ExpandBy(FVector(450, 450, 0));
		const double Z = FloorZ - .5;
		const TArray<FVector> V = { FVector(Fb.Min.X, Fb.Min.Y, Z), FVector(Fb.Max.X, Fb.Min.Y, Z), FVector(Fb.Max.X, Fb.Max.Y, Z), FVector(Fb.Min.X, Fb.Max.Y, Z) };
		const TArray<int32> T = { 0, 2, 1, 0, 3, 2 };   // wound for an upward face
		TArray<FVector> N; N.Init(FVector::UpVector, 4);
		TArray<FVector2D> UV; UV.Init(FVector2D::ZeroVector, 4);
		TArray<FColor> C; C.Init(FColor(20, 20, 20), 4);
		ExhFloor = NewMesh(TEXT("ExhFloor"));
		ExhFloor->CreateMeshSection(0, V, T, N, UV, C, TArray<FProcMeshTangent>(), false);
		if (ExhFloorMID) ExhFloor->SetMaterial(0, ExhFloorMID);
		ExhFloor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}

	// dust: motes in the air and on the objects (each a camera-facing quad made in the material from one point)
	{
		FRandomStream Rng(7919 + (int32)Gen);
		TArray<FVector> V, N; TArray<FVector2D> UV0, UV1; TArray<int32> T;
		auto Mote = [&](const FVector& P, const FVector& Nr, float Seed, float Kind)
		{
			const int32 b = V.Num();
			for (int32 c = 0; c < 4; c++) { V.Add(P); N.Add(Nr); UV1.Add(FVector2D(Seed, Kind)); }
			UV0.Add(FVector2D(-1, -1)); UV0.Add(FVector2D(1, -1)); UV0.Add(FVector2D(1, 1)); UV0.Add(FVector2D(-1, 1));
			T.Append({ b, b + 1, b + 2, b, b + 2, b + 3 });
		};
		const FBox Room = ScanBounds.ExpandBy(FVector(60, 60, 0));
		const double Top = FMath::Max(ScanBounds.Max.Z, FloorZ + 240.0);
		for (int32 i = 0; i < ExhAirDust; i++)
			Mote(FVector(Rng.FRandRange(Room.Min.X, Room.Max.X), Rng.FRandRange(Room.Min.Y, Room.Max.Y), Rng.FRandRange(FloorZ + 3.0, Top)), FVector::UpVector, Rng.FRand(), 0.f);
		int64 AllV = 0; for (int32 s = 0; s < B->Shapes.Num(); s++) if (B->bOk[s] && !B->Shapes[s].bShell) AllV += B->Meshes[s].Pos.Num();
		for (int32 s = 0; s < B->Shapes.Num() && AllV > 0; s++)
		{
			const PhoneTwin::FExhMesh& M = B->Meshes[s];
			if (!B->bOk[s] || B->Shapes[s].bShell) continue;
			const int32 Count = (int32)(ExhSurfaceDust * (bPoints ? .25 : 1.0) * (double)M.Pos.Num() / AllV);   // the point cloud is dusty itself
			for (int32 k = 0; k < Count; k++)
			{
				const int32 v = Rng.RandRange(0, M.Pos.Num() - 1);
				Mote(M.Pos[v] + M.Nrm[v] * .8, M.Nrm[v], Rng.FRand(), 1.f);
			}
		}
		if (V.Num())
		{
			ExhDust = NewMesh(TEXT("ExhDust"));
			ExhDust->CreateMeshSection(0, V, T, N, UV0, UV1, TArray<FVector2D>(), TArray<FVector2D>(), TArray<FColor>(), TArray<FProcMeshTangent>(), false);
			if (ExhDustMID) ExhDust->SetMaterial(0, ExhDustMID);
			ExhDust->SetCastShadow(false);
			ExhDust->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			ExhDust->SetBoundsScale(1.3f);
		}
		// the visitor's light: one more quad (kind 2) that follows the tracked point; two loose points keep its bounds large
		V.Reset(); N.Reset(); UV0.Reset(); UV1.Reset(); T.Reset();
		Mote(FVector::ZeroVector, FVector::UpVector, .5f, 2.f);
		for (const FVector& Far : { FVector(90), FVector(-90) }) { V.Add(Far); N.Add(FVector::UpVector); UV0.Add(FVector2D::ZeroVector); UV1.Add(FVector2D(.5, 2)); }
		ExhHalo = NewMesh(TEXT("ExhLightQuad"));
		ExhHalo->CreateMeshSection(0, V, T, N, UV0, UV1, TArray<FVector2D>(), TArray<FVector2D>(), TArray<FColor>(), TArray<FProcMeshTangent>(), false);
		if (ExhDustMID) ExhHalo->SetMaterial(0, ExhDustMID);
		ExhHalo->SetCastShadow(false);
		ExhHalo->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}

	// bits: squares in the points' colours that come loose from what is bare (full interaction). Each sits on one point of the
	// scan (or a made one) and has no size until then.
	if (bPoints && ExhBitsMID && ExhBits > 0 && B->Points.IsValid())
	{
		const TArray<FLidarPointCloudPoint>& Scan = B->Visible.Num() ? B->Visible : *B->Points;
		const int32 Total = Scan.Num() + B->Fill.Num();
		if (Total > 0)
		{
			FRandomStream Rng(104729 + (int32)Gen);
			TArray<FVector> V, N; TArray<FVector2D> UV0, UV1; TArray<FColor> Col; TArray<int32> T;
			V.Reserve(ExhBits * 4); N.Reserve(ExhBits * 4); UV0.Reserve(ExhBits * 4); UV1.Reserve(ExhBits * 4); Col.Reserve(ExhBits * 4); T.Reserve(ExhBits * 6);
			for (int32 i = 0; i < ExhBits; i++)
			{
				// squares of a light or strong colour only: a dark one in front of something bright looks like a hole
				const float Pick = Rng.FRand();   // 2 = hanging in front of the object, 1 = large, 0 = small
				const FVector2D Sd(Rng.FRand(), Pick < .0008f ? 2.0 : Pick < .012f ? 1.0 : 0.0);
				const int32 Least = Sd.Y > .5 ? 120 : 80;
				int32 k = 0;
				for (int32 Try = 0; Try < 8; Try++)
				{
					k = Rng.RandRange(0, Total - 1);
					const FColor& Cq = k < Scan.Num() ? Scan[k].Color : B->Fill[k - Scan.Num()].Color;
					if (FMath::Max3(Cq.R, Cq.G, Cq.B) >= Least) break;
				}
				const FLidarPointCloudPoint& Q = k < Scan.Num() ? Scan[k] : B->Fill[k - Scan.Num()];
				const FVector P(Q.Location);
				FVector Out = B->RoomCentre - P; Out.Z *= .3;   // into the room: off the walls and the furniture along them
				Out = (Out.GetSafeNormal() + FVector(0, 0, .55)).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
				const int32 b = V.Num();
				for (int32 j = 0; j < 4; j++) { V.Add(P); N.Add(Out); UV1.Add(Sd); Col.Add(Q.Color); }
				UV0.Add(FVector2D(-1, -1)); UV0.Add(FVector2D(1, -1)); UV0.Add(FVector2D(1, 1)); UV0.Add(FVector2D(-1, 1));
				T.Append({ b, b + 1, b + 2, b, b + 2, b + 3 });
			}
			ExhBitsMesh = NewMesh(TEXT("ExhBits"));
			ExhBitsMesh->CreateMeshSection(0, V, T, N, UV0, UV1, TArray<FVector2D>(), TArray<FVector2D>(), Col, TArray<FProcMeshTangent>(), false);
			ExhBitsMesh->SetMaterial(0, ExhBitsMID);
			ExhBitsMesh->SetCastShadow(false);
			ExhBitsMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			ExhBitsMesh->SetBoundsScale(1.3f);
			ExhBitsMesh->SetVisibility(false);
		}
	}

	// lights: the visitor (moves, casts shadows) and a soft fill that only comes up for the review
	auto NewLight = [this](const TCHAR* Name)
	{
		UPointLightComponent* L = NewObject<UPointLightComponent>(this, MakeUniqueObjectName(this, UPointLightComponent::StaticClass(), Name));
		L->SetupAttachment(ExhRoot);
		L->SetMobility(EComponentMobility::Movable);
		L->SetIntensityUnits(ELightUnits::Candelas);
		L->SetIntensity(0.f);
		L->SetLightColor(FLinearColor::White);
		L->bUseInverseSquaredFalloff = true;
		L->RegisterComponent();
		return L;
	};
	if (!bPoints)   // the points light themselves (their material knows where the visitor's light is)
	{
		ExhLight = NewLight(TEXT("ExhVisitorLight"));
		ExhLight->SetAttenuationRadius(ExhLightRadius); ExhLight->SetSourceRadius(6.f); ExhLight->SetSoftSourceRadius(12.f); ExhLight->SetCastShadows(true);
		ExhLight->SetRelativeLocation(ExhLightPos);
		ExhFill = NewLight(TEXT("ExhReviewLight"));
		const FVector Sz = ScanBounds.GetSize();
		ExhFill->SetAttenuationRadius(FMath::Max3(Sz.X, Sz.Y, 300.0) * 1.6); ExhFill->SetSourceRadius(60.f); ExhFill->SetCastShadows(false);
		ExhFill->SetRelativeLocation(ScanBounds.GetCenter() + FVector(0, 0, 160));
	}

	int32 Shells = 0; for (const FExhObj& X : ExhObjs) if (X.bShell) Shells++;
	// what each object became (the log has every one; the status line counts them)
	TMap<FString, int32> KindCount;
	for (const FPhoneTwinExhBuild::FShape& S : B->Shapes)
	{
		if (S.bShell) continue;
		const FString W = PhoneTwin::ExhShapeWord(S.Kind, FString());
		KindCount.FindOrAdd(W)++;
		UE_LOG(LogPhoneTwinExh, Log, TEXT("  %s -> %s (%s)%s%s"), *S.Name, *PhoneTwin::ExhShapeWord(S.Kind, S.Style), *S.Info,
			S.Guess.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" · 예측 이름 %s"), *S.Guess), bPoints ? *FString::Printf(TEXT(" · 채운 점 %d"), S.FillPos.Num()) : TEXT(""));
	}
	FString Kinds; for (const TPair<FString, int32>& K : KindCount) Kinds += FString::Printf(TEXT("%s%s %d"), Kinds.IsEmpty() ? TEXT("") : TEXT(" · "), *K.Key, K.Value);
	if (bPoints)
	{
		const bool bMat = ExhPointsMID != nullptr;
		ExhStatus = FString::Printf(TEXT("점구름 %s개%s + 사물의 형태에 맞춰 깐 점 %s개 (사물 %s · 바닥 %s) · 사물 %d개 (%s)%s · 먼지 격자 %d×%d×%d (%.1f cm) · %.0f ms%s"),
			*FText::AsNumber(PointCount).ToString(), B->Hidden ? *FString::Printf(TEXT(" (거울에 비친 점 %s개 숨김)"), *FText::AsNumber(B->Hidden).ToString()) : TEXT(""), *FText::AsNumber(B->Fill.Num()).ToString(), *FText::AsNumber(B->Fill.Num() - B->FloorMade).ToString(), *FText::AsNumber(B->FloorMade).ToString(),
			Made, *Kinds, ExhFillMode == 0 ? TEXT(" · 채우기 꺼짐") : TEXT(""), ExhVol.N.X, ExhVol.N.Y, ExhVol.N.Z, ExhVol.Cell, B->Ms,
			bMat && DustMat ? TEXT("") : TEXT(" · ⚠ 전시용 머티리얼 없음 (PhoneTwin.SaveMaterial 후 다시 패키징)"));
	}
	else
		ExhStatus = FString::Printf(TEXT("사물 %d개 (%s)%s · 꼭짓점 %s개 · 먼지 %s개 · %.0f ms%s"), Made, *Kinds, Shells ? *FString::Printf(TEXT(" (+ 벽·바닥 %d개는 콜리전만)"), Shells) : TEXT(""), *FText::AsNumber(B->Verts).ToString(),
			*FText::AsNumber(ExhAirDust + ExhSurfaceDust).ToString(), B->Ms, SurfMat && DustMat ? TEXT("") : TEXT(" · ⚠ 전시용 머티리얼 없음 (PhoneTwin.SaveMaterial 후 다시 패키징)"));
	UE_LOG(LogPhoneTwinExh, Log, TEXT("exhibition scene of %s: %s"), *LoadedScanId, *ExhStatus);
	if (ExhPhase == EExhPhase::Visiting) for (FExhObj& X : ExhObjs) X.bDirty = true;
}

// ------------------------------------------------------------------------------------------------ every frame
void APhoneTwinScanActor::TickExhibition(float Dt)
{
	const double Now = GetWorld()->GetTimeSeconds();
	// the visitor's light glides after the tracked point (a UWB tag jitters by centimetres)
	if (bTracking)
	{
		if (!bExhLightInit) { ExhLightPos = TrackerPos; bExhLightInit = true; }
		ExhLightPos = FMath::Lerp(ExhLightPos, TrackerPos, 1.0 - FMath::Exp(-Dt / .12));
	}
	ExhFade = FMath::FInterpConstantTo(ExhFade, bTracking ? 1.f : 0.f, Dt, 1.2f);

	// the visit: starts when someone is tracked, ends when they are gone (at once when the phone stops its walking test)
	if (bTracking) { ExhLostSince = -1; if (ExhSeenSince < 0) ExhSeenSince = Now; }
	else { ExhSeenSince = -1; if (ExhLostSince < 0) ExhLostSince = Now; }
	if (ExhPhase != EExhPhase::Visiting && bTracking && Now - ExhSeenSince > .3) ExhStartVisit();
	else if (ExhPhase == EExhPhase::Visiting && !bTracking && Now - ExhLostSince > (IsStarted() ? (double)ExhEndSeconds : .5)) ExhEndVisit();
	ExhReview = FMath::FInterpConstantTo(ExhReview, ExhPhase == EExhPhase::Review ? 1.f : 0.f, Dt, .6f);
	if (ExhPhase == EExhPhase::Visiting && bTracking && (ExhPathTimer += Dt) > .25) { ExhPathTimer = 0; ExhPath.Add(TrackerPos); }

	ExhUpdateDust(Dt);
	// once every 10 s in the log: frames per second and how much of the room is bare (for checking a new PC or projector)
	ExhFpsFrames++; ExhFpsTime += Dt;
	if (ExhFpsTime >= 10.0)
	{
		UE_LOG(LogPhoneTwinExh, Log, TEXT("exhibition: %.0f fps · %s · bare voxels %d · full %.0f%% · game %.1f render %.1f gpu %.1f ms"), ExhFpsFrames / ExhFpsTime,
			ExhPhase == EExhPhase::Visiting ? TEXT("visiting") : ExhPhase == EExhPhase::Review ? TEXT("review") : TEXT("waiting"), ExhVol.Active.Num(), ExhFull * 100.f,
			FPlatformTime::ToMilliseconds(GGameThreadTime), FPlatformTime::ToMilliseconds(GRenderThreadTime), FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
		ExhFpsFrames = 0; ExhFpsTime = 0;
	}

	// the object the hand is at: the camera moves in on it (let go 20 cm further out, after 1.2 s; another object must be 10 cm closer)
	if (ExhPhase == EExhPhase::Visiting && bTracking)
	{
		int32 Best = -1; double BestD = 1e12;
		for (int32 i = 0; i < ExhObjs.Num(); i++)
		{
			const FExhObj& X = ExhObjs[i];
			if (X.bShell || !Objects.IsValidIndex(X.Obj)) continue;
			if (Objects[X.Obj].HandD < BestD) { BestD = Objects[X.Obj].HandD; Best = i; }
		}
		const double Cur = ExhObjs.IsValidIndex(ExhFocus) && Objects.IsValidIndex(ExhObjs[ExhFocus].Obj) ? Objects[ExhObjs[ExhFocus].Obj].HandD : 1e12;
		if (Cur < ExhZoomDistance + 20.0) ExhFocusSeen = Now;
		if (ExhFocus >= 0 && Now - ExhFocusSeen > 1.2) ExhFocus = -1;
		if (Best >= 0 && BestD < ExhZoomDistance && (ExhFocus < 0 || (Best != ExhFocus && BestD < Cur - 10.0))) { ExhFocus = Best; ExhFocusSeen = Now; }
	}
	else ExhFocus = -1;

	ExhZoom = FMath::FInterpTo(ExhZoom, ExhFocus >= 0 ? 1.f : 0.f, Dt, 2.f);
	if (ExhLight) { ExhLight->SetRelativeLocation(ExhLightPos + FVector(0, 0, 30)); ExhLight->SetIntensity(ExhLightIntensity * ExhFade * FMath::Lerp(1.f, .55f, ExhZoom)); }   // held a little above the hand (softer up close), so what it uncovers is not burnt white
	if (ExhHalo) { ExhHalo->SetRelativeLocation(ExhLightPos); ExhHalo->SetVisibility(ExhFade > .01f); }
	if (ExhFill) ExhFill->SetIntensity(FMath::Max(2.f * ExhReview, bExhPreview ? 14.f : 0.f));   // preview: bright enough to see every shape
	const float Time = (float)FMath::Fmod(Now, 10000.0);
	if (ExhSurfaceMID)
	{
		ExhSurfaceMID->SetVectorParameterValue(TEXT("PT_SA"), FLinearColor(ExhReview, Time, 1.f, .45f));
		ExhSurfaceMID->SetVectorParameterValue(TEXT("PT_SB"), FLinearColor(1.2f, 0, 0, 0));
	}
	if (ExhFloorMID)
	{
		ExhFloorMID->SetVectorParameterValue(TEXT("PT_SA"), FLinearColor(0, Time, .14f, 0));
		ExhFloorMID->SetVectorParameterValue(TEXT("PT_SB"), FLinearColor(0, 0, 0, 0));
	}
	if (ExhDustMID)
	{
		ExhTouchLight(ExhDustMID, true);
		const FTransform& T = GetActorTransform();
		const FVector L = T.TransformPosition(ExhLightPos), H = T.TransformPosition(Probe);
		ExhDustMID->SetVectorParameterValue(TEXT("PT_DL"), FLinearColor(L.X, L.Y, L.Z, 170.f * FMath::Max(.05f, ExhFade)));
		ExhDustMID->SetVectorParameterValue(TEXT("PT_DH"), FLinearColor(H.X, H.Y, H.Z, ExhSweep));
		// at full interaction the grey motes and the visitor's light step back: the object's own colours are the light
		const float Fu = UsingExhPoints() ? ExhFullEase() : 0.f;
		ExhDustMID->SetVectorParameterValue(TEXT("PT_DT"), FLinearColor(Time, .35f, ExhDustBrightness * (1.f - .6f * Fu), ExhDustLitGain * ExhFade * (1.f - .95f * Fu)));
		ExhDustMID->SetVectorParameterValue(TEXT("PT_DX"), FLinearColor(FMath::Lerp(34.f, 16.f, ExhZoom) * (1.f - .45f * Fu), ExhFade * FMath::Lerp(1.f, .45f, ExhZoom) * (1.f - .6f * Fu), 0, 1));   // smaller and softer up close
	}
	if (UsingExhPoints()) ExhUpdatePointParams();
	ExhUpdateCamera(Dt);
	ExhUpdateOverlay();
}

double APhoneTwinScanActor::ExhTouchFront() const
{
	if (ExhTouchGain <= 0 || !GetWorld()) return 0;
	double F = 0; const double Now = GetWorld()->GetTimeSeconds();
	for (const PhoneTwin::FTouchWave& W : Waves)
	{
		const double Age = Now - W.Start;
		if (W.Amp > 0 && Age >= 0 && Age < ExhTouchSeconds) F = FMath::Max(F, ExhTouchReach * FMath::Pow(Age / ExhTouchSeconds, 1.0 / 1.15));   // GExhTouchLight's front
	}
	return F;
}

void APhoneTwinScanActor::ExhTouchLight(UMaterialInstanceDynamic* M, bool bWorld) const
{
	if (!M || !GetWorld()) return;
	static const FName WName[4] = { TEXT("PT_W0"), TEXT("PT_W1"), TEXT("PT_W2"), TEXT("PT_W3") };
	const double Now = GetWorld()->GetTimeSeconds(), Life = ExhTouchSeconds * 1.45 + ExhTouchLinger * 4.0;
	FLinearColor Amps(0, 0, 0, 0);
	for (int32 k = 0; k < 4; k++)
	{
		const PhoneTwin::FTouchWave& W = Waves[k];
		const double Age = Now - W.Start;
		const bool bOn = ExhTouchGain > 0 && W.Amp > 0 && Age >= 0 && Age < Life;
		const FVector At = bWorld ? GetActorTransform().TransformPosition(FVector(W.At)) : FVector(W.At);
		M->SetVectorParameterValue(WName[k], FLinearColor(At.X, At.Y, At.Z, bOn ? (float)Age : -1.f));
		Amps.Component(k) = bOn ? W.Amp : 0.f;
	}
	M->SetVectorParameterValue(TEXT("PT_WA"), Amps);
	M->SetVectorParameterValue(TEXT("PT_WP"), FLinearColor(ExhTouchReach, ExhTouchSeconds, ExhTouchLinger, ExhTouchGain));
}

void APhoneTwinScanActor::ExhUpdatePointParams()
{
	if (!ExhPointsMID || !Cloud) return;
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	const FTransform& T = Cloud->GetComponentTransform();
	const FVector O = T.GetLocation();
	FLinearColor A(0, 0, 0, 4), Bv(1, 1, 1, 1), C(0, 0, 0, 0);   // no grid yet: all dust
	if (ExhVol.IsValid() && ExhRevealTex) ExhVol.Params(A, Bv, C);
	const float Time = (float)FMath::Fmod(Now, 10000.0);
	const float K = ExhPointK(), Fu = ExhFullShown();
	if (ExhShadeMID) ExhShadeMID->SetVectorParameterValue(TEXT("PT_ED"), FLinearColor(ExhDepthShade * (1.f - .4f * Fu * ExhDream), 1.5f, 1.f, Fu));
	if (ExhBitsMID) ExhBitsMID->SetVectorParameterValue(TEXT("PT_BB"), FLinearColor(Fu, ExhBitsDrift, ExhBitsSize * K, ExhBitsGain));
	if (ExhBitsMesh) ExhBitsMesh->SetVisibility(Fu > .01f);
	// the object in the hand: at full interaction it is lit as a form and the rest steps back
	if (ExhObjs.IsValidIndex(ExhFocus) && ExhObjs[ExhFocus].Box.IsValid)
	{
		const FVector Fc = ExhObjs[ExhFocus].Box.GetCenter(), Fe = ExhObjs[ExhFocus].Box.GetExtent() + FVector(5.0);
		const float Dt = GetWorld() ? GetWorld()->GetDeltaSeconds() : 0.f;
		const bool bSnap = ExhFull < .02f || ExhFocusHalf.IsZero();
		ExhFocusMid = bSnap ? Fc : FMath::VInterpTo(ExhFocusMid, Fc, Dt, 2.5f);
		ExhFocusHalf = bSnap ? Fe : FMath::VInterpTo(ExhFocusHalf, Fe, Dt, 2.5f);
	}
	const FLinearColor Fb(ExhFocusMid.X, ExhFocusMid.Y, ExhFocusMid.Z, ExhFocusHalf.IsZero() ? 0.f : ExhFullEase() * (1.f - ExhReview) * ExhFocusLight), Fh(ExhFocusHalf.X, ExhFocusHalf.Y, ExhFocusHalf.Z, 0);
	for (int32 k = 0; k < 3; k++)
	{
		UMaterialInstanceDynamic* M = k == 2 ? ExhBitsMID.Get() : k ? ExhFillMID.Get() : ExhPointsMID.Get();
		if (!M) continue;
		ExhTouchLight(M, false);
		M->SetVectorParameterValue(TEXT("PT_EG"), FLinearColor(Fu, ExhFullSaturation, ExhFullContrast, ExhFullTone));
		M->SetVectorParameterValue(TEXT("PT_FB"), Fb);
		M->SetVectorParameterValue(TEXT("PT_FH"), Fh);
		M->SetVectorParameterValue(TEXT("PT_EF"), FLinearColor(ExhFormShade, ExhFormEdges, 0, 0));
		M->SetVectorParameterValue(TEXT("PT_EX"), FLinearColor(ExhDream, ExhShineShare, ExhShineGain, ExhScatterCm));
		M->SetVectorParameterValue(TEXT("PT_EP"), FLinearColor(ExhDustPointCm * K, ExhBarePointCm * K, ExhGrainCm * K, ExhFullGlow));
		M->SetVectorParameterValue(TEXT("PT_Org"), FLinearColor(O.X, O.Y, O.Z, FMath::DegreesToRadians(T.Rotator().Yaw)));
		M->SetVectorParameterValue(TEXT("PT_RV0"), A);
		M->SetVectorParameterValue(TEXT("PT_RV1"), Bv);
		M->SetVectorParameterValue(TEXT("PT_RV2"), C);
		// review: the whole room a little lighter, so what was uncovered sits in it; preview: every point bare
		M->SetVectorParameterValue(TEXT("PT_EA"), FLinearColor(ExhReview, Time, bExhPreview ? 1.f : 0.f, ExhFillMode == 2 ? 1.f : 0.f));
		M->SetVectorParameterValue(TEXT("PT_EB"), FLinearColor(ExhPointDust * (1.f + .8f * ExhReview), ExhPointDustLit, ExhPointGain, ExhEdgeGlow));
		M->SetVectorParameterValue(TEXT("PT_EL"), FLinearColor(ExhLightPos.X, ExhLightPos.Y, ExhLightPos.Z + 30.0, ExhLightRadius * .35f));
		M->SetVectorParameterValue(TEXT("PT_EH"), FLinearColor(k == 1 ? 1.f : 0.f, ExhFade, ExhDustStir, ExhPointGamma));
	}
}

void APhoneTwinScanActor::ExhUploadReveal(bool bAll)
{
	if (!ExhRevealTex || !ExhVol.IsValid()) return;
	FIntVector Lo, Hi;
	const bool bDirty = ExhVol.TakeDirty(Lo, Hi);
	if (bAll)
	{
		// the whole atlas in one go (a new grid, a new visitor)
		uint8* Data = (uint8*)FMemory::Malloc(ExhVol.Tex.Num());
		FMemory::Memcpy(Data, ExhVol.Tex.GetData(), ExhVol.Tex.Num());
		FUpdateTextureRegion2D* R = new FUpdateTextureRegion2D(0, 0, 0, 0, ExhVol.W, ExhVol.H);
		ExhRevealTex->UpdateTextureRegions(0, 1, R, ExhVol.W * 4, 4, Data, [](uint8* D, const FUpdateTextureRegion2D* Rg) { FMemory::Free(D); delete Rg; });
		return;
	}
	if (!bDirty) return;
	// what changed: one rectangle per z slice, packed one under the other
	const int32 Wd = Hi.X - Lo.X + 1, Ht = Hi.Y - Lo.Y + 1, Nz = Hi.Z - Lo.Z + 1;
	uint8* Data = (uint8*)FMemory::Malloc((SIZE_T)Wd * Ht * Nz * 4);
	FUpdateTextureRegion2D* Regions = new FUpdateTextureRegion2D[Nz];
	for (int32 k = 0; k < Nz; k++)
	{
		const int32 Z = Lo.Z + k;
		const int32 Tx = (Z % ExhVol.TilesX) * ExhVol.N.X + Lo.X, Ty = (Z / ExhVol.TilesX) * ExhVol.N.Y + Lo.Y;
		for (int32 y = 0; y < Ht; y++) FMemory::Memcpy(Data + (SIZE_T)((k * Ht + y) * Wd) * 4, &ExhVol.Tex[((Ty + y) * ExhVol.W + Tx) * 4], Wd * 4);
		Regions[k] = FUpdateTextureRegion2D(Tx, Ty, 0, k * Ht, Wd, Ht);
	}
	ExhRevealTex->UpdateTextureRegions(0, Nz, Regions, Wd * 4, 4, Data, [](uint8* D, const FUpdateTextureRegion2D* Rg) { FMemory::Free(D); delete[] Rg; });
}

void APhoneTwinScanActor::ExhUpdateDust(float Dt)
{
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bVisit = ExhPhase == EExhPhase::Visiting && bTracking;
	if (UsingExhPoints())
	{
		// the point cloud: the dust is one grid over the whole room. The hand sweeps it wherever it goes (objects, walls,
		// the floor); the longer it stays at an object, the wider it sweeps; what it left settles back after a while.
		float Sweep = 0; double Radius = ExhRevealStart; bool bAt = false, bHeld = ExhTouchGain <= 0;
		for (FExhObj& X : ExhObjs)
		{
			if (!Objects.IsValidIndex(X.Obj) || X.bShell) continue;
			const double D = bVisit ? Objects[X.Obj].HandD : 1e12;
			if (D < ExhZoomDistance) { if (X.NearSince < 0) X.NearSince = Now; X.NearSec += Dt; } else X.NearSince = -1;
			if (D <= ContactDistance) X.ContactSec += Dt;
			const double Grow = X.NearSince < 0 ? 0.0 : FMath::Clamp((Now - X.NearSince) / FMath::Max(.1f, ExhRevealGrowSeconds), 0.0, 1.0);
			const double R = FMath::Lerp((double)ExhRevealStart, (double)FMath::Max(ExhRevealStart, ExhRevealRadius), Grow);
			Radius = FMath::Max(Radius, R);
			if (D < R)
			{
				X.LastNear = Now; Sweep = 1; bAt = true;
				if (Sounds.IsValidIndex(X.Obj) && Sounds[X.Obj].bLit) X.bHeld = true;
				bHeld |= X.bHeld;
			}
			else X.bHeld = false;
		}
		// the hand touched an object and stays: towards full interaction (it fades in 3 s when the hand leaves)
		ExhFull = FMath::Clamp(ExhFull + (bAt && bHeld ? Dt / FMath::Max(.5f, ExhFullSeconds) : -Dt / 3.f), 0.f, 1.f);
		if (bAt) Radius = FMath::Lerp(Radius, FMath::Max(Radius, (double)ExhFullRadius), (double)ExhFullEase());
		// a touch: the dust comes off as far as its light has spread, not all at once
		const double Front = ExhTouchFront();
		if (Front > 0) Radius = FMath::Min(Radius, FMath::Max((double)ExhRevealRadius, Front));
		if (bVisit && Sweep == 0)
		{
			FVector Np;
			if (!Grid.IsEmpty() && Grid.Nearest(Probe, Radius, -1e9, Np) < Radius) Sweep = 1;   // a wall, the floor
		}
		// 30 times a second (as the texture is sent): a wide sweep goes through half a million voxels
		if ((ExhSweepDt += Dt) >= 1.0 / 30.0)
		{
			if (bVisit) ExhVol.Sweep(Probe, Radius, ExhSweepDt, 5.0, Now);
			// the hand stays: the dust comes off the whole object, outwards from the hand
			if (bAt && ExhFull > 0 && ExhObjs.IsValidIndex(ExhFocus) && ExhObjs[ExhFocus].Box.IsValid)
			{
				const double Whole = ExhFullEase() * (ExhObjs[ExhFocus].Box.GetSize().Size() + 40.0) * 1.25;
				ExhVol.SweepOf(ExhObjs[ExhFocus].Voxels, Probe, Front > 0 ? FMath::Min(Whole, Front * 1.1) : Whole, ExhSweepDt, 5.0, Now);
			}
			if (!bExhPreview) ExhVol.Settle(ExhSweepDt, ExhRefillSeconds, ExhRefillDelay, Now);
			ExhSweepDt = 0;
		}
		ExhSweep = FMath::FInterpTo(ExhSweep, Sweep, Dt, Sweep > ExhSweep ? 6.f : 1.2f);
		if ((ExhRevealUpload += Dt) >= 1.0 / 30.0) { ExhRevealUpload = 0; ExhUploadReveal(false); }
		if ((ExhShareTimer += Dt) >= .25) { ExhShareTimer = 0; for (FExhObj& X : ExhObjs) if (!X.bShell) X.Share = ExhShare(X); }
		return;
	}
	float Sweep = 0;
	for (FExhObj& X : ExhObjs)
	{
		if (!Objects.IsValidIndex(X.Obj) || X.bShell) continue;
		const double D = bVisit ? Objects[X.Obj].HandD : 1e12;   // hand to the object's surface (MeasureObjects, while tracking)
		if (D < ExhZoomDistance) { if (X.NearSince < 0) X.NearSince = Now; X.NearSec += Dt; } else X.NearSince = -1;
		if (D <= ContactDistance) X.ContactSec += Dt;
		// the longer the hand stays, the wider it sweeps
		const double Grow = X.NearSince < 0 ? 0.0 : FMath::Clamp((Now - X.NearSince) / FMath::Max(.1f, ExhRevealGrowSeconds), 0.0, 1.0);
		const double Radius = FMath::Lerp((double)ExhRevealStart, (double)FMath::Max(ExhRevealStart, ExhRevealRadius), Grow);
		if (D < Radius)
		{
			X.LastNear = Now; Sweep = 1;
			if (X.Box.ComputeSquaredDistanceToPoint(Probe) < Radius * Radius && X.Dust.Sweep(X.Pos, Probe, Radius, Dt, 5.0)) X.bDirty = true;
		}
		else if (bExhPreview)
		{
			if (X.Dust.Now.Num() && X.Dust.Now[0] < 1.f) { for (float& V : X.Dust.Now) V = 1.f; for (float& V : X.Dust.Ever) V = 1.f; X.Dust.bAny = true; X.bDirty = true; }
		}
		else if (Now - X.LastNear > ExhRefillDelay && X.Dust.Settle(Dt, ExhRefillSeconds)) X.bDirty = true;   // the dust settles back
	}
	ExhSweep = FMath::FInterpTo(ExhSweep, Sweep, Dt, Sweep > ExhSweep ? 6.f : 1.2f);
	// the dust of the meshes that changed, 20 times a second (only TexCoord0 is new; the collision section is not touched)
	if ((ExhUploadTimer += Dt) < .05) return;
	ExhUploadTimer = 0;
	for (int32 i = 0; i < ExhObjs.Num() && i < ExhMeshes.Num(); i++)
	{
		FExhObj& X = ExhObjs[i];
		if (!X.bDirty || !ExhMeshes[i] || X.bShell) continue;
		X.bDirty = false;
		for (int32 v = 0; v < X.UV.Num(); v++) X.UV[v] = FVector2D(X.Dust.Now[v], X.Dust.Ever[v]);
		ExhMeshes[i]->UpdateMeshSection(0, X.Pos, TArray<FVector>(), X.UV, TArray<FColor>(), TArray<FProcMeshTangent>());
	}
}

void APhoneTwinScanActor::ExhStartVisit()
{
	const double Now = GetWorld()->GetTimeSeconds();
	ExhPhase = EExhPhase::Visiting; ExhVisitStart = Now; ExhVisitEnd = Now;
	ExhPath.Reset(); ExhFocus = -1; ExhSavedFile.Reset(); ExhFull = 0;
	for (PhoneTwin::FTouchWave& W : Waves) if (Now - W.Start > 1.0) W = PhoneTwin::FTouchWave();
	for (FExhObj& X : ExhObjs) { X.Dust.Clear(); X.bDirty = true; X.NearSec = X.ContactSec = 0; X.NearSince = -1; X.LastNear = -1e9; X.Share = 0; }
	if (ExhVol.IsValid()) { ExhVol.SetAll(false); ExhUploadReveal(true); }   // the point cloud: all under dust again, the record cleared
	UE_LOG(LogPhoneTwinExh, Log, TEXT("visit started (%s)"), *InputText());
}

void APhoneTwinScanActor::ExhEndVisit()
{
	const double Now = GetWorld()->GetTimeSeconds();
	ExhPhase = EExhPhase::Review;
	ExhVisitEnd = ExhLostSince >= 0 ? ExhLostSince : Now;   // the visit ended when the visitor was last seen
	ExhFocus = -1;
	for (FExhObj& X : ExhObjs) if (!X.bShell) X.Share = ExhShare(X);
	ExhSaveVisit();
	int32 Touched = 0; for (const FExhObj& X : ExhObjs) if (!X.bShell && ExhTouched(X, X.Share)) Touched++;
	UE_LOG(LogPhoneTwinExh, Log, TEXT("visit ended: %.0f s, %d objects touched, saved %s"), ExhVisitEnd - ExhVisitStart, Touched, *ExhSavedFile);
}

void APhoneTwinScanActor::ExhShowReview(bool bShow)
{
	if (ExhPhase == EExhPhase::Visiting) return;
	ExhPhase = bShow && ExhVisitEnd > ExhVisitStart ? EExhPhase::Review : EExhPhase::Waiting;
}

void APhoneTwinScanActor::ExhSaveVisit()
{
	// <Saved>/PhoneTwinExhibition/visit_<scan>_<time>.json: seconds, every object's time near / in touch and how much dust came off, the walk
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
	const FDateTime End = FDateTime::Now();
	J->SetStringField(TEXT("scan"), LoadedScanId);
	J->SetStringField(TEXT("ended"), End.ToIso8601());
	J->SetNumberField(TEXT("seconds"), FMath::RoundToDouble((ExhVisitEnd - ExhVisitStart) * 10.0) / 10.0);
	J->SetStringField(TEXT("input"), InputText());
	TArray<TSharedPtr<FJsonValue>> Objs;
	for (const FExhObj& X : ExhObjs)
	{
		if (!Objects.IsValidIndex(X.Obj) || X.bShell) continue;
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetNumberField(TEXT("id"), Objects[X.Obj].Id);
		O->SetStringField(TEXT("name"), Objects[X.Obj].Name);
		if (!X.Guess.IsEmpty()) O->SetStringField(TEXT("predictedName"), X.Guess);
		O->SetNumberField(TEXT("nearSeconds"), FMath::RoundToDouble(X.NearSec * 10.0) / 10.0);
		O->SetNumberField(TEXT("contactSeconds"), FMath::RoundToDouble(X.ContactSec * 10.0) / 10.0);
		O->SetNumberField(TEXT("uncoveredPercent"), FMath::RoundToDouble(ExhShare(X) * 1000.0) / 10.0);
		Objs.Add(MakeShared<FJsonValueObject>(O));
	}
	J->SetArrayField(TEXT("objects"), Objs);
	TArray<TSharedPtr<FJsonValue>> Path;
	for (const FVector& P : ExhPath)   // room frame R, metres
	{
		TArray<TSharedPtr<FJsonValue>> Q = { MakeShared<FJsonValueNumber>(FMath::RoundToDouble(P.X) / 100.0), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(-P.Y) / 100.0), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(P.Z) / 100.0) };
		Path.Add(MakeShared<FJsonValueArray>(Q));
	}
	J->SetArrayField(TEXT("path"), Path);
	FString Out; FJsonSerializer::Serialize(J, TJsonWriterFactory<>::Create(&Out));
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("PhoneTwinExhibition") / FString::Printf(TEXT("visit_%s_%s.json"), *LoadedScanId, *End.ToString(TEXT("%Y%m%d_%H%M%S"))));
	if (FFileHelper::SaveStringToFile(Out, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) ExhSavedFile = File;
}

// ------------------------------------------------------------------------------------------------ camera
void APhoneTwinScanActor::ExhUpdateCamera(float Dt)
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController(); if (!PC) return;
	const bool bBlendingHere = PC->PlayerCameraManager && PC->PlayerCameraManager->PendingViewTarget.Target == this;
	if (PC->GetViewTarget() != this && !bBlendingHere) PC->SetViewTarget(this);
	if (!OverviewCamera->IsActive()) { OverviewCamera->SetActive(true); TrackerCamera->SetActive(false); }
	if (!SetupWidget.IsValid())
	{
		if (PC->IsInputKeyDown(EKeys::Q)) OverviewYaw -= 70.f * Dt;
		if (PC->IsInputKeyDown(EKeys::E)) OverviewYaw += 70.f * Dt;
		if (PC->IsInputKeyDown(EKeys::Z) || PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)) OverviewDistance /= PC->IsInputKeyDown(EKeys::Z) ? FMath::Pow(1.8f, Dt) : 1.1f;
		if (PC->IsInputKeyDown(EKeys::X) || PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)) OverviewDistance *= PC->IsInputKeyDown(EKeys::X) ? FMath::Pow(1.8f, Dt) : 1.1f;
		OverviewDistance = FMath::Clamp(OverviewDistance, .3f, 6.f);
	}
	const FVector Size = ScanBounds.GetSize(), Center = ScanBounds.GetCenter();
	const double Span = FMath::Max3(Size.X, Size.Y, 300.0);
	FVector WantAim = ScanBounds.GetCenter(), WantPos = WantAim; float WantFov = 55.f;
	const bool bFocus = ExhFocus >= 0 && ExhObjs.IsValidIndex(ExhFocus) && Objects.IsValidIndex(ExhObjs[ExhFocus].Obj);
	if (ExhPhase == EExhPhase::Review)
	{
		// after the visit: slowly around the whole room
		OverviewYaw += ExhOrbitDegPerSec * Dt;
		const FRotator Rot(-52.f, OverviewYaw, 0);
		WantAim = Center; WantPos = Center - Rot.Vector() * Span * OverviewDistance * 1.05;
	}
	else if (bFocus)
	{
		// the hand is at an object: in close, looking over the visitor's shoulder at the spot the hand is working on
		const FExhObj& X = ExhObjs[ExhFocus];
		const FVector Near = Objects[X.Obj].HandNear;
		const double Fu = UsingExhPoints() ? ExhFullEase() : 0.0;   // full interaction: more of the object in view, drifting slowly around it
		WantAim = FMath::Lerp(FMath::Lerp(Near, ExhLightPos, .5), X.Box.GetCenter(), .55 * Fu);
		ExhFocusPt = FMath::VInterpTo(ExhFocusPt, Near, Dt, 2.5f);
		FVector Dir = Near - ExhLightPos; Dir.Z = 0;
		if (Dir.SizeSquared() < 25.0) { Dir = ExhCamAim - ExhCamPos; Dir.Z = 0; }
		Dir = Dir.GetSafeNormal(UE_SMALL_NUMBER, FVector(1, 0, 0));
		Dir = FRotator(0, 14.0 * Fu * FMath::Sin(GetWorld()->GetTimeSeconds() * .17), 0).RotateVector(Dir);
		const double Ext = FMath::Min(X.Box.GetExtent().GetMax(), 70.0);
		const double Dist = FMath::Clamp(Ext * 2.4 + 90.0, 130.0, 280.0) * (1.0 + .1 * Fu + .08 * Fu * FMath::Sin(GetWorld()->GetTimeSeconds() * .13));
		// over the visitor's shoulder; if an object stands in the way, higher up, and never behind it (each object's own collision)
		const FTransform& AT = GetActorTransform();
		double BestFree = -1;
		bool bDone = false;
		for (const double Side : { 0.0, 35.0, -35.0, 70.0, -70.0 })
		{
			const FVector D2 = FRotator(0, Side, 0).RotateVector(Dir);
			for (const double Deg : { 30.0, 48.0, 66.0 })
			{
				const double Pitch = FMath::DegreesToRadians(Deg);
				const FVector Ray = D2 * FMath::Cos(Pitch) - FVector(0, 0, FMath::Sin(Pitch));
				const FVector Cand = WantAim - Ray * Dist;
				double Free = Dist;
				for (int32 m = 0; m < ExhMeshes.Num() && m < ExhObjs.Num(); m++)
				{
					if (ExhObjs[m].bShell || !ExhMeshes[m]) continue;
					// from the visitor's light (outside every object) to the camera; a start inside a shape is not a block
					FHitResult Hit;
					const FVector From = ExhLightPos + (Cand - ExhLightPos).GetSafeNormal() * 5.0;
					if (ExhMeshes[m]->SweepComponent(Hit, AT.TransformPosition(From), AT.TransformPosition(Cand), FQuat::Identity, FCollisionShape::MakeSphere(10.f), true) && !Hit.bStartPenetrating)
						Free = FMath::Min(Free, FVector::Dist(WantAim, AT.InverseTransformPosition(Hit.Location)));
				}
				if (Free > BestFree + 1.0) { BestFree = Free; WantPos = WantAim - Ray * FMath::Max(120.0, Free - 15.0); }
				if (Free >= Dist) { bDone = true; break; }
			}
			if (bDone) break;
		}
		// a large object (a bed) at full interaction: a wider view, not a camera further back (that would end up in the wall)
		WantFov = 44.f + 14.f * (float)(Fu * FMath::Clamp((X.Box.GetExtent().GetMax() - 70.0) / 40.0, 0.0, 1.0));
	}
	else
	{
		// the room from above; while someone walks it leans towards their light, while waiting it turns very slowly
		if (ExhPhase == EExhPhase::Waiting) OverviewYaw += 2.f * Dt;
		const FRotator Rot(-OverviewPitch, OverviewYaw, 0);
		WantAim = ExhPhase == EExhPhase::Visiting && bExhLightInit ? FMath::Lerp(Center, FVector(ExhLightPos.X, ExhLightPos.Y, Center.Z), .4) : Center;
		WantPos = WantAim - Rot.Vector() * Span * OverviewDistance * .92;
	}
	if (!bExhCamInit) { ExhCamPos = WantPos; ExhCamAim = WantAim; ExhFov = WantFov; bExhCamInit = true; }
	const float Speed = bFocus ? 1.7f : 1.1f;
	ExhCamPos = FMath::VInterpTo(ExhCamPos, WantPos, Dt, Speed);
	ExhCamAim = FMath::VInterpTo(ExhCamAim, WantAim, Dt, Speed * 1.6f);
	ExhFov = FMath::FInterpTo(ExhFov, WantFov, Dt, Speed);
	const FTransform& T = GetActorTransform();
	FRotator LookAt = (ExhCamAim - ExhCamPos).Rotation();
	if (UsingExhPoints()) LookAt.Roll += 1.6f * ExhFullEase() * ExhZoom * FMath::Sin((float)FMath::Fmod(GetWorld()->GetTimeSeconds(), 10000.0) * .21f);
	OverviewCamera->SetWorldLocationAndRotation(T.TransformPosition(ExhCamPos), T.TransformRotation(LookAt.Quaternion()));
	OverviewCamera->SetFieldOfView(ExhFov);
	// focus on what the hand is at; everything nearer or further goes soft: a little on the whole room, some when a touch begins,
	// melting at full interaction
	if (!bFocus) ExhFocusPt = FMath::VInterpTo(ExhFocusPt, ExhCamAim, Dt, 1.5f);
	FPostProcessSettings& S = OverviewCamera->PostProcessSettings;
	const float Fu = UsingExhPoints() ? ExhFullEase() * ExhZoom : 0.f;
	const bool bBlur = UsingExhPoints() && ExhFocusStop > 0.f;
	const float Stop = FMath::Max(.05f, ExhFocusStop), Close = FMath::Lerp(FMath::Loge(Stop * 5.f), FMath::Loge(Stop), Fu);
	S.bOverride_DepthOfFieldFocalDistance = S.bOverride_DepthOfFieldFstop = S.bOverride_DepthOfFieldMinFstop = S.bOverride_DepthOfFieldSensorWidth = S.bOverride_DepthOfFieldBladeCount = bBlur;
	S.DepthOfFieldFocalDistance = bBlur ? (float)FMath::Max(30.0, FVector::DotProduct(ExhFocusPt - ExhCamPos, (ExhCamAim - ExhCamPos).GetSafeNormal())) : 0.f;
	S.DepthOfFieldFstop = FMath::Exp(FMath::Lerp(FMath::Loge(Stop * 5.f), Close, ExhZoom));
	S.BloomIntensity = FMath::Lerp(1.5f, 2.6f, Fu); S.BloomThreshold = FMath::Lerp(1.f, .5f, Fu);
	S.bOverride_BloomSizeScale = true; S.BloomSizeScale = FMath::Lerp(4.f, 7.f, Fu);
	S.bOverride_SceneFringeIntensity = true; S.SceneFringeIntensity = .7f * Fu;
	S.DepthOfFieldMinFstop = S.DepthOfFieldFstop; S.DepthOfFieldSensorWidth = 36.f; S.DepthOfFieldBladeCount = 8;   // wide open: round
}

// ------------------------------------------------------------------------------------------------ overlay
void APhoneTwinScanActor::ExhUpdateOverlay()
{
	using namespace PhoneTwin;
	const double Now = GetWorld()->GetTimeSeconds();
	FExhOverlayFrame& F = ExhFrame;
	F = FExhOverlayFrame();
	F.bOn = true;
	F.Phase = (int32)ExhPhase;
	F.Seconds = (float)(ExhPhase == EExhPhase::Visiting ? Now - ExhVisitStart : ExhPhase == EExhPhase::Review ? ExhVisitEnd - ExhVisitStart : 0.0);

	// what the camera sees, worked out from the camera set this frame (horizontal field of view, like the camera)
	UGameViewportClient* VP = GetWorld()->GetGameViewport();
	FVector2D VS(1600, 900); if (VP) VP->GetViewportSize(VS);
	const FTransform CT = OverviewCamera->GetComponentTransform();
	const FVector CL = CT.GetLocation(), Fw = CT.GetUnitAxis(EAxis::X), Rt = CT.GetUnitAxis(EAxis::Y), Up = CT.GetUnitAxis(EAxis::Z);
	const double Tn = FMath::Tan(FMath::DegreesToRadians(OverviewCamera->FieldOfView) * .5), Aspect = VS.X / FMath::Max(1.0, VS.Y);
	const FTransform& T = GetActorTransform();
	auto Project = [&](const FVector& ActorP, FVector2f& Out)
	{
		const FVector D = T.TransformPosition(ActorP) - CL;
		const double X = FVector::DotProduct(D, Fw);
		if (X < 5.0) return false;
		Out = FVector2f((float)(.5 + .5 * FVector::DotProduct(D, Rt) / X / Tn), (float)(.5 - .5 * FVector::DotProduct(D, Up) / X / Tn * Aspect));
		return Out.X > -.3f && Out.X < 1.3f && Out.Y > -.3f && Out.Y < 1.3f;
	};

	// visitor -> objects: thin lines with the distance (hand to the object's surface) written on them
	if (ExhPhase == EExhPhase::Visiting && bTracking)
	{
		FVector2f A;
		F.bLight = Project(ExhLightPos, A); F.Light = A;
		TArray<TPair<double, int32>> Near;
		for (int32 i = 0; i < ExhObjs.Num(); i++)
			if (!ExhObjs[i].bShell && Objects.IsValidIndex(ExhObjs[i].Obj) && Objects[ExhObjs[i].Obj].HandD < ExhLineRange) Near.Add({ Objects[ExhObjs[i].Obj].HandD, i });
		Near.Sort([](const TPair<double, int32>& X, const TPair<double, int32>& Y) { return X.Key < Y.Key; });
		for (int32 k = 0; k < Near.Num() && k < 8 && F.bLight; k++)
		{
			const FObjectUE& O = Objects[ExhObjs[Near[k].Value].Obj];
			FExhLine L; L.A = A;
			if (!Project(O.HandNear, L.B)) continue;
			const double D = Near[k].Key;
			L.Value = D < 100.0 ? FString::Printf(TEXT("%.1f cm"), D) : FString::Printf(TEXT("%.2f m"), D / 100.0);
			L.Alpha = (float)(.18 + .82 * FMath::Pow(FMath::Clamp(1.0 - D / ExhLineRange, 0.0, 1.0), 1.3));
			L.bFocus = Near[k].Value == ExhFocus;
			if (UsingExhPoints()) L.Alpha *= 1.f - (L.bFocus ? .3f : .65f) * ExhFullEase();   // the lines step back when the picture is at its fullest
			L.Name = ExhObjName(ExhObjs[Near[k].Value]);
			F.Lines.Add(L);
		}
		if (ExhFocus >= 0 && ExhObjs.IsValidIndex(ExhFocus) && Objects.IsValidIndex(ExhObjs[ExhFocus].Obj))
		{
			const FExhObj& X = ExhObjs[ExhFocus];
			F.Focus = FString::Printf(TEXT("ZOOM  ·  %s  ·  %.1f cm  ·  먼지 걷힘 %.0f%%"), *ExhObjName(X), Objects[X.Obj].HandD, (UsingExhPoints() ? X.Share : X.Dust.EverShare()) * 100.f);
		}
	}

	// after the visit: the walk on the floor, the seconds, what was touched and uncovered
	if (ExhPhase == EExhPhase::Review)
	{
		const FVector* Prev = nullptr;
		for (const FVector& P : ExhPath)
		{
			FVector2f S;
			if ((Prev && FVector::Dist2D(*Prev, P) > 300.0) || !Project(FVector(P.X, P.Y, FloorZ + 1.0), S)) F.Path.Add(FVector2f(-1, -1));
			else F.Path.Add(S);
			Prev = &P;
		}
		struct FRow { FString Name; double Near, Contact; float Share; };
		TArray<FRow> Rows;
		int32 Shown = 0;
		for (const FExhObj& X : ExhObjs)
		{
			if (X.bShell || !Objects.IsValidIndex(X.Obj)) continue;
			Shown++;
			const float Share = UsingExhPoints() ? X.Share : X.Dust.EverShare();
			if (ExhTouched(X, Share)) Rows.Add({ ExhObjName(X), X.NearSec, X.ContactSec, Share });   // touched: dust came off, or the hand was on it
		}
		Rows.Sort([](const FRow& A, const FRow& B) { return A.Share > B.Share || (A.Share == B.Share && A.Near > B.Near); });
		F.ReviewTitle = FString::Printf(TEXT("%d초 머묾   ·   만진 사물 %d / %d"), FMath::FloorToInt(F.Seconds), Rows.Num(), Shown);
		for (int32 i = 0; i < Rows.Num() && i < 12; i++)
			F.Review.Add(FString::Printf(TEXT("%s   —   다가감 %.1f초  ·  닿음 %.1f초  ·  먼지 걷힘 %.0f%%"), *Rows[i].Name, Rows[i].Near, Rows[i].Contact, Rows[i].Share * 100.f));
		if (Rows.IsEmpty()) F.Review.Add(TEXT("만진 사물이 없습니다"));
		F.Review.Add(TEXT(""));
		F.Review.Add(TEXT("먼지가 걷힌 자리만 제 색으로 남아 있습니다 · 다음 관객이 들어오면 새로 시작"));
		if (!ExhSavedFile.IsEmpty()) F.Review.Add(TEXT("기록: ") + FPaths::GetCleanFilename(ExhSavedFile));
	}

	// what TouchDesigner sends to Unreal (the values on show), or Unreal's own while TouchDesigner is silent
	const bool bTdLive = Now - TdLastTime < 1.5;
	if (TdSocket) F.Data.Add(FString::Printf(TEXT("TOUCHDESIGNER → UNREAL   :%d   %s"), TdInPort, bTdLive ? *FString::Printf(TEXT("●  %.0f msg/s"), TdRate) : TEXT("○  no signal")));
	else F.Data.Add(TEXT("TOUCHDESIGNER → UNREAL   (off)"));
	if (const FTdValue* Au = bTdLive ? Td(TEXT("/td/audience")) : nullptr)
	{
		if (Au->Num.Num() >= 5)
		{
			F.Data.Add(FString::Printf(TEXT("audience   x %+.3f   y %+.3f   z %+.3f  m"), Au->Num[0], Au->Num[1], Au->Num[2]));
			const FTdValue* En = Td(TEXT("/td/energy"));
			F.Data.Add(FString::Printf(TEXT("speed %.2f m/s   heading %+.0f°   energy %.2f"), Au->Num[3], Au->Num[4], En && En->Num.Num() ? En->Num[0] : 0.0));
		}
		if (const FTdValue* Ne = Td(TEXT("/td/nearest")))
			if (Ne->Num.Num() >= 4) F.Data.Add(FString::Printf(TEXT("nearest   #%d %s   prox %.2f   %.0f cm"), (int32)Ne->Num[0], Ne->Str.Num() ? *Ne->Str[0] : TEXT(""), Ne->Num[2], Ne->Num[3]));
	}
	else if (bTracking)
	{
		const FVector R = TrackerRoomM();
		F.Data.Add(FString::Printf(TEXT("unreal     x %+.3f   y %+.3f   z %+.3f  m"), R.X, R.Y, R.Z));
	}
	if (const FTdValue* Uw = bTdLive ? Td(TEXT("/td/uwb")) : nullptr)
		if (Uw->Num.Num() >= 5) F.Data.Add(FString::Printf(TEXT("uwb (TD)   %.1f  %.1f  %.1f   %.0f Hz   %.2f s ago"), Uw->Num[0], Uw->Num[1], Uw->Num[2], Uw->Num[3], Uw->Num[4]));
	F.Data.Add(TEXT("input   ") + InputText());

	const TCHAR* PhaseText = ExhPhase == EExhPhase::Visiting ? TEXT("VISITING") : ExhPhase == EExhPhase::Review ? TEXT("AFTER THE VISIT") : TEXT("WAITING FOR A VISITOR");
	const TCHAR* PhaseKo = ExhPhase == EExhPhase::Visiting ? TEXT("체험 중") : ExhPhase == EExhPhase::Review ? TEXT("지난 체험 — 다음 관객이 오면 새로 시작") : TEXT("관객을 기다리는 중");
	F.Status = FString::Printf(TEXT("EXHIBITION  ·  %s\n%s"), PhaseText, PhaseKo);
	if (bExhBuilding || ExhObjs.IsEmpty()) F.Status += TEXT("\n") + ExhStatus;
	if (bExhPreview) F.Status += TEXT("\n미리보기: 먼지를 모두 걷은 모습") + FString(ExhFillMode == 2 ? TEXT(" · 흰 점 = 사물의 형태에 맞춰 깐 점") : TEXT(""));
	else if (ExhFillMode == 2) F.Status += TEXT("\n흰 점 = 사물의 형태에 맞춰 깐 점");
	if (ExhPhase == EExhPhase::Waiting && !IsStarted()) F.Status += TEXT("\n휴대폰에서 '걷기 테스트 시작'을 누르면 시작합니다");
	F.Hint = TEXT("P 전시 모드  ·  R 지난 체험  ·  U 정보  ·  Q E 회전  ·  Z X 거리  ·  F6 설정  ·  ESC 종료");
}

void APhoneTwinScanActor::ExhApplyPostProcess()
{
	for (UCameraComponent* C : { TrackerCamera.Get(), OverviewCamera.Get() })
	{
		if (!C) continue;
		FPostProcessSettings& S = C->PostProcessSettings;
		const bool bOn = bExhibitionMode;
		// darkness stays dark (no local exposure lift), the light blooms, a little grain
		S.bOverride_LocalExposureShadowContrastScale = bOn; S.LocalExposureShadowContrastScale = 1.f;
		S.bOverride_LocalExposureHighlightContrastScale = bOn; S.LocalExposureHighlightContrastScale = 1.f;
		S.bOverride_FilmGrainIntensity = bOn; S.FilmGrainIntensity = .12f;
		if (bOn)
		{
			S.bOverride_BloomIntensity = true; S.BloomIntensity = 1.5f;
			S.bOverride_BloomThreshold = true; S.BloomThreshold = 1.f;
			S.bOverride_VignetteIntensity = true; S.VignetteIntensity = .75f;
		}
		else S.bOverride_DepthOfFieldFocalDistance = S.bOverride_DepthOfFieldFstop = S.bOverride_DepthOfFieldMinFstop = S.bOverride_DepthOfFieldSensorWidth = S.bOverride_DepthOfFieldBladeCount = S.bOverride_BloomSizeScale = S.bOverride_SceneFringeIntensity = false;
		S.WeightedBlendables.Array.Reset();
		if (bOn && UsingExhPoints() && ExhShadeMID) S.AddBlendable(ExhShadeMID.Get(), 1.f);
	}
	// how large a blurred highlight may get (share of the screen's width; the engine's own limit is .025)
	// every point drawn (the renderer's own budget starts at 500 000 and thins the rest out)
	if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("r.LidarPointBudget"))) V->Set(bExhibitionMode ? 4000000 : 0, ECVF_SetByCode);
	const TPair<const TCHAR*, float> Limits[] = { { TEXT("r.DOF.Kernel.MaxForegroundRadius"), .028f }, { TEXT("r.DOF.Kernel.MaxBackgroundRadius"), .04f } };
	for (const TPair<const TCHAR*, float>& L : Limits)
		if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(L.Key)) V->Set(bExhibitionMode ? L.Value : .025f, ECVF_SetByCode);
}
