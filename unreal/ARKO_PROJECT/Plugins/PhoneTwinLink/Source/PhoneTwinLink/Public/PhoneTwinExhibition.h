// Phone Twin v4 — Exhibition mode: the scan under dust in a dark room, the visitor as a light.
//  * since 2026-12-22 the scan is drawn as its point cloud (as the web's 몰입 보기) with a point material: grey dust points,
//    the scan's colours where the dust is off (FRevealVolume, a voxel grid over the room the material samples)
//  * every object gets the shape its name predicts, fitted to its scan points (PhoneTwinExhShapes.cpp); where the scan saw
//    nothing on that shape (its back, its underside, a mirror's glass) and in the holes of the floor, points are made
//    (PhoneTwinExhFill.cpp). The shapes stay as invisible collision (the zoom camera keeps clear of them)
//  * the older look (bExhPointCloud off): every shape as a closed mesh coloured from the scan, dust per vertex
//  * where the visitor's hand comes close the dust is swept off, and it settles back after the hand has gone.
//    Everything ever uncovered is kept for the review after the visit.
// Engine-light helpers (testable without a world) + the two materials and the overlay widget.
#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class UMaterial;
class SWidget;

namespace PhoneTwin
{
	/** Scan colours on a hash grid (Unreal cm): average colour per cell, looked up around a point. */
	struct PHONETWINLINK_API FColorGrid
	{
		double Cell = 2.5;
		TMap<FIntVector, FVector4f> Sum;   // rgb sum (0..255), count
		void Reset(double InCell) { Cell = InCell; Sum.Reset(); }
		FIntVector Key(const FVector& P) const { return FIntVector(FMath::FloorToInt(P.X / Cell), FMath::FloorToInt(P.Y / Cell), FMath::FloorToInt(P.Z / Cell)); }
		void Add(const FVector& P, const FColor& C);
		/** Distance-weighted colour of the cells within Radius of P; false when none. */
		bool Sample(const FVector& P, double Radius, FColor& Out) const;
		/** The colour of one cell near P (a random spot within growing distances up to MaxRadius, across the surface whose normal is
		 *  Normal, or all round when it is zero): keeps the scan's texture where Sample would average it to a flat colour.
		 *  False when no cell is found that close. */
		bool Pick(const FVector& P, const FVector& Normal, double MaxRadius, FRandomStream& Rng, FColor& Out) const;
	};

	/** A line the shape wants seen: the seam between two doors or drawers, too fine for the mesh to show. */
	struct FExhLineFeature { FVector A = FVector::ZeroVector, B = FVector::ZeroVector, N = FVector::ForwardVector; };

	/** A closed mesh in the actor's frame (cm). Triangles wound the Unreal way: the outside sees them clockwise. */
	struct FExhMesh
	{
		TArray<FVector> Pos, Nrm;
		TArray<FColor> Col;
		TArray<uint8> Plain;   // 1 = the shape set this vertex's colour (a mirror's glass), not the scan; may be empty
		TArray<int32> Tri;
		TArray<FExhLineFeature> Lines;   // seams, drawn as lines of points
		FBox Box = FBox(ForceInit);
		double CellCm = 2;   // grid step the mesh was made with
	};

	/**
	 * The shape of an object from its collision cells (cube centres, cm; CellSize = cube side): the cubes are rasterised,
	 * closed cavities filled, the occupancy blurred and the 0.5 level traced with surface nets, then smoothed (Taubin).
	 * Colours come from Colors (scan points) when given. Returns false when nothing is left.
	 */
	PHONETWINLINK_API bool BuildShapeMesh(const TArray<FVector>& Cells, double CellSize, const FColorGrid* Colors, int32 SmoothSteps, FExhMesh& Out, int32 MaxSamples = 2500000);

	// ---------------------------------------------------------------- shapes that look like the object (PhoneTwinExhShapes.cpp)
	/** What an object is drawn as: its cells (the old blob), its scan points as a surface, or a shape fitted to its points. */
	enum class EExhShape : uint8 { Cells, Surface, Box, Panel, Cylinder };

