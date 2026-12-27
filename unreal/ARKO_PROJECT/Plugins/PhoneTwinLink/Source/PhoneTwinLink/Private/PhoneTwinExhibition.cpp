// Exhibition mode helpers: shapes from collision cells (surface nets), dust per vertex, the black-and-white overlay.
#include "PhoneTwinExhibition.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Rendering/DrawElements.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Styling/CoreStyle.h"

namespace PhoneTwin
{
	// ------------------------------------------------------------------------------------------------ scan colours
	void FColorGrid::Add(const FVector& P, const FColor& C)
	{
		const FIntVector K = Key(P);
		FVector4f* S = Sum.Find(K);
		if (!S) S = &Sum.Add(K, FVector4f(0, 0, 0, 0));   // FVector4f() is not zeroed
		S->X += C.R; S->Y += C.G; S->Z += C.B; S->W += 1.f;
	}

	bool FColorGrid::Sample(const FVector& P, double Radius, FColor& Out) const
	{
		const FIntVector K = Key(P);
		const int32 R = FMath::Max(1, FMath::CeilToInt(Radius / Cell));
		double W = 0, Rs = 0, Gs = 0, Bs = 0;
		for (int32 dz = -R; dz <= R; dz++)
			for (int32 dy = -R; dy <= R; dy++)
				for (int32 dx = -R; dx <= R; dx++)
				{
					const FVector4f* S = Sum.Find(K + FIntVector(dx, dy, dz));
					if (!S || S->W <= 0) continue;
					const FVector Mid((K.X + dx + .5) * Cell, (K.Y + dy + .5) * Cell, (K.Z + dz + .5) * Cell);
					const double D2 = FVector::DistSquared(Mid, P);
					if (D2 > (Radius + Cell) * (Radius + Cell)) continue;
					const double w = S->W / (D2 + Cell * Cell);
					W += w; Rs += w * S->X / S->W; Gs += w * S->Y / S->W; Bs += w * S->Z / S->W;
				}
		if (W <= 0) return false;
		Out = FColor((uint8)FMath::Clamp(FMath::RoundToInt(Rs / W), 0, 255), (uint8)FMath::Clamp(FMath::RoundToInt(Gs / W), 0, 255), (uint8)FMath::Clamp(FMath::RoundToInt(Bs / W), 0, 255), 255);
		return true;
	}

