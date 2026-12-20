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
		TArray<FVector> Points;                                  // its own scan points (worker)
		PhoneTwin::EExhShape Kind = PhoneTwin::EExhShape::Cells; FString Style, Info;   // what it was drawn as (worker)
	};
	TArray<FShape> Shapes;
	TSharedPtr<const TArray<FLidarPointCloudPoint>> Points;
	double FloorZ = 0; int32 Smooth = 3; bool bFit = true; FVector RoomCentre = FVector::ZeroVector;
	FString DumpDir;                                             // -PhoneTwinExhDump=<dir>: each shape as OBJ, fitted and old, for comparing
	TArray<PhoneTwin::FExhMesh> Meshes; TArray<bool> bOk;
	double Ms = 0; int64 Verts = 0;
};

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

static FAutoConsoleCommandWithWorldAndArgs GPhoneTwinExhCmd(TEXT("PhoneTwin.Exhibition"), TEXT("PhoneTwin.Exhibition 0|1 — exhibition mode: solid objects under dust, the visitor as a light (no argument = toggle)"),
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
		if (Cloud) Cloud->SetVisibility(false);
		ExhPhase = EExhPhase::Waiting; ExhFade = 0; ExhReview = 0; ExhSweep = 0; ExhFocus = -1;
		bExhCamInit = false; bExhLightInit = false; ExhSeenSince = ExhLostSince = -1;
		BuildExhibition();
	}
	else
	{
		if (ExhOverlay.IsValid() && VP) VP->RemoveViewportWidgetContent(ExhOverlay.ToSharedRef());
		ExhOverlay.Reset();
		ExhGen++;   // a build still running is dropped
		bExhBuilding = false;
		ClearExhibitionScene();
		if (Cloud) Cloud->SetVisibility(true);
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
	if (!bOn) for (FExhObj& X : ExhObjs) if (!X.bShell) { X.Dust.Clear(); X.bDirty = true; }   // the dust is back
}

void APhoneTwinScanActor::SetExhFittedShapes(bool bOn)
{
	bExhFittedShapes = bOn;
	if (bExhibitionMode) BuildExhibition();
}

void APhoneTwinScanActor::ClearExhibitionScene()
{
	for (UProceduralMeshComponent* M : ExhMeshes) if (M) M->DestroyComponent();
	ExhMeshes.Reset(); ExhObjs.Reset();
	for (UProceduralMeshComponent* M : { ExhFloor.Get(), ExhDust.Get(), ExhHalo.Get() }) if (M) M->DestroyComponent();
	ExhFloor = ExhDust = ExhHalo = nullptr;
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
	FParse::Value(FCommandLine::Get(), TEXT("PhoneTwinExhDump="), B->DumpDir);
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
		if (B->Points.IsValid())
			for (const FLidarPointCloudPoint& P : *B->Points)
			{
				const FVector L(P.Location);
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
						S.Points.Add(L);
						continue;
					}
					if (!CellBox[s].IsInside(L)) continue;
					const double Cs = S.CellSize, Reach2 = FMath::Square(Cs * .75);
					const FIntVector K(FMath::FloorToInt(L.X / Cs), FMath::FloorToInt(L.Y / Cs), FMath::FloorToInt(L.Z / Cs));
					bool bIn = false;
					for (int32 dz = -1; dz <= 1 && !bIn; dz++) for (int32 dy = -1; dy <= 1 && !bIn; dy++) for (int32 dx = -1; dx <= 1 && !bIn; dx++)
						if (const FVector* C = CellKeys[s].Find(K + FIntVector(dx, dy, dz))) bIn = FVector::DistSquared(*C, L) <= Reach2;
					if (bIn) S.Points.Add(L);
				}
			}
		for (int32 s = 0; s < B->Shapes.Num(); s++)
			for (const FIntVector& K : SphereCells[s]) B->Shapes[s].Cells.Add(FVector(K) * 3.0 + FVector(1.5));
		CellKeys.Empty();
		B->Meshes.SetNum(B->Shapes.Num());
		B->bOk.Init(false, B->Shapes.Num());
		if (!B->DumpDir.IsEmpty()) IFileManager::Get().MakeDirectory(*B->DumpDir, true);
		ParallelFor(B->Shapes.Num(), [&B, &Colors](int32 s)
		{
			FPhoneTwinExhBuild::FShape& S = B->Shapes[s];
			if (S.bShell)   // walls only need their collision: a coarser grid, no colours
			{
				B->bOk[s] = PhoneTwin::BuildShapeMesh(S.Cells, S.CellSize, nullptr, 1, B->Meshes[s], 400000);
				return;
			}
			// the shape its name says, fitted to its scan points; the blob of its cells when that does not work out
			FString Style;
			const PhoneTwin::EExhShape Kind = B->bFit ? PhoneTwin::ExhShapeFor(S.Name, S.Label, Style) : PhoneTwin::EExhShape::Cells;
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
			if (!B->DumpDir.IsEmpty() && B->bOk[s])
			{
				PhoneTwinWriteObj(B->DumpDir / FString::Printf(TEXT("%d_new.obj"), S.Id), B->Meshes[s]);
				FFileHelper::SaveStringToFile(FString::Printf(TEXT("%s · %s"), *PhoneTwin::ExhShapeWord(S.Kind, S.Style), *S.Info), *(B->DumpDir / FString::Printf(TEXT("%d_new.txt"), S.Id)), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			}
			S.Points.Empty();
		});
		for (const PhoneTwin::FExhMesh& M : B->Meshes) B->Verts += M.Pos.Num();
		B->Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		AsyncTask(ENamedThreads::GameThread, [Weak, Gen, B]() { if (APhoneTwinScanActor* A = Weak.Get()) A->ApplyExhibitionBuild(Gen, B); });
	});
}