	/**
	 * The shape family a name says (the editor's Korean name first, then the AI label in English). Style is the finer kind:
	 * Box: bed, wardrobe, dresser, fridge, table, chair, couch, book, box · Panel: frame, mirror, door, window, calendar, screen ·
	 * Cylinder: bin, roll, bottle, cup, can. Anything else is Surface (clothes, plants, charcoal…).
	 */
	PHONETWINLINK_API EExhShape ExhShapeFor(const FString& Name, const FString& Label, FString& Style);
	/** Korean word for the status line and the log. */
	PHONETWINLINK_API FString ExhShapeWord(EExhShape Shape, const FString& Style);
	/** The Korean word of a style alone (bed -> 침대), empty when there is none. */
	PHONETWINLINK_API FString ExhStyleWord(const FString& Style);

	/** One object for the fitting: its scan points (cm, actor frame, above the floor) and its collision cells. */
	struct FExhFitIn
	{
		TArray<FVector> Points;
		TArray<FVector> Cells; double CellSize = 4;
		double FloorZ = 0;
		FVector RoomCentre = FVector::ZeroVector;   // a point in the middle of the room (fronts face it)
	};

	/**
	 * A closed mesh of the kind ExhShapeFor said, fitted to the object's points: an upright box turned to the points (with
	 * the details of its style: a bed's headboard and pillow, a wardrobe's doors and handles…), a thin panel on the front
	 * plane of the points with the outline of the points row by row (frames, a door with its knob and jambs, a calendar's
	 * binding), a turned shape (bin with an open top, roll with its hole, bottle with a neck), or the scan points as a
	 * surface. Colours from Colors. Info says what was made. False when there is too little to go on (draw the cells).
	 */
	PHONETWINLINK_API bool BuildFittedMesh(EExhShape Kind, const FString& Style, const FExhFitIn& In, const FColorGrid* Colors, FExhMesh& Out, FString& Info);

	/**
	 * What an object is when its name says nothing (새 사물, 사물 3, no AI label): guessed from the size and form of its scan points
	 * (a tall box standing on the floor = 장롱, a long low one = 침대, a thin upright panel = 액자 or 문, a small round one = 통…).
	 * Name is the guessed Korean name; Surface (and no name) when nothing fits.
	 */
	PHONETWINLINK_API EExhShape ExhGuessShape(const TArray<FVector>& Points, double FloorZ, FString& Style, FString& Name);
	/** The editor's placeholder names: 새 사물, 사물 3, object… (and empty). */
	PHONETWINLINK_API bool ExhIsGenericName(const FString& Name);

	// ---------------------------------------------------------------- filling the holes of the scan (PhoneTwinExhFill.cpp)
	/** Scan points on a hash grid, for asking "is there a scan point on this spot of a surface?" */
	struct PHONETWINLINK_API FPointHash
	{
		double Cell = 5;
		TMap<FIntVector, TArray<FVector3f>> Cells;
		void Build(const TArray<FVector>& Points, double InCell = 5);
		void Add(const FVector& P);
		FIntVector Key(const FVector& P) const { return FIntVector(FMath::FloorToInt(P.X / Cell), FMath::FloorToInt(P.Y / Cell), FMath::FloorToInt(P.Z / Cell)); }
		/** A scan point within Lateral of the line through P along N, between Behind (under the surface) and Ahead (in front of it). */
		bool Covered(const FVector& P, const FVector& N, double Lateral, double Behind, double Ahead) const;
	};

	struct FExhFillParams
	{
		double Spacing = 1.4;            // cm between made points (the scan keeps 1.5 cm voxels)
		double Lateral = 1.8;            // a scan point this close (across the surface) means the spot was seen…
		double Behind = 6, Ahead = 10;   // …within this far under / in front of the predicted surface (the real one is not exactly there)
		double FloorZ = 0;
		double Jitter = .25;             // cm of noise along the normal, like the scan's own
		/** The room (actor frame): sides turned away from it are left empty when they face a wall close behind them (the
		 *  back of a wardrobe), and always for what hangs on a wall (bWallMounted: the back of a mirror or a photo). */
		FVector RoomCentre = FVector::ZeroVector;
		FBox2D RoomBox = FBox2D(ForceInit);
		bool bWallMounted = false;
		/** Points all over the shape (not only in the holes), coloured from the scan points next to them where there are any. */
		bool bDense = false;
		double MinDist = 0;              // cm: samples closer than this to one already kept are dropped (before their colour is looked up)
	};