	// ------------------------------------------------------------------------------------------------ shape mesh (surface nets)
	bool BuildShapeMesh(const TArray<FVector>& Cells, double CellSize, const FColorGrid* Colors, int32 SmoothSteps, FExhMesh& Out, int32 MaxSamples)
	{
		Out = FExhMesh();
		if (Cells.Num() == 0 || CellSize <= 0) return false;
		FBox CB(ForceInit);
		for (const FVector& C : Cells) CB += C;
		const double Half = CellSize * .5;
		double H = FMath::Clamp(CellSize, 1.5, 3.0);
		FVector Min; FIntVector N;
		for (int32 Try = 0; ; Try++)
		{
			const double Pad = (4 + FMath::CeilToInt(Half / H)) * H;   // room for the blur; a whole number of steps keeps samples on the cube centres
			Min = CB.Min - FVector(Pad);
			const FVector Ext = CB.GetSize() + FVector(2 * Pad);
			N = FIntVector(FMath::CeilToInt(Ext.X / H) + 1, FMath::CeilToInt(Ext.Y / H) + 1, FMath::CeilToInt(Ext.Z / H) + 1);
			if ((int64)N.X * N.Y * N.Z <= MaxSamples || Try > 30) break;
			H *= 1.15;
		}
		Out.CellCm = H;
		const int64 Total = (int64)N.X * N.Y * N.Z;
		auto Idx = [&N](int32 X, int32 Y, int32 Z) { return ((int64)Z * N.Y + Y) * N.X + X; };

		// 1) the cubes as samples (a cube smaller than the step still marks its nearest sample)
		TArray<uint8> Occ; Occ.SetNumZeroed(Total);
		for (const FVector& C : Cells)
		{
			int32 Lo[3], Hi[3];
			for (int32 k = 0; k < 3; k++)
			{
				const double A = (C[k] - Half - Min[k]) / H, B = (C[k] + Half - Min[k]) / H;
				Lo[k] = FMath::CeilToInt(A - 1e-6); Hi[k] = FMath::CeilToInt(B - 1e-6) - 1;   // [A, B): neighbouring cubes do not share a sample
				if (Lo[k] > Hi[k]) Lo[k] = Hi[k] = FMath::RoundToInt((C[k] - Min[k]) / H);
				const int32 Max = (k == 0 ? N.X : k == 1 ? N.Y : N.Z) - 1;
				Lo[k] = FMath::Clamp(Lo[k], 0, Max); Hi[k] = FMath::Clamp(Hi[k], 0, Max);
			}
			for (int32 z = Lo[2]; z <= Hi[2]; z++) for (int32 y = Lo[1]; y <= Hi[1]; y++) for (int32 x = Lo[0]; x <= Hi[0]; x++) Occ[Idx(x, y, z)] = 1;
		}

		// 1b) one sample thicker: a shell one cube thick (a scanned surface) must not break into holes
		{
			TArray<uint8> Grown = Occ;
			for (int32 z = 1; z < N.Z - 1; z++) for (int32 y = 1; y < N.Y - 1; y++) for (int32 x = 1; x < N.X - 1; x++)
			{
				const int64 i = Idx(x, y, z);
				if (Occ[i]) continue;
				if (Occ[i - 1] || Occ[i + 1] || Occ[i - N.X] || Occ[i + N.X] || Occ[i - (int64)N.X * N.Y] || Occ[i + (int64)N.X * N.Y]) Grown[i] = 1;
			}
			Occ = MoveTemp(Grown);
		}

		// 2) what the outside cannot reach is inside: hollow shapes (big boxes keep only their skin) become solid
		TArray<uint8> Outside; Outside.SetNumZeroed(Total);
		TArray<FIntVector> Stack;
		auto Seed = [&](int32 x, int32 y, int32 z) { const int64 i = Idx(x, y, z); if (!Occ[i] && !Outside[i]) { Outside[i] = 1; Stack.Add(FIntVector(x, y, z)); } };
		for (int32 z = 0; z < N.Z; z++) for (int32 y = 0; y < N.Y; y++) { Seed(0, y, z); Seed(N.X - 1, y, z); }
		for (int32 z = 0; z < N.Z; z++) for (int32 x = 0; x < N.X; x++) { Seed(x, 0, z); Seed(x, N.Y - 1, z); }
		for (int32 y = 0; y < N.Y; y++) for (int32 x = 0; x < N.X; x++) { Seed(x, y, 0); Seed(x, y, N.Z - 1); }
		static const FIntVector Six[6] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
		while (Stack.Num())
		{
			const FIntVector P = Stack.Pop(EAllowShrinking::No);
			for (const FIntVector& D : Six)
			{
				const FIntVector Q = P + D;
				if (Q.X < 0 || Q.Y < 0 || Q.Z < 0 || Q.X >= N.X || Q.Y >= N.Y || Q.Z >= N.Z) continue;
				Seed(Q.X, Q.Y, Q.Z);
			}
		}

		// 3) soft field: binomial blur (one pass when the step is about the cube size, two when cubes span several steps)
		TArray<float> F; F.SetNumUninitialized(Total);
		for (int64 i = 0; i < Total; i++) F[i] = Outside[i] ? 0.f : 1.f;
		Occ.Empty(); Outside.Empty();
		TArray<float> Tmp; Tmp.SetNumUninitialized(Total);
		const int32 Passes = CellSize > 1.6 * H ? 2 : 1;
		static const float K5[5] = { 1.f / 16, 4.f / 16, 6.f / 16, 4.f / 16, 1.f / 16 };
		for (int32 Pass = 0; Pass < Passes; Pass++)
			for (int32 Axis = 0; Axis < 3; Axis++)
			{
				const int32 Len = Axis == 0 ? N.X : Axis == 1 ? N.Y : N.Z;
				const int64 Stride = Axis == 0 ? 1 : Axis == 1 ? N.X : (int64)N.X * N.Y;
				for (int32 z = 0; z < N.Z; z++) for (int32 y = 0; y < N.Y; y++) for (int32 x = 0; x < N.X; x++)
				{
					const int32 c = Axis == 0 ? x : Axis == 1 ? y : z;
					const int64 i = Idx(x, y, z);
					float S = 0;
					for (int32 t = -2; t <= 2; t++) { const int32 cc = c + t; if (cc >= 0 && cc < Len) S += K5[t + 2] * F[i + t * Stride]; }
					Tmp[i] = S;
				}
				Swap(F, Tmp);
			}
		Tmp.Empty();

		// 4) surface nets: a vertex in every cube the 0.5 level passes through, a quad across every crossed grid edge
		const float Iso = .5f;   // after the one-sample growth: no holes, and a 2 cm plate stays about 6 cm
		const FIntVector NC(N.X - 1, N.Y - 1, N.Z - 1);
		auto CIdx = [&NC](int32 X, int32 Y, int32 Z) { return ((int64)Z * NC.Y + Y) * NC.X + X; };
		TArray<int32> CubeVert; CubeVert.Init(-1, (int64)NC.X * NC.Y * NC.Z);
		static const int32 E[12][2] = { {0,1},{2,3},{4,5},{6,7}, {0,2},{1,3},{4,6},{5,7}, {0,4},{1,5},{2,6},{3,7} };
		auto CornerOff = [](int32 k) { return FVector(k & 1, (k >> 1) & 1, (k >> 2) & 1); };
		for (int32 z = 0; z < NC.Z; z++) for (int32 y = 0; y < NC.Y; y++) for (int32 x = 0; x < NC.X; x++)
		{
			float V[8]; int32 Mask = 0;
			for (int32 k = 0; k < 8; k++) { V[k] = F[Idx(x + (k & 1), y + ((k >> 1) & 1), z + ((k >> 2) & 1))]; if (V[k] > Iso) Mask |= 1 << k; }
			if (Mask == 0 || Mask == 255) continue;
			FVector Acc = FVector::ZeroVector; int32 Cnt = 0;
			for (const auto& Ed : E)
			{
				const float a = V[Ed[0]], b = V[Ed[1]];
				if ((a > Iso) == (b > Iso)) continue;
				const double t = (Iso - a) / (b - a);
				Acc += FMath::Lerp(CornerOff(Ed[0]), CornerOff(Ed[1]), t); Cnt++;
			}
			CubeVert[CIdx(x, y, z)] = Out.Pos.Num();
			Out.Pos.Add(Min + (FVector(x, y, z) + Acc / FMath::Max(1, Cnt)) * H);
		}
		if (Out.Pos.Num() < 3) { Out = FExhMesh(); return false; }
		for (int32 z = 1; z < NC.Z; z++) for (int32 y = 1; y < NC.Y; y++) for (int32 x = 1; x < NC.X; x++)
		{
			const int32 Q0 = CubeVert[CIdx(x, y, z)];
			if (Q0 < 0) continue;
			const float V0 = F[Idx(x, y, z)];
			for (int32 a = 0; a < 3; a++)
			{
				const FIntVector Ea(a == 0, a == 1, a == 2);
				const float V1 = F[Idx(x + Ea.X, y + Ea.Y, z + Ea.Z)];
				if ((V0 > Iso) == (V1 > Iso)) continue;
				const int32 b = (a + 1) % 3, c = (a + 2) % 3;
				const FIntVector Eb(b == 0, b == 1, b == 2), Ec(c == 0, c == 1, c == 2);
				const FIntVector P(x, y, z), P1 = P - Eb, P2 = P - Eb - Ec, P3 = P - Ec;
				const int32 Q1 = CubeVert[CIdx(P1.X, P1.Y, P1.Z)], Q2 = CubeVert[CIdx(P2.X, P2.Y, P2.Z)], Q3 = CubeVert[CIdx(P3.X, P3.Y, P3.Z)];
				if (Q1 < 0 || Q2 < 0 || Q3 < 0) continue;
				// outward = towards the empty end of the edge; Unreal's front faces are wound so that cross(B-A, C-A) points inwards
				const FVector Outward = FVector(Ea) * (V0 > Iso ? 1.0 : -1.0);
				const FVector Nq = FVector::CrossProduct(Out.Pos[Q2] - Out.Pos[Q0], Out.Pos[Q3] - Out.Pos[Q1]);
				if (FVector::DotProduct(Nq, Outward) < 0) Out.Tri.Append({ Q0, Q1, Q2, Q0, Q2, Q3 });
				else Out.Tri.Append({ Q0, Q2, Q1, Q0, Q3, Q2 });
			}
		}
		CubeVert.Empty(); F.Empty();
		if (Out.Tri.Num() < 3) { Out = FExhMesh(); return false; }

		// 5) Taubin smoothing (shrink-free): rounds the steps of the grid without making the shape smaller
		const int32 NV = Out.Pos.Num();
		if (SmoothSteps > 0)
		{
			TArray<TArray<int32>> Nb; Nb.SetNum(NV);
			for (int32 t = 0; t + 2 < Out.Tri.Num(); t += 3)
				for (int32 e = 0; e < 3; e++)
				{
					const int32 A = Out.Tri[t + e], B = Out.Tri[t + (e + 1) % 3];
					Nb[A].AddUnique(B); Nb[B].AddUnique(A);
				}
			TArray<FVector> Next; Next.SetNumUninitialized(NV);
			for (int32 s = 0; s < SmoothSteps * 2; s++)
			{
				const double W = (s & 1) ? -.53 : .5;
				for (int32 v = 0; v < NV; v++)
				{
					if (Nb[v].IsEmpty()) { Next[v] = Out.Pos[v]; continue; }
					FVector Avg = FVector::ZeroVector; for (int32 n : Nb[v]) Avg += Out.Pos[n];
					Avg /= Nb[v].Num();
					Next[v] = Out.Pos[v] + (Avg - Out.Pos[v]) * W;
				}
				Swap(Out.Pos, Next);
			}
		}

		// 6) normals (area weighted, outwards) and colours from the scan
		Out.Nrm.Init(FVector::ZeroVector, NV);
		for (int32 t = 0; t + 2 < Out.Tri.Num(); t += 3)
		{
			const int32 A = Out.Tri[t], B = Out.Tri[t + 1], C = Out.Tri[t + 2];
			const FVector Nf = -FVector::CrossProduct(Out.Pos[B] - Out.Pos[A], Out.Pos[C] - Out.Pos[A]);
			Out.Nrm[A] += Nf; Out.Nrm[B] += Nf; Out.Nrm[C] += Nf;
		}
		Out.Col.SetNumUninitialized(NV);
		const double ColR = FMath::Max(6.0, H * 2.5);
		for (int32 v = 0; v < NV; v++)
		{
			Out.Nrm[v] = Out.Nrm[v].GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
			FColor C(128, 128, 128, 255);
			if (Colors && !Colors->Sample(Out.Pos[v], Colors->Cell * 1.2, C) && !Colors->Sample(Out.Pos[v], ColR, C)) Colors->Sample(Out.Pos[v], ColR * 2.5, C);   // nearest first: cheap
			Out.Col[v] = C;
			Out.Box += Out.Pos[v];
		}
		return true;
	}