void APhoneTwinScanActor::ApplyExhibitionBuild(uint32 Gen, TSharedPtr<FPhoneTwinExhBuild> B)
{
	if (Gen != ExhGen || !bExhibitionMode) return;
	bExhBuilding = false;
	ClearExhibitionScene();
	UMaterialInterface* SurfMat = PhoneTwin::GetExhSurfaceMaterial();
	UMaterialInterface* DustMat = PhoneTwin::GetExhDustMaterial();
	ExhSurfaceMID = SurfMat ? UMaterialInstanceDynamic::Create(SurfMat, this) : nullptr;
	ExhFloorMID = SurfMat ? UMaterialInstanceDynamic::Create(SurfMat, this) : nullptr;
	ExhDustMID = DustMat ? UMaterialInstanceDynamic::Create(DustMat, this) : nullptr;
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

	// the floor: dark, dusty, it catches the visitor's light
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
			const int32 Count = (int32)(ExhSurfaceDust * (double)M.Pos.Num() / AllV);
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
	ExhLight = NewLight(TEXT("ExhVisitorLight"));
	ExhLight->SetAttenuationRadius(ExhLightRadius); ExhLight->SetSourceRadius(6.f); ExhLight->SetSoftSourceRadius(12.f); ExhLight->SetCastShadows(true);
	ExhLight->SetRelativeLocation(ExhLightPos);
	ExhFill = NewLight(TEXT("ExhReviewLight"));
	const FVector Sz = ScanBounds.GetSize();
	ExhFill->SetAttenuationRadius(FMath::Max3(Sz.X, Sz.Y, 300.0) * 1.6); ExhFill->SetSourceRadius(60.f); ExhFill->SetCastShadows(false);
	ExhFill->SetRelativeLocation(ScanBounds.GetCenter() + FVector(0, 0, 160));

	int32 Shells = 0; for (const FExhObj& X : ExhObjs) if (X.bShell) Shells++;
	// what each object became (the log has every one; the status line counts them)
	TMap<FString, int32> KindCount;
	for (const FPhoneTwinExhBuild::FShape& S : B->Shapes)
	{
		if (S.bShell) continue;
		const FString W = PhoneTwin::ExhShapeWord(S.Kind, FString());
		KindCount.FindOrAdd(W)++;
		UE_LOG(LogPhoneTwinExh, Log, TEXT("  %s -> %s (%s)"), *S.Name, *PhoneTwin::ExhShapeWord(S.Kind, S.Style), *S.Info);
	}
	FString Kinds; for (const TPair<FString, int32>& K : KindCount) Kinds += FString::Printf(TEXT("%s%s %d"), Kinds.IsEmpty() ? TEXT("") : TEXT(" · "), *K.Key, K.Value);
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
		const FTransform& T = GetActorTransform();
		const FVector L = T.TransformPosition(ExhLightPos), H = T.TransformPosition(Probe);
		ExhDustMID->SetVectorParameterValue(TEXT("PT_DL"), FLinearColor(L.X, L.Y, L.Z, 170.f * FMath::Max(.05f, ExhFade)));
		ExhDustMID->SetVectorParameterValue(TEXT("PT_DH"), FLinearColor(H.X, H.Y, H.Z, ExhSweep));
		ExhDustMID->SetVectorParameterValue(TEXT("PT_DT"), FLinearColor(Time, .35f, ExhDustBrightness, ExhDustLitGain * ExhFade));
		ExhDustMID->SetVectorParameterValue(TEXT("PT_DX"), FLinearColor(FMath::Lerp(34.f, 16.f, ExhZoom), ExhFade * FMath::Lerp(1.f, .45f, ExhZoom), 0, 1));   // smaller and softer up close
	}
	ExhUpdateCamera(Dt);
	ExhUpdateOverlay();
}