	/**
	 * Points on a predicted shape where the scan has none: the triangles are sampled every Spacing; a sample stays when no scan
	 * point lies near it along its normal (a hole: the back, the underside, a mirror's glass, what was in shadow). Faces lying on
	 * the floor are skipped. Colours: the shape's own colour where it set one, else a nearby colour of the object's own scan
	 * points (Own), else of everything (All), else Fallback; faces turned down a little darker. Returns how many were made.
	 */
	PHONETWINLINK_API int32 FillMeshHoles(const FExhMesh& Mesh, const FPointHash& Scan, const FColorGrid* Own, const FColorGrid* All, FColor Fallback,
		const FExhFillParams& P, uint32 Seed, TArray<FVector>& OutPos, TArray<FColor>& OutCol, TArray<FVector>* OutNrm = nullptr);

	/** 0..1 per surface sample: how much the surface turns within Radius cm of it (1 on a sharp edge; the far side of a thin panel does not count). */
	PHONETWINLINK_API void ExhEdges(const TArray<FVector>& Pos, const TArray<FVector>& Nrm, double Radius, TArray<float>& Out);
	/**
	 * Lays surface samples and scan points on each other: a sample moves along its normal to where the scan points around it are
	 * (at most Relief cm: small for flat furniture, large for bedding), a scan point near the surface moves most of the way onto it.
	 * PointSample = the sample a scan point lies on, -1 for those that stand off the shape (they stay where they are).
	 */
	PHONETWINLINK_API void ExhConform(TArray<FVector>& Pos, const TArray<FVector>& Nrm, TArray<FVector>& Points, TArray<int32>& PointSample, double Relief);
	/** Even spacing: drops samples closer than MinDist to one that stays (random samples clump and leave gaps). */
	PHONETWINLINK_API void ExhEven(TArray<FVector>& Pos, TArray<FVector>& Nrm, TArray<FColor>& Col, double MinDist);
	/** Light on a face, 0..1: tops lightest, then the sides one by one, so that the corners of a box show. */
	PHONETWINLINK_API double ExhShade(const FVector& N);
	/** Shade and edge of a point in the 5 bits LiDAR points carry (their class): 0 = unknown, 1..23 shade, 24..31 edge. */
	PHONETWINLINK_API uint8 ExhFormClass(double Shade, double Edge);
	/** What the material gets for a class (vertex colour alpha). */
	inline float ExhFormAlpha(int32 Class) { return (Class + 1) / 40.f; }

	/**
	 * A mirror's glass, from the vertices its shape coloured itself (FExhMesh::Plain): its plane and outline. The scan sees
	 * the room reflected in a mirror as points behind the glass; those are hidden and the glass is filled instead.
	 */
	struct PHONETWINLINK_API FExhGlass
	{
		FVector O = FVector::ZeroVector, N = FVector::ForwardVector, U = FVector::RightVector, V = FVector::UpVector;
		double Cell = 2;
		TSet<FIntPoint> Cells;   // the outline on the glass plane (U, V), Cell cm squares
		/** From the mesh's plain vertices; false when it has none. */
		bool Make(const FExhMesh& Mesh);
		/** P lies on the glass or behind it (up to Depth cm), within its outline. */
		bool Behind(const FVector& P, double Depth = 400) const;
	};

	/**
	 * Holes in the floor: the floor's points (within a few cm of FloorZ) on a 4 cm grid; the empty cells the floor surrounds
	 * (not reached from the outside) and small gaps are filled with points coloured from the floor around them. Cells in
	 * Blocked (x, y of ExhFloorCell cells under the objects) stay empty: nobody sees under a bed.
	 */
	PHONETWINLINK_API int32 FillFloorHoles(const TArray<FVector>& FloorPoints, const TArray<FColor>& FloorColors, const TSet<FIntPoint>& Blocked, const FPointHash& Scan,
		const FExhFillParams& P, uint32 Seed, TArray<FVector>& OutPos, TArray<FColor>& OutCol);
	constexpr double ExhFloorCell = 4.0;