	// ------------------------------------------------------------------------------------------------ dust
	bool FRevealField::Sweep(const TArray<FVector>& Pos, const FVector& Hand, double Radius, double DeltaSeconds, double Rate)
	{
		if (Radius <= 0 || Now.Num() != Pos.Num()) return false;
		const double R2 = Radius * Radius, Inner = Radius * .55;
		const float K = 1.f - FMath::Exp(-(float)(Rate * DeltaSeconds));
		bool bChanged = false;
		for (int32 i = 0; i < Pos.Num(); i++)
		{
			const double D2 = FVector::DistSquared(Pos[i], Hand);
			if (D2 >= R2) continue;
			const float T = 1.f - (float)FMath::SmoothStep(Inner, Radius, FMath::Sqrt(D2));
			if (T <= Now[i]) continue;
			Now[i] = FMath::Min(T, Now[i] + (T - Now[i]) * K + .004f);
			Ever[i] = FMath::Max(Ever[i], Now[i]);
			bChanged = true;
		}
		if (bChanged) bAny = true;
		return bChanged;
	}

	bool FRevealField::Settle(double DeltaSeconds, double RefillSeconds)
	{
		if (!bAny) return false;
		const float D = (float)(DeltaSeconds / FMath::Max(.1, RefillSeconds));
		bool bLeft = false;
		for (float& V : Now) if (V > 0) { V = FMath::Max(0.f, V - D); bLeft |= V > 0; }
		bAny = bLeft;
		return true;
	}

