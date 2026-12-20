// Phone Twin v4 — Exhibition mode: the scanned objects as solid shapes under dust in a dark room, the visitor as a light.
//  * every collision shape (collision editor) becomes a closed, smooth mesh coloured from the scan (surface nets over
//    its cells); it carries its own collision of exactly that shape
//  * the mesh starts covered in dust; where the visitor's hand comes close the dust is swept off, and it settles back
//    after the hand has gone. Everything ever uncovered is kept for the review after the visit.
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
	};

	/** A closed mesh in the actor's frame (cm). Triangles wound the Unreal way: the outside sees them clockwise. */
	struct FExhMesh
	{
		TArray<FVector> Pos, Nrm;
		TArray<FColor> Col;
		TArray<int32> Tri;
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
	PHONETWINLINK_API const TCHAR* ExhSurfaceMaterialPath();
	PHONETWINLINK_API const TCHAR* ExhDustMaterialPath();
#if WITH_EDITOR
	PHONETWINLINK_API UMaterial* BuildExhSurfaceMaterial(UObject* Outer, FName Name, EObjectFlags Flags);
	PHONETWINLINK_API UMaterial* BuildExhDustMaterial(UObject* Outer, FName Name, EObjectFlags Flags);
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