void APhoneTwinScanActor::ExhUpdateDust(float Dt)
{
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bVisit = ExhPhase == EExhPhase::Visiting && bTracking;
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
	ExhPath.Reset(); ExhFocus = -1; ExhSavedFile.Reset();
	for (FExhObj& X : ExhObjs) { X.Dust.Clear(); X.bDirty = true; X.NearSec = X.ContactSec = 0; X.NearSince = -1; X.LastNear = -1e9; }
	UE_LOG(LogPhoneTwinExh, Log, TEXT("visit started (%s)"), *InputText());
}

void APhoneTwinScanActor::ExhEndVisit()
{
	const double Now = GetWorld()->GetTimeSeconds();
	ExhPhase = EExhPhase::Review;
	ExhVisitEnd = ExhLostSince >= 0 ? ExhLostSince : Now;   // the visit ended when the visitor was last seen
	ExhFocus = -1;
	ExhSaveVisit();
	int32 Touched = 0; for (const FExhObj& X : ExhObjs) if (!X.bShell && (X.ContactSec > .2 || X.Dust.EverShare() > .02f)) Touched++;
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
		O->SetNumberField(TEXT("nearSeconds"), FMath::RoundToDouble(X.NearSec * 10.0) / 10.0);
		O->SetNumberField(TEXT("contactSeconds"), FMath::RoundToDouble(X.ContactSec * 10.0) / 10.0);
		O->SetNumberField(TEXT("uncoveredPercent"), FMath::RoundToDouble(X.Dust.EverShare() * 1000.0) / 10.0);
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
		WantAim = FMath::Lerp(Near, ExhLightPos, .5);
		FVector Dir = Near - ExhLightPos; Dir.Z = 0;
		if (Dir.SizeSquared() < 25.0) { Dir = ExhCamAim - ExhCamPos; Dir.Z = 0; }
		Dir = Dir.GetSafeNormal(UE_SMALL_NUMBER, FVector(1, 0, 0));
		const double Ext = FMath::Min(X.Box.GetExtent().GetMax(), 70.0);
		const double Dist = FMath::Clamp(Ext * 2.4 + 90.0, 130.0, 280.0);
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
		WantFov = 44.f;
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
	OverviewCamera->SetWorldLocationAndRotation(T.TransformPosition(ExhCamPos), T.TransformRotation((ExhCamAim - ExhCamPos).Rotation().Quaternion()));
	OverviewCamera->SetFieldOfView(ExhFov);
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
			L.Name = O.Name;
			F.Lines.Add(L);
		}
		if (ExhFocus >= 0 && ExhObjs.IsValidIndex(ExhFocus) && Objects.IsValidIndex(ExhObjs[ExhFocus].Obj))
		{
			const FExhObj& X = ExhObjs[ExhFocus];
			F.Focus = FString::Printf(TEXT("ZOOM  ·  %s  ·  %.1f cm  ·  먼지 걷힘 %.0f%%"), *Objects[X.Obj].Name, Objects[X.Obj].HandD, X.Dust.EverShare() * 100.f);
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
			if (X.ContactSec > .2 || X.Dust.EverShare() > .02f) Rows.Add({ Objects[X.Obj].Name, X.NearSec, X.ContactSec, X.Dust.EverShare() });   // touched: dust came off, or the hand was on it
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
	}
}