	float FRevealField::EverShare(float Threshold) const
	{
		if (Ever.IsEmpty()) return 0;
		int32 N = 0; for (float V : Ever) if (V > Threshold) N++;
		return (float)N / Ever.Num();
	}

	// ------------------------------------------------------------------------------------------------ overlay
	class SPhoneTwinExhOverlay : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SPhoneTwinExhOverlay) {}
		SLATE_END_ARGS()
		TFunction<const FExhOverlayFrame*()> Frame;
		void Construct(const FArguments&) {}
		virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(64, 64); }

		virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const override
		{
			const FExhOverlayFrame* F = Frame ? Frame() : nullptr;
			if (!F || !F->bOn) return Layer;
			const FVector2D Sz = G.GetLocalSize();
			const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
			const FSlateFontInfo Mono = FCoreStyle::GetDefaultFontStyle("Mono", 9), MonoBig = FCoreStyle::GetDefaultFontStyle("Mono", 11),
				Body = FCoreStyle::GetDefaultFontStyle("Regular", 11), Small = FCoreStyle::GetDefaultFontStyle("Regular", 9),
				Big = FCoreStyle::GetDefaultFontStyle("Light", 46), Title = FCoreStyle::GetDefaultFontStyle("Light", 24);
			auto W = [](float A) { return FLinearColor(1, 1, 1, A); };
			auto Text = [&](const FString& S, const FSlateFontInfo& Font, FVector2D At, FLinearColor C, bool bRight = false) -> FVector2D
			{
				const FVector2D M = Measure->Measure(S, Font);
				if (bRight) At.X -= M.X;
				// a dark edge first: the colours behind may be bright (full interaction)
				for (const FVector2D& E : { FVector2D(1, 1), FVector2D(-1, 0), FVector2D(0, -1) })
					FSlateDrawElement::MakeText(Out, Layer + 2, G.ToPaintGeometry(M, FSlateLayoutTransform(At + E)), S, Font, ESlateDrawEffect::None, FLinearColor(0, 0, 0, .75f * C.A));
				FSlateDrawElement::MakeText(Out, Layer + 3, G.ToPaintGeometry(M, FSlateLayoutTransform(At)), S, Font, ESlateDrawEffect::None, C);
				return M;
			};
			auto Box = [&](FVector2D At, FVector2D Size, FLinearColor C)
			{
				FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(Size, FSlateLayoutTransform(At)), White, ESlateDrawEffect::None, C);
			};
			auto Lines = [&](const TArray<FVector2D>& P, FLinearColor C, float Thick)
			{
				if (P.Num() >= 2) FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), P, ESlateDrawEffect::None, C, true, Thick);
			};

			// the walk of the visit (review): a thin line on the floor
			TArray<FVector2D> Seg;
			for (const FVector2f& P : F->Path)
			{
				if (P.X < 0) { Lines(Seg, W(.55f), 1.f); Seg.Reset(); continue; }
				Seg.Add(FVector2D(P.X * Sz.X, P.Y * Sz.Y));
			}
			Lines(Seg, W(.55f), 1.f);

			// visitor -> objects: thin lines, the distance written small on each (the object in focus first; a label that
			// would sit on another one is left out, the line stays)
			TArray<const FExhLine*> Order;
			for (const FExhLine& L : F->Lines) if (L.bFocus) Order.Add(&L);
			for (const FExhLine& L : F->Lines) if (!L.bFocus) Order.Add(&L);
			TArray<FBox2D> Placed;
			for (const FExhLine* Lp : Order)
			{
				const FExhLine& L = *Lp;
				const FVector2D A(L.A.X * Sz.X, L.A.Y * Sz.Y), B(L.B.X * Sz.X, L.B.Y * Sz.Y);
				Lines({ A, B }, W(L.Alpha * (L.bFocus ? 1.f : .8f)), L.bFocus ? 1.4f : .8f);
				Box(B - FVector2D(2, 2), FVector2D(4, 4), W(L.Alpha));
				FVector2D D = B - A; const double Len = D.Size();
				if (Len < 40) continue;
				D /= Len;
				FVector2D Nrm(-D.Y, D.X); if (Nrm.Y > 0) Nrm = -Nrm;   // label above the line
				const FSlateFontInfo& Font = L.bFocus ? MonoBig : Mono;
				const FVector2D M = Measure->Measure(L.Value, Font);
				// along the line, 60 % of the way to the object, so labels near the visitor do not pile up
				const FVector2D At = A + (B - A) * .6 + Nrm * (M.Y * .5 + 4) - M * .5;
				const FBox2D R(At - FVector2D(3, 2), At + M + FVector2D(3, 2));
				if (Placed.ContainsByPredicate([&R](const FBox2D& P) { return P.Intersect(R); })) continue;
				Placed.Add(R);
				Box(R.Min, R.GetSize(), FLinearColor(0, 0, 0, .5f * FMath::Min(1.f, L.Alpha * 1.2f)));
				Text(L.Value, Font, At, W(FMath::Min(1.f, L.Alpha * 1.4f)));
				if (L.bFocus && !L.Name.IsEmpty()) Text(L.Name, Small, B + FVector2D(8, -6), W(.9f));
			}

			// time in the room, top left
			const FVector2D TL(40, 30);
			const FString Sec = F->Phase == 0 ? FString(TEXT("0")) : FString::FromInt(FMath::FloorToInt(F->Seconds));
			if (F->Phase == 1)   // on a dark plate while there is colour behind it
			{
				const double Wd = FMath::Max3(Measure->Measure(TEXT("SECONDS"), Mono).X + Measure->Measure(TEXT("  ·  머문 시간 (초)"), Small).X, Measure->Measure(F->Focus, Body).X, Measure->Measure(Sec, Big).X);
				Box(TL - FVector2D(8, 0), FVector2D(Wd + 24, Measure->Measure(Sec, Big).Y + (F->Focus.IsEmpty() ? 22 : 44)), FLinearColor(0, 0, 0, .5f));
			}
			const FVector2D BigSz = Text(Sec, Big, TL, W(F->Phase == 0 ? .35f : 1.f));
			const FVector2D Sub = Text(TEXT("SECONDS"), Mono, TL + FVector2D(4, BigSz.Y + 2), W(.6f));
			Text(F->Phase == 2 ? TEXT("  ·  머문 시간 (초) — 지난 체험") : TEXT("  ·  머문 시간 (초)"), Small, TL + FVector2D(4 + Sub.X, BigSz.Y + 1), W(.6f));
			if (!F->Focus.IsEmpty()) Text(F->Focus, Body, TL + FVector2D(4, BigSz.Y + 20), W(.9f));

			// state, top right (one line each)
			if (!F->Status.IsEmpty())
			{
				TArray<FString> Rows; F->Status.ParseIntoArrayLines(Rows);
				for (int32 i = 0; i < Rows.Num(); i++) Text(Rows[i], i == 0 ? Mono : Small, FVector2D(Sz.X - 40, 34 + i * 18), W(i == 0 ? .9f : .8f), true);
			}

			// what TouchDesigner sends, bottom left
			if (F->Data.Num())
			{
				const double LineH = Measure->Measure(TEXT("0"), Mono).Y + 3;
				double Wd = 0; for (const FString& S : F->Data) Wd = FMath::Max(Wd, Measure->Measure(S, Mono).X);
				const FVector2D At(40, Sz.Y - 36 - LineH * F->Data.Num());
				Box(At - FVector2D(10, 8), FVector2D(Wd + 20, LineH * F->Data.Num() + 14), FLinearColor(0, 0, 0, .55f));
				Box(At - FVector2D(10, 8), FVector2D(1, LineH * F->Data.Num() + 14), W(.7f));
				for (int32 i = 0; i < F->Data.Num(); i++) Text(F->Data[i], Mono, At + FVector2D(0, LineH * i), W(i == 0 ? .95f : .75f));
			}

			// after the visit: what was touched and uncovered
			if (F->Phase == 2 && (!F->ReviewTitle.IsEmpty() || F->Review.Num()))
			{
				const double LineH = Measure->Measure(TEXT("가"), Body).Y + 4;
				double Wd = Measure->Measure(F->ReviewTitle, Title).X;
				for (const FString& S : F->Review) Wd = FMath::Max(Wd, Measure->Measure(S, Body).X);
				const FVector2D At(40, FMath::Max(150.0, Sz.Y * .30));
				const double Hh = 44 + LineH * F->Review.Num();
				Box(At - FVector2D(16, 14), FVector2D(Wd + 32, Hh + 22), FLinearColor(0, 0, 0, .6f));
				Text(F->ReviewTitle, Title, At, W(1));
				for (int32 i = 0; i < F->Review.Num(); i++) Text(F->Review[i], Body, At + FVector2D(0, 44 + LineH * i), W(.85f));
			}

			if (!F->Hint.IsEmpty()) Text(F->Hint, Small, FVector2D(Sz.X - 40, Sz.Y - 30), W(.38f), true);
			return Layer + 4;
		}
	};

	TSharedRef<SWidget> MakeExhOverlay(TFunction<const FExhOverlayFrame*()> Frame)
	{
		TSharedRef<SPhoneTwinExhOverlay> W = SNew(SPhoneTwinExhOverlay);
		W->Frame = MoveTemp(Frame);
		W->SetVisibility(EVisibility::HitTestInvisible);
		return W;
	}
}