	/**
	 * Dust over the whole room, on a grid (actor frame, cm): Now = cleared at the moment (0 dust .. 1 bare), Ever = most it was ever
	 * cleared. Kept as a texture atlas (the z slices side by side, BGRA8: R = now, G = ever) that the point material samples.
	 */
	struct PHONETWINLINK_API FRevealVolume
	{
		FVector Min = FVector::ZeroVector; double Cell = 4;
		FIntVector N = FIntVector(0);
		int32 TilesX = 1, W = 0, H = 0;
		TArray<uint8> Tex;          // W * H * 4
		TArray<float> NowF, Touch;  // per voxel: cleared now (exact), last time it was swept (s)
		TArray<int32> Active;       // voxels with Now > 0
		bool IsValid() const { return W > 0 && H > 0; }
		/** Grid over Box with at most MaxVoxels cells (cells grow as needed) and an atlas at most MaxTex wide / high. */
		bool Init(const FBox& Box, int32 MaxVoxels = 1500000, int32 MaxTex = 4096);
		int32 Index(int32 X, int32 Y, int32 Z) const { return (Z * N.Y + Y) * N.X + X; }
		int32 TexelOf(int32 X, int32 Y, int32 Z) const { return ((Z / TilesX) * N.Y + Y) * W + (Z % TilesX) * N.X + X; }
		FIntVector Coord(int32 I) const { return FIntVector(I % N.X, (I / N.X) % N.Y, I / (N.X * N.Y)); }
		/** Voxel of a point, -1 outside. */
		int32 VoxelAt(const FVector& P) const;
		/** Sweeps the dust off around Hand: full within Radius*0.55, none beyond Radius; Rate 1/s. True if something changed. */
		bool Sweep(const FVector& Hand, double Radius, double DeltaSeconds, double Rate, double Time);
		/** The same for the voxels of one object only (all of it comes clear while the hand stays): full within Radius*0.8. */
		bool SweepOf(const TArray<int32>& Voxels, const FVector& Hand, double Radius, double DeltaSeconds, double Rate, double Time);
		/** The dust settles back where nothing was swept for Delay s: Now falls to 0 within RefillSeconds. */
		bool Settle(double DeltaSeconds, double RefillSeconds, double Delay, double Time);
		/** Everything bare (preview) or covered with the record cleared (a new visitor). */
		void SetAll(bool bBare);
		float NowAt(int32 Voxel) const { return NowF.IsValidIndex(Voxel) ? NowF[Voxel] : 0.f; }
		float EverAt(int32 Voxel) const;
		/** Share of the voxels (of an object) ever more than half bare. */
		float EverShare(const TArray<int32>& Voxels) const;
		/** The voxel box changed since the last call (inclusive), then forgotten; false when nothing changed. */
		bool TakeDirty(FIntVector& Lo, FIntVector& Hi);
		/** Shader parameters: (min xyz, cell), (n xyz, tiles x), (atlas w, h, 0, 0). */
		void Params(FLinearColor& A, FLinearColor& B, FLinearColor& C) const;
	private:
		FIntVector DirtyLo = FIntVector(0), DirtyHi = FIntVector(-1);
		void Write(int32 Voxel);
	};

	/** Dust on one mesh, per vertex: Now = cleared at the moment (0 dust .. 1 bare), Ever = most it was ever cleared. */
	struct PHONETWINLINK_API FRevealField
	{
		TArray<float> Now, Ever;
		bool bAny = false;   // some vertex is (partly) bare now
		void Init(int32 N) { Now.Init(0.f, N); Ever.Init(0.f, N); bAny = false; }
		void Clear() { for (float& V : Now) V = 0; for (float& V : Ever) V = 0; bAny = false; }
		/** Sweeps the dust off around Hand: full within Radius*0.55, none beyond Radius. Rate = 1/s of the sweep. True if something changed. */
		bool Sweep(const TArray<FVector>& Pos, const FVector& Hand, double Radius, double DeltaSeconds, double Rate);
		/** The dust settles back: Now falls to 0 within RefillSeconds. True if something changed. */
		bool Settle(double DeltaSeconds, double RefillSeconds);
		/** Share of the vertices that were ever more than half bare. */
		float EverShare(float Threshold = .5f) const;
	};

	// ---------------------------------------------------------------- materials (PhoneTwinMaterial.cpp)
	/** Lit surface: dust (grey grain) over the vertex colour where TexCoord0.x (now) — or .y (ever) in the review — is high.
	 *  Parameters PT_SA (review 0..1, time, dust tint, edge glow), PT_SB (review glow, -, -, -). */
	PHONETWINLINK_API UMaterialInterface* GetExhSurfaceMaterial();
	/** Additive dust motes and the visitor's light (camera-facing quads; TexCoord0 = corner, TexCoord1 = seed, kind 0 air / 1 surface / 2 light).
	 *  Parameters PT_DL (light xyz world, light radius cm), PT_DH (hand xyz world, sweep 0..1), PT_DT (time, mote cm, air brightness, lit gain),
	 *  PT_DX (light size cm, light gain, -, fade). */
	PHONETWINLINK_API UMaterialInterface* GetExhDustMaterial();
	/** The point cloud under dust (on the LiDAR clouds): grey dust points, the scan's colour where the reveal volume (PT_Reveal atlas,
	 *  PT_RV0..2) is bare. PT_Org (cloud origin, yaw), PT_EA (review 0..1, time, preview 0..1, highlight made points 0..1),
	 *  PT_EB (dust far, dust lit gain, colour gain, edge glow), PT_EL (light xyz actor frame, light radius), PT_EH (made points 0/1, fade 0..1, jitter cm, -). */
	PHONETWINLINK_API UMaterialInterface* GetExhPointsMaterial();
	PHONETWINLINK_API UMaterialInterface* GetExhBitsMaterial();
	PHONETWINLINK_API UMaterialInterface* GetExhShadeMaterial();
	PHONETWINLINK_API const TCHAR* ExhSurfaceMaterialPath();
	PHONETWINLINK_API const TCHAR* ExhDustMaterialPath();
	PHONETWINLINK_API const TCHAR* ExhPointsMaterialPath();
	PHONETWINLINK_API const TCHAR* ExhBitsMaterialPath();
	PHONETWINLINK_API const TCHAR* ExhShadeMaterialPath();
#if WITH_EDITOR
	PHONETWINLINK_API UMaterial* BuildExhSurfaceMaterial(UObject* Outer, FName Name, EObjectFlags Flags);
	PHONETWINLINK_API UMaterial* BuildExhDustMaterial(UObject* Outer, FName Name, EObjectFlags Flags);
	PHONETWINLINK_API UMaterial* BuildExhPointsMaterial(UObject* Outer, FName Name, EObjectFlags Flags);
	PHONETWINLINK_API UMaterial* BuildExhBitsMaterial(UObject* Outer, FName Name, EObjectFlags Flags);
	PHONETWINLINK_API UMaterial* BuildExhShadeMaterial(UObject* Outer, FName Name, EObjectFlags Flags);
#endif

	// ---------------------------------------------------------------- the overlay (black and white only)
	struct FExhLine
	{
		FVector2f A = FVector2f::ZeroVector, B = FVector2f::ZeroVector;   // 0..1 of the view
		float Alpha = 1; bool bFocus = false;
		FString Value, Name;
	};
	struct FExhOverlayFrame
	{
		bool bOn = false;
		int32 Phase = 0;                 // 0 waiting, 1 visiting, 2 review
		float Seconds = 0;               // time in the room (this visit, or the last one in the review)
		TArray<FExhLine> Lines;
		bool bLight = false; FVector2f Light = FVector2f::ZeroVector;
		TArray<FVector2f> Path;          // review: the walk on the floor, 0..1 of the view (break = x < 0)
		TArray<FString> Data;            // what TouchDesigner sends (or what the direct input says)
		FString Status, Focus;
		FString ReviewTitle; TArray<FString> Review;
		FString Hint;
	};
	/** The overlay widget; Frame is read every paint (game thread). */
	PHONETWINLINK_API TSharedRef<SWidget> MakeExhOverlay(TFunction<const FExhOverlayFrame*()> Frame);
}
