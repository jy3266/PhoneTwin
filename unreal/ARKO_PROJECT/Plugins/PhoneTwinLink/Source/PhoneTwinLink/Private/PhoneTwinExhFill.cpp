// Exhibition mode as a point cloud: the holes of the scan filled with points on the shapes the objects' names predict
// (PhoneTwinExhShapes.cpp), holes in the floor filled from the floor around them, and the dust over the whole room as a
// voxel grid the point material samples (a texture atlas). Plain arrays only, so the automation tests can run it.
#include "PhoneTwinExhibition.h"
#include "Async/ParallelFor.h"

namespace PhoneTwin
{
	static void FillMeshChunk(const FExhMesh& Mesh, const FPointHash& Scan, const FColorGrid* Own, const FColorGrid* All, FColor Fallback,
		const FExhFillParams& P, uint32 Seed, int32 T0, int32 T1, TArray<FVector>& OutPos, TArray<FColor>& OutCol, TArray<FVector>& OutNrm);

	// ================================================================================================ colours
	bool FColorGrid::Pick(const FVector& P, const FVector& Normal, double MaxRadius, FRandomStream& Rng, FColor& Out) const
	{
		if (Sum.IsEmpty()) return false;
		FVector T1 = FVector::ZeroVector, T2 = FVector::ZeroVector;
		const bool bPlane = !Normal.IsNearlyZero();
		if (bPlane)
		{
			const FVector N = Normal.GetSafeNormal();
			T1 = FVector::CrossProduct(N, FMath::Abs(N.Z) < .9 ? FVector::UpVector : FVector::ForwardVector).GetSafeNormal();
			T2 = FVector::CrossProduct(N, T1);
		}
		auto Try = [&](const FVector& Q)
		{
			const FVector4f* S = Sum.Find(Key(Q));
			if (!S || S->W <= 0) return false;
			Out = FColor((uint8)FMath::Clamp(FMath::RoundToInt(S->X / S->W), 0, 255), (uint8)FMath::Clamp(FMath::RoundToInt(S->Y / S->W), 0, 255),
				(uint8)FMath::Clamp(FMath::RoundToInt(S->Z / S->W), 0, 255), 255);
			return true;
		};
		if (Try(P)) return true;
		// further and further out; more tries far away, where a random spot is less likely to land on the scanned surface
		for (double R = Cell * 1.5; ; R *= 1.8)
		{
			const double Rr = FMath::Min(R, MaxRadius);
			const int32 Tries = bPlane ? 8 : 6 + (int32)(Rr / Cell);
			for (int32 k = 0; k < Tries; k++)
			{
				FVector Q;
				if (bPlane)
				{
					const double A = Rng.FRand() * UE_DOUBLE_TWO_PI, D = Rr * FMath::Sqrt(FMath::Max(.04, (double)Rng.FRand()));
					Q = P + (T1 * FMath::Cos(A) + T2 * FMath::Sin(A)) * D + Normal.GetSafeNormal() * Rng.FRandRange(-Cell * .8, Cell * .8);
				}
				else Q = P + Rng.GetUnitVector() * Rr * FMath::Pow((double)Rng.FRand(), 1.0 / 3.0);
				if (Try(Q)) return true;
			}
			if (Rr >= MaxRadius) return false;
		}
	}

	// ================================================================================================ scan points on a grid
	void FPointHash::Build(const TArray<FVector>& Points, double InCell)
	{
		Cell = InCell; Cells.Reset();
		for (const FVector& P : Points) Add(P);
	}

	void FPointHash::Add(const FVector& P) { Cells.FindOrAdd(Key(P)).Add(FVector3f(P)); }

	bool FPointHash::Covered(const FVector& P, const FVector& N, double Lateral, double Behind, double Ahead) const
	{
		const FVector A = P - N * Behind, B = P + N * Ahead;
		const FBox Box = FBox(A.ComponentMin(B), A.ComponentMax(B)).ExpandBy(Lateral);
		const FIntVector Lo = Key(Box.Min), Hi = Key(Box.Max);
		const double L2 = Lateral * Lateral;
		for (int32 z = Lo.Z; z <= Hi.Z; z++)
			for (int32 y = Lo.Y; y <= Hi.Y; y++)
				for (int32 x = Lo.X; x <= Hi.X; x++)
				{
					const TArray<FVector3f>* C = Cells.Find(FIntVector(x, y, z));
					if (!C) continue;
					for (const FVector3f& Q : *C)
					{
						const FVector D = FVector(Q) - P;
						const double T = FVector::DotProduct(D, N);
						if (T < -Behind || T > Ahead) continue;
						if (D.SizeSquared() - T * T <= L2) return true;
					}
				}
		return false;
	}

	// ================================================================================================ holes on the predicted shapes
	int32 FillMeshHoles(const FExhMesh& Mesh, const FPointHash& Scan, const FColorGrid* Own, const FColorGrid* All, FColor Fallback,
		const FExhFillParams& P, uint32 Seed, TArray<FVector>& OutPos, TArray<FColor>& OutCol, TArray<FVector>* OutNrm)
	{
		// in chunks of triangles on several threads (a wardrobe is ~20 m² of surface); each chunk has its own random numbers
		const int32 NT = Mesh.Tri.Num() / 3, Per = 1500, Chunks = FMath::DivideAndRoundUp(NT, Per);
		TArray<TArray<FVector>> Pos, Nrm; TArray<TArray<FColor>> Col;
		Pos.SetNum(Chunks); Col.SetNum(Chunks); Nrm.SetNum(Chunks);
		ParallelFor(Chunks, [&](int32 c)
		{
			FillMeshChunk(Mesh, Scan, Own, All, Fallback, P, Seed + 7919u * (uint32)c, c * Per, FMath::Min(NT, (c + 1) * Per), Pos[c], Col[c], Nrm[c]);
		});
		int32 Made = 0;
		for (int32 c = 0; c < Chunks; c++) { OutPos.Append(Pos[c]); OutCol.Append(Col[c]); if (OutNrm) OutNrm->Append(Nrm[c]); Made += Pos[c].Num(); }
		return Made;
	}

	void FillMeshChunk(const FExhMesh& Mesh, const FPointHash& Scan, const FColorGrid* Own, const FColorGrid* All, FColor Fallback,
		const FExhFillParams& P, uint32 Seed, int32 T0, int32 T1, TArray<FVector>& OutPos, TArray<FColor>& OutCol, TArray<FVector>& OutNrm)
	{
		FRandomStream Rng((int32)Seed);
		const double S2 = FMath::Max(.04, P.Spacing * P.Spacing);
		const bool bPlain = Mesh.Plain.Num() == Mesh.Pos.Num();
		TMap<FIntVector, TArray<FVector3f, TInlineAllocator<3>>> Kept;
		auto TooClose = [&Kept, &P](const FVector& Pt)
		{
			const FIntVector K(FMath::FloorToInt(Pt.X / P.MinDist), FMath::FloorToInt(Pt.Y / P.MinDist), FMath::FloorToInt(Pt.Z / P.MinDist));
			for (int32 z = -1; z <= 1; z++) for (int32 y = -1; y <= 1; y++) for (int32 x = -1; x <= 1; x++)
				if (const auto* C = Kept.Find(K + FIntVector(x, y, z)))
					for (const FVector3f& Q : *C) if (FVector::DistSquared(FVector(Q), Pt) < P.MinDist * P.MinDist) return true;
			Kept.FindOrAdd(K).Add(FVector3f(Pt));
			return false;
		};
		for (int32 t = T0 * 3; t < T1 * 3 && t + 2 < Mesh.Tri.Num(); t += 3)
		{
			const int32 Ia = Mesh.Tri[t], Ib = Mesh.Tri[t + 1], Ic = Mesh.Tri[t + 2];
			const FVector A = Mesh.Pos[Ia], B = Mesh.Pos[Ib], C = Mesh.Pos[Ic];
			const FVector Cr = FVector::CrossProduct(B - A, C - A);
			const double Area = Cr.Size() * .5;
			if (Area < 1e-6) continue;
			// a mirror's glass (all three corners coloured by the shape): always drawn, a little denser (it shines)
			const bool bGlass = bPlain && Mesh.Plain[Ia] && Mesh.Plain[Ib] && Mesh.Plain[Ic];
			const double Want = Area / (bGlass ? S2 * .6 : S2);
			int32 Count = FMath::FloorToInt(Want);
			if (Rng.FRand() < Want - Count) Count++;
			for (int32 k = 0; k < Count; k++)
			{
				double U = Rng.FRand(), V = Rng.FRand();
				if (U + V > 1) { U = 1 - U; V = 1 - V; }
				const double Wa = 1 - U - V;
				const FVector Pt = A * Wa + B * U + C * V;
				FVector N = (Mesh.Nrm[Ia] * Wa + Mesh.Nrm[Ib] * U + Mesh.Nrm[Ic] * V).GetSafeNormal();
				if (N.IsNearlyZero()) N = -Cr.GetSafeNormal();   // Unreal winding: clockwise from outside
				if (Pt.Z < P.FloorZ + .5) continue;                          // under the floor
				if (N.Z < -.6 && Pt.Z < P.FloorZ + 20) continue;             // the underside of what stands on the floor
				if (FMath::Abs(N.Z) < .5 && P.RoomBox.bIsValid)
				{
					// a side turned away from the room, against the wall: nobody sees it (and through the points in front it would
					// show as a dark veil). Hung on the wall: always; standing: when the room ends within 80 cm behind it.
					const FVector2D Nh = FVector2D(N.X, N.Y).GetSafeNormal(), Pp(Pt.X, Pt.Y);
					const FVector2D To = (FVector2D(P.RoomCentre.X, P.RoomCentre.Y) - Pp).GetSafeNormal();
					if (FVector2D::DotProduct(Nh, To) < -.3)
					{
						if (P.bWallMounted) continue;
						double Exit = 1e9;   // how far along Nh the room's box ends
						if (Nh.X > 1e-3) Exit = FMath::Min(Exit, (P.RoomBox.Max.X - Pp.X) / Nh.X); else if (Nh.X < -1e-3) Exit = FMath::Min(Exit, (P.RoomBox.Min.X - Pp.X) / Nh.X);
						if (Nh.Y > 1e-3) Exit = FMath::Min(Exit, (P.RoomBox.Max.Y - Pp.Y) / Nh.Y); else if (Nh.Y < -1e-3) Exit = FMath::Min(Exit, (P.RoomBox.Min.Y - Pp.Y) / Nh.Y);
						if (Exit < 80.0) continue;
					}
				}
				if (P.MinDist > 0 && TooClose(Pt)) continue;
				if (!P.bDense && !bGlass && Scan.Covered(Pt, N, P.Lateral, P.Behind, P.Ahead)) continue;   // seen by the scan (the real surface is near)
				FColor Col = Fallback;
				const int32 Near = Wa >= U && Wa >= V ? Ia : U >= V ? Ib : Ic;
				if (bPlain && Mesh.Plain[Near])
				{
					// a colour the shape gave (a mirror's glass): soft streaks, as a reflection would make
					const float L = .86f + .22f * FMath::Sin((float)(Pt.X * .05 + Pt.Z * .09 + Pt.Y * .03)) + Rng.FRandRange(-.05f, .05f);
					const FColor M = Mesh.Col[Near];
					Col = FColor((uint8)FMath::Clamp(M.R * L, 0.f, 255.f), (uint8)FMath::Clamp(M.G * L, 0.f, 255.f), (uint8)FMath::Clamp(M.B * L, 0.f, 255.f), 255);
				}
				else if (P.bDense && Own && Own->Sample(Pt, 3.5, Col)) {}   // what the scan saw right here
				else if (!(Own && Own->Pick(Pt, N, 60.0, Rng, Col)) && !(All && All->Pick(Pt, N, 30.0, Rng, Col)))
				{
					if (Mesh.Col.IsValidIndex(Near)) Col = Mesh.Col[Near];
				}
				// faces turned down or away from the light of the scan were darker in it too
				const float Sh = P.bDense ? 1.f : N.Z < -.3 ? .74f : N.Z < .3 ? .92f : 1.f;   // (dense: the shade is drawn by the material)
				const float Nz = Rng.FRandRange(.94f, 1.06f) * Sh;
				Col = FColor((uint8)FMath::Clamp(Col.R * Nz, 0.f, 255.f), (uint8)FMath::Clamp(Col.G * Nz, 0.f, 255.f), (uint8)FMath::Clamp(Col.B * Nz, 0.f, 255.f), 255);
				OutPos.Add(Pt + N * Rng.FRandRange(-P.Jitter, P.Jitter));
				OutCol.Add(Col);
				OutNrm.Add(N);
			}
		}
	}

	// ================================================================================================ shapes that read: edges, relief, shade
	namespace
	{
		/** Indices of points on a hash grid. */
		struct FIndexHash
		{
			double Cell = 3; TMap<FIntVector, TArray<int32>> Cells;
			FIntVector Key(const FVector& P) const { return FIntVector(FMath::FloorToInt(P.X / Cell), FMath::FloorToInt(P.Y / Cell), FMath::FloorToInt(P.Z / Cell)); }
			void Build(const TArray<FVector>& P, double InCell) { Cell = InCell; for (int32 i = 0; i < P.Num(); i++) Cells.FindOrAdd(Key(P[i])).Add(i); }
			template <typename FFn> void Near(const FVector& P, double Radius, FFn&& Fn) const
			{
				const FIntVector Lo = Key(P - FVector(Radius)), Hi = Key(P + FVector(Radius));
				for (int32 z = Lo.Z; z <= Hi.Z; z++) for (int32 y = Lo.Y; y <= Hi.Y; y++) for (int32 x = Lo.X; x <= Hi.X; x++)
					if (const TArray<int32>* C = Cells.Find(FIntVector(x, y, z))) for (int32 i : *C) Fn(i);
			}
		};
		constexpr int32 PerTask = 2048;
		template <typename FFn> void InBlocks(int32 Num, FFn&& Fn)
		{
			ParallelFor(FMath::DivideAndRoundUp(Num, PerTask), [&](int32 b) { for (int32 i = b * PerTask; i < FMath::Min(Num, (b + 1) * PerTask); i++) Fn(i); });
		}
	}

	void ExhEdges(const TArray<FVector>& Pos, const TArray<FVector>& Nrm, double Radius, TArray<float>& Out)
	{
		Out.Init(0.f, Pos.Num());
		if (Pos.Num() == 0 || Pos.Num() != Nrm.Num() || Radius <= 0) return;
		FIndexHash H; H.Build(Pos, Radius);
		TArray<float> Raw; Raw.Init(0.f, Pos.Num());
		InBlocks(Pos.Num(), [&](int32 i)
		{
			// the average direction of the surface around the sample: 1 long on a flat face, .7 on a right-angled edge, shorter in a groove
			FVector Sum = Nrm[i]; double Sw = 1;
			H.Near(Pos[i], Radius, [&](int32 j)
			{
				if (j == i) return;
				const double D2 = FVector::DistSquared(Pos[i], Pos[j]);
				if (D2 > Radius * Radius || FVector::DotProduct(Nrm[i], Nrm[j]) < -.5) return;   // (the other side of a panel does not count)
				Sum += Nrm[j]; Sw += 1;
			});
			const double E = Sw < 4 ? 0.0 : FMath::SmoothStep(.09, .22, 1.0 - Sum.Size() / Sw);
			Raw[i] = (float)E;
		});
		// a small part that is all edge (a handle) would be one white spot: toned down, so it shows as a part and not as a line
		InBlocks(Pos.Num(), [&](int32 i)
		{
			Out[i] = Raw[i];
			if (Raw[i] < .25f) return;
			int32 n = 0, e = 0;
			H.Near(Pos[i], Radius * 1.9, [&](int32 j) { if (FVector::DistSquared(Pos[i], Pos[j]) < Radius * Radius * 3.6) { n++; if (Raw[j] > .4f) e++; } });
			if (n > 0) Out[i] *= 1.f - .55f * FMath::SmoothStep(.7f, .95f, (float)e / n);
		});
	}

	void ExhEven(TArray<FVector>& Pos, TArray<FVector>& Nrm, TArray<FColor>& Col, double MinDist)
	{
		if (Pos.Num() != Nrm.Num() || Pos.Num() != Col.Num() || MinDist <= 0) return;
		TMap<FIntVector, TArray<FVector3f, TInlineAllocator<3>>> Kept; Kept.Reserve(Pos.Num());
		const double D2 = MinDist * MinDist;
		int32 n = 0;
		for (int32 i = 0; i < Pos.Num(); i++)
		{
			const FIntVector K(FMath::FloorToInt(Pos[i].X / MinDist), FMath::FloorToInt(Pos[i].Y / MinDist), FMath::FloorToInt(Pos[i].Z / MinDist));
			bool bNear = false;
			for (int32 z = -1; z <= 1 && !bNear; z++) for (int32 y = -1; y <= 1 && !bNear; y++) for (int32 x = -1; x <= 1 && !bNear; x++)
				if (const auto* C = Kept.Find(K + FIntVector(x, y, z)))
					for (const FVector3f& Q : *C) if (FVector::DistSquared(FVector(Q), Pos[i]) < D2) { bNear = true; break; }
			if (bNear) continue;
			Kept.FindOrAdd(K).Add(FVector3f(Pos[i]));
			Pos[n] = Pos[i]; Nrm[n] = Nrm[i]; Col[n] = Col[i]; n++;
		}
		Pos.SetNum(n); Nrm.SetNum(n); Col.SetNum(n);
	}

	void ExhConform(TArray<FVector>& Pos, const TArray<FVector>& Nrm, TArray<FVector>& Points, TArray<int32>& PointSample, double Relief)
	{
		PointSample.Init(-1, Points.Num());
		if (Pos.Num() == 0 || Pos.Num() != Nrm.Num() || Points.Num() == 0) return;
		const double Reach = Relief > 2.0 ? Relief + 1.0 : 3.5, Keep = Relief > 2.0 ? .35 : .15;
		FIndexHash Hp; Hp.Build(Points, 4.0);
		TArray<float> D; D.Init(0.f, Pos.Num());
		InBlocks(Pos.Num(), [&](int32 i)
		{
			double Sw = 0, Sh = 0;
			Hp.Near(Pos[i], FMath::Max(Reach, 4.5), [&](int32 j)
			{
				const FVector V = Points[j] - Pos[i];
				const double H = FVector::DotProduct(V, Nrm[i]), L2 = V.SizeSquared() - H * H;
				if (FMath::Abs(H) > Reach || L2 > 20.0) return;
				const double W = FMath::Exp(-L2 / 10.0); Sw += W; Sh += W * H;
			});
			D[i] = (float)FMath::Clamp(Sh / (Sw + .5), -Relief, Relief);
		});
		FIndexHash Hs; Hs.Build(Pos, 4.0);
		InBlocks(Points.Num(), [&](int32 j)
		{
			double Best = 1e9, Bh = 0; int32 Bi = -1;
			Hs.Near(Points[j], Reach, [&](int32 i)
			{
				const FVector V = Points[j] - Pos[i];
				const double H = FVector::DotProduct(V, Nrm[i]), L2 = V.SizeSquared() - H * H;
				if (FMath::Abs(H) > Reach || L2 > 4.0) return;
				const double Score = L2 + H * H * .5;
				if (Score < Best) { Best = Score; Bh = H; Bi = i; }
			});
			PointSample[j] = Bi;
			if (Bi >= 0) Points[j] -= Nrm[Bi] * (Bh - D[Bi]) * (1.0 - Keep);
		});
		for (int32 i = 0; i < Pos.Num(); i++) Pos[i] += Nrm[i] * (double)D[i];
	}

	double ExhShade(const FVector& N)
	{
		static const FVector A = FVector(.8, .45, .1).GetSafeNormal(), B = FVector(-.35, .9, 0).GetSafeNormal();
		return FMath::Clamp(.2 + .62 * FMath::Max(0.0, N.Z) + .3 * FMath::Abs(FVector::DotProduct(N, A)) + .08 * FMath::Max(0.0, FVector::DotProduct(N, B)) - .12 * FMath::Max(0.0, -N.Z), 0.0, 1.0);
	}

	uint8 ExhFormClass(double Shade, double Edge)
	{
		if (Edge > .25) return (uint8)(24 + FMath::Clamp(FMath::RoundToInt((Edge - .25) / .75 * 7.0), 0, 7));
		return (uint8)(1 + FMath::Clamp(FMath::RoundToInt(Shade * 22.0), 0, 22));
	}

	// ================================================================================================ a mirror's glass
	bool FExhGlass::Make(const FExhMesh& Mesh)
	{
		Cells.Reset();
		if (Mesh.Plain.Num() != Mesh.Pos.Num()) return false;
		FVector C = FVector::ZeroVector, Nn = FVector::ZeroVector; int32 K = 0;
		for (int32 v = 0; v < Mesh.Pos.Num(); v++) if (Mesh.Plain[v]) { C += Mesh.Pos[v]; Nn += Mesh.Nrm[v]; K++; }
		if (K < 4 || Nn.IsNearlyZero()) return false;
		O = C / K; N = Nn.GetSafeNormal();
		U = FVector::CrossProduct(FMath::Abs(N.Z) < .9 ? FVector::UpVector : FVector::ForwardVector, N).GetSafeNormal();
		V = FVector::CrossProduct(N, U);
		for (int32 v = 0; v < Mesh.Pos.Num(); v++)
			if (Mesh.Plain[v])
			{
				const FVector D = Mesh.Pos[v] - O;
				Cells.Add(FIntPoint(FMath::FloorToInt(FVector::DotProduct(D, U) / Cell), FMath::FloorToInt(FVector::DotProduct(D, V) / Cell)));
			}
		// close the gaps between the vertices (the glass is a grid of a few cm)
		TSet<FIntPoint> Grown = Cells;
		for (int32 Pass = 0; Pass < 2; Pass++)
		{
			TSet<FIntPoint> Next = Grown;
			for (const FIntPoint& Q : Grown)
				for (const FIntPoint& D : { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) })
				{
					// only between glass cells: a gap with glass on both sides
					if (Grown.Contains(Q + D * 2) || Grown.Contains(Q + D * 3)) Next.Add(Q + D);
				}
			Grown = MoveTemp(Next);
		}
		Cells = MoveTemp(Grown);
		return Cells.Num() > 0;
	}

	bool FExhGlass::Behind(const FVector& P, double Depth) const
	{
		const FVector D = P - O;
		const double Along = FVector::DotProduct(D, N);
		if (Along > 1.0 || Along < -Depth) return false;
		// the reflection seen through the glass: back along the line of sight it stays within the outline only near the glass,
		// so the outline is checked on the glass plane right in front (straight projection)
		return Cells.Contains(FIntPoint(FMath::FloorToInt(FVector::DotProduct(D, U) / Cell), FMath::FloorToInt(FVector::DotProduct(D, V) / Cell)));
	}

	// ================================================================================================ holes in the floor
	int32 FillFloorHoles(const TArray<FVector>& FloorPoints, const TArray<FColor>& FloorColors, const TSet<FIntPoint>& Blocked, const FPointHash& Scan,
		const FExhFillParams& P, uint32 Seed, TArray<FVector>& OutPos, TArray<FColor>& OutCol)
	{
		if (FloorPoints.Num() < 100 || FloorColors.Num() != FloorPoints.Num()) return 0;
		const double C = ExhFloorCell;
		auto CellOf = [C](const FVector& X) { return FIntPoint(FMath::FloorToInt(X.X / C), FMath::FloorToInt(X.Y / C)); };
		FIntPoint Lo(INT32_MAX, INT32_MAX), Hi(INT32_MIN, INT32_MIN);
		FColorGrid Col; Col.Reset(2.5);
		for (int32 i = 0; i < FloorPoints.Num(); i++)
		{
			const FIntPoint K = CellOf(FloorPoints[i]);
			Lo = FIntPoint(FMath::Min(Lo.X, K.X), FMath::Min(Lo.Y, K.Y)); Hi = FIntPoint(FMath::Max(Hi.X, K.X), FMath::Max(Hi.Y, K.Y));
			Col.Add(FVector(FloorPoints[i].X, FloorPoints[i].Y, P.FloorZ), FloorColors[i]);   // flattened onto the floor plane
		}
		Lo -= FIntPoint(16, 16); Hi += FIntPoint(16, 16);   // room for the walls round the floor
		const int32 W = Hi.X - Lo.X + 1, H = Hi.Y - Lo.Y + 1;
		if (W <= 2 || H <= 2 || (int64)W * H > 4000000) return 0;
		auto Idx = [&](int32 X, int32 Y) { return (Y - Lo.Y) * W + (X - Lo.X); };
		TArray<uint8> Occ; Occ.SetNumZeroed(W * H);
		for (const FVector& X : FloorPoints) Occ[Idx(CellOf(X).X, CellOf(X).Y)] = 1;
		// the floor's median colour (for a spot nothing is near)
		FColor Median(110, 100, 90, 255);
		{
			TArray<uint8> R, G, B;
			for (int32 i = 0; i < FloorColors.Num(); i += FMath::Max(1, FloorColors.Num() / 4000)) { R.Add(FloorColors[i].R); G.Add(FloorColors[i].G); B.Add(FloorColors[i].B); }
			R.Sort(); G.Sort(); B.Sort();
			if (R.Num()) Median = FColor(R[R.Num() / 2], G[G.Num() / 2], B[B.Num() / 2], 255);
		}
		// everything the scan saw from the floor up to 2.5 m, seen from above: the walls and furniture that close the room
		TArray<uint16> Any; Any.SetNumZeroed(W * H);
		for (const TPair<FIntVector, TArray<FVector3f>>& Cell : Scan.Cells)
			for (const FVector3f& Q : Cell.Value)
			{
				if (Q.Z < P.FloorZ - 5 || Q.Z > P.FloorZ + 250) continue;
				const FIntPoint K = CellOf(FVector(Q));
				if (K.X < Lo.X || K.Y < Lo.Y || K.X > Hi.X || K.Y > Hi.Y) continue;
				uint16& A = Any[Idx(K.X, K.Y)]; if (A < 60000) A++;
			}
		for (int32 i = 0; i < W * H; i++) if (Occ[i]) Any[i] = FMath::Max<uint16>(Any[i], 2);
		// a hole is closed in by what was scanned: walking out from it in 8 directions meets walls, furniture or floor in at
		// least 7 (beyond a wall, half of the ways lead out into nothing). Diagonal steps look at both side cells too.
		auto Enclosed = [&](int32 X, int32 Y)
		{
			static const int32 D8[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
			int32 Hit = 0;
			for (const auto& D : D8)
			{
				bool bHit = false;
				for (int32 s = 1; s <= 90 && !bHit; s++)
				{
					const int32 Xs = X + D[0] * s, Ys = Y + D[1] * s;
					if (Xs < Lo.X || Ys < Lo.Y || Xs > Hi.X || Ys > Hi.Y) break;
					bHit = Any[Idx(Xs, Ys)] >= 2;
					if (!bHit && D[0] && D[1])
					{
						const int32 Xa = Xs - D[0], Yb = Ys - D[1];
						bHit = (Xa >= Lo.X && Xa <= Hi.X && Any[Idx(Xa, Ys)] >= 2) || (Yb >= Lo.Y && Yb <= Hi.Y && Any[Idx(Xs, Yb)] >= 2);
					}
				}
				Hit += bHit;
			}
			return Hit >= 7;
		};
		// how far each empty cell is from the floor (cells): only holes with floor around them, not the space beyond the room
		TArray<int32> Dist; Dist.Init(INT32_MAX, W * H);
		TArray<int32> Queue;
		for (int32 i = 0; i < W * H; i++) if (Occ[i]) { Dist[i] = 0; Queue.Add(i); }
		const int32 MaxD = FMath::CeilToInt(110.0 / C);
		for (int32 q = 0; q < Queue.Num(); q++)
		{
			const int32 i = Queue[q], x = i % W, y = i / W;
			if (Dist[i] >= MaxD) continue;
			const int32 Nb[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
			for (const auto& d : Nb)
			{
				const int32 X2 = x + d[0], Y2 = y + d[1];
				if (X2 < 0 || Y2 < 0 || X2 >= W || Y2 >= H) continue;
				const int32 j = Y2 * W + X2;
				if (Dist[j] > Dist[i] + 1) { Dist[j] = Dist[i] + 1; Queue.Add(j); }
			}
		}
		FRandomStream Rng((int32)Seed);
		const int32 Sub = FMath::Max(1, FMath::CeilToInt(C / P.Spacing));
		const double Sc = C / Sub;
		int32 Made = 0;
		// the empty cells of the holes, then also the partly seen cells round them (their seen part stays as scanned)
		TArray<uint8> Hole; Hole.SetNumZeroed(W * H);
		for (int32 y = Lo.Y; y <= Hi.Y; y++)
			for (int32 x = Lo.X; x <= Hi.X; x++)
			{
				const int32 i = Idx(x, y);
				if (Occ[i] || Dist[i] > MaxD || Blocked.Contains(FIntPoint(x, y))) continue;
				if (Any[i] >= 6) continue;   // something stands right there (the foot of a wall, a box nobody named)
				if (Enclosed(x, y)) Hole[i] = 1;
			}
		TArray<uint8> Fill = Hole;
		for (int32 y = Lo.Y + 1; y < Hi.Y; y++)
			for (int32 x = Lo.X + 1; x < Hi.X; x++)
				if (Hole[Idx(x, y)])
					for (int32 dy = -1; dy <= 1; dy++) for (int32 dx = -1; dx <= 1; dx++)
						if (Occ[Idx(x + dx, y + dy)] && !Blocked.Contains(FIntPoint(x + dx, y + dy))) Fill[Idx(x + dx, y + dy)] = 1;
		for (int32 y = Lo.Y; y <= Hi.Y; y++)
			for (int32 x = Lo.X; x <= Hi.X; x++)
			{
				if (!Fill[Idx(x, y)]) continue;
				for (int32 sy = 0; sy < Sub; sy++)
					for (int32 sx = 0; sx < Sub; sx++)
					{
						const FVector Pt((x * C) + (sx + Rng.FRand()) * Sc, (y * C) + (sy + Rng.FRand()) * Sc, P.FloorZ + Rng.FRandRange(-P.Jitter, P.Jitter));
						if (Scan.Covered(Pt, FVector::UpVector, P.Lateral, 4.0, 8.0)) continue;
						FColor Cc = Median;
						if (!Col.Pick(FVector(Pt.X, Pt.Y, P.FloorZ), FVector::UpVector, 80.0, Rng, Cc)) Cc = Median;
						const float Nz = Rng.FRandRange(.94f, 1.05f);
						OutPos.Add(Pt);
						OutCol.Add(FColor((uint8)FMath::Clamp(Cc.R * Nz, 0.f, 255.f), (uint8)FMath::Clamp(Cc.G * Nz, 0.f, 255.f), (uint8)FMath::Clamp(Cc.B * Nz, 0.f, 255.f), 255));
						Made++;
					}
			}
		return Made;
	}

	// ================================================================================================ the dust over the room
	bool FRevealVolume::Init(const FBox& Box, int32 MaxVoxels, int32 MaxTex)
	{
		W = H = 0; Tex.Reset(); NowF.Reset(); Touch.Reset(); Active.Reset();
		if (!Box.IsValid) return false;
		const FVector Sz = Box.GetSize().ComponentMax(FVector(10));
		double C = FMath::Max(2.5, FMath::Pow(Sz.X * Sz.Y * Sz.Z / FMath::Max(1000, MaxVoxels), 1.0 / 3.0));
		for (int32 Guard = 0; Guard < 200; Guard++, C *= 1.06)
		{
			N = FIntVector(FMath::Max(1, FMath::CeilToInt(Sz.X / C)), FMath::Max(1, FMath::CeilToInt(Sz.Y / C)), FMath::Max(1, FMath::CeilToInt(Sz.Z / C)));
			TilesX = FMath::Clamp(FMath::CeilToInt(FMath::Sqrt((double)N.Z * N.Y / N.X)), 1, N.Z);
			const int32 TilesY = FMath::DivideAndRoundUp(N.Z, TilesX);
			W = TilesX * N.X; H = TilesY * N.Y;
			if (W <= MaxTex && H <= MaxTex && (int64)N.X * N.Y * N.Z <= MaxVoxels) break;
		}
		Min = Box.Min; Cell = C;
		const int32 Vox = N.X * N.Y * N.Z;
		Tex.SetNumZeroed(W * H * 4);
		for (int32 i = 3; i < Tex.Num(); i += 4) Tex[i] = 255;
		NowF.Init(0.f, Vox); Touch.Init(-1e9f, Vox);
		DirtyLo = FIntVector(0); DirtyHi = N - FIntVector(1);
		return true;
	}

	int32 FRevealVolume::VoxelAt(const FVector& P) const
	{
		if (!IsValid()) return -1;
		const FVector G = (P - Min) / Cell;
		const int32 X = FMath::FloorToInt(G.X), Y = FMath::FloorToInt(G.Y), Z = FMath::FloorToInt(G.Z);
		if (X < 0 || Y < 0 || Z < 0 || X >= N.X || Y >= N.Y || Z >= N.Z) return -1;
		return Index(X, Y, Z);
	}

	void FRevealVolume::Write(int32 I)
	{
		const FIntVector V = Coord(I);
		uint8* T = &Tex[TexelOf(V.X, V.Y, V.Z) * 4];
		const uint8 Now = (uint8)FMath::Clamp(FMath::RoundToInt(NowF[I] * 255.f), 0, 255);
		T[2] = Now;                       // R: now
		T[1] = FMath::Max(T[1], Now);     // G: ever
		if (DirtyHi.X < DirtyLo.X) { DirtyLo = DirtyHi = V; }
		else { DirtyLo = FIntVector(FMath::Min(DirtyLo.X, V.X), FMath::Min(DirtyLo.Y, V.Y), FMath::Min(DirtyLo.Z, V.Z)); DirtyHi = FIntVector(FMath::Max(DirtyHi.X, V.X), FMath::Max(DirtyHi.Y, V.Y), FMath::Max(DirtyHi.Z, V.Z)); }
	}

	bool FRevealVolume::Sweep(const FVector& Hand, double Radius, double DeltaSeconds, double Rate, double Time)
	{
		if (!IsValid() || Radius <= 0) return false;
		const double Hold = FMath::Min(Radius * 1.6, Radius + 25.0), Inner = Radius * .55;   // what is just around the hand does not settle back yet
		const float K = 1.f - FMath::Exp(-(float)(Rate * DeltaSeconds));
		const FVector G0 = (Hand - FVector(Hold) - Min) / Cell, G1 = (Hand + FVector(Hold) - Min) / Cell;
		const int32 X0 = FMath::Max(0, FMath::FloorToInt(G0.X)), Y0 = FMath::Max(0, FMath::FloorToInt(G0.Y)), Z0 = FMath::Max(0, FMath::FloorToInt(G0.Z));
		const int32 X1 = FMath::Min(N.X - 1, FMath::FloorToInt(G1.X)), Y1 = FMath::Min(N.Y - 1, FMath::FloorToInt(G1.Y)), Z1 = FMath::Min(N.Z - 1, FMath::FloorToInt(G1.Z));
		bool bChanged = false;
		const double Hold2 = Hold * Hold, Radius2 = Radius * Radius;
		for (int32 z = Z0; z <= Z1; z++)
			for (int32 y = Y0; y <= Y1; y++)
			{
				const double Yz2 = FMath::Square(Min.Z + (z + .5) * Cell - Hand.Z) + FMath::Square(Min.Y + (y + .5) * Cell - Hand.Y);
				if (Yz2 >= Hold2) continue;
				for (int32 x = X0; x <= X1; x++)
				{
					const double D2 = Yz2 + FMath::Square(Min.X + (x + .5) * Cell - Hand.X);
					if (D2 >= Hold2) continue;
					const int32 I = Index(x, y, z);
					Touch[I] = (float)Time;
					if (D2 >= Radius2 || NowF[I] >= 1.f) continue;   // most of a wide sweep is bare already
					const double D = FMath::Sqrt(D2);
					const float T = 1.f - (float)FMath::SmoothStep(Inner, Radius, D);
					if (T <= NowF[I]) continue;
					if (NowF[I] <= 0.f) Active.Add(I);
					NowF[I] = FMath::Min(T, NowF[I] + (T - NowF[I]) * K + .004f);
					Write(I);
					bChanged = true;
				}
			}
		return bChanged;
	}

	bool FRevealVolume::SweepOf(const TArray<int32>& Voxels, const FVector& Hand, double Radius, double DeltaSeconds, double Rate, double Time)
	{
		if (!IsValid() || Radius <= 0) return false;
		const float K = 1.f - FMath::Exp(-(float)(Rate * DeltaSeconds));
		bool bChanged = false;
		for (int32 I : Voxels)
		{
			if (!NowF.IsValidIndex(I)) continue;
			const FIntVector C = Coord(I);
			const double D = FVector::Dist(Min + FVector(C.X + .5, C.Y + .5, C.Z + .5) * Cell, Hand);
			if (D >= Radius) continue;
			Touch[I] = (float)Time;
			const float T = 1.f - (float)FMath::SmoothStep(Radius * .8, Radius, D);
			if (NowF[I] >= 1.f || T <= NowF[I]) continue;
			if (NowF[I] <= 0.f) Active.Add(I);
			NowF[I] = FMath::Min(T, NowF[I] + (T - NowF[I]) * K + .004f);
			Write(I);
			bChanged = true;
		}
		return bChanged;
	}

	bool FRevealVolume::Settle(double DeltaSeconds, double RefillSeconds, double Delay, double Time)
	{
		if (Active.IsEmpty()) return false;
		const float D = (float)(DeltaSeconds / FMath::Max(.1, RefillSeconds));
		bool bChanged = false;
		for (int32 k = Active.Num() - 1; k >= 0; k--)
		{
			const int32 I = Active[k];
			if (Time - Touch[I] < Delay) continue;
			NowF[I] = FMath::Max(0.f, NowF[I] - D);
			Write(I);
			bChanged = true;
			if (NowF[I] <= 0.f) Active.RemoveAtSwap(k, 1, EAllowShrinking::No);
		}
		return bChanged;
	}

	void FRevealVolume::SetAll(bool bBare)
	{
		if (!IsValid()) return;
		for (int32 i = 0; i < Tex.Num(); i += 4) { Tex[i + 2] = bBare ? 255 : 0; Tex[i + 1] = bBare ? 255 : 0; }
		for (float& V : NowF) V = bBare ? 1.f : 0.f;
		for (float& V : Touch) V = -1e9f;
		Active.Reset();
		if (bBare) for (int32 i = 0; i < NowF.Num(); i++) Active.Add(i);
		DirtyLo = FIntVector(0); DirtyHi = N - FIntVector(1);
	}

	float FRevealVolume::EverAt(int32 I) const
	{
		if (!NowF.IsValidIndex(I)) return 0.f;
		const FIntVector V = Coord(I);
		return Tex[TexelOf(V.X, V.Y, V.Z) * 4 + 1] / 255.f;
	}

	float FRevealVolume::EverShare(const TArray<int32>& Voxels) const
	{
		if (Voxels.IsEmpty()) return 0.f;
		int32 Bare = 0; for (int32 I : Voxels) if (EverAt(I) > .5f) Bare++;
		return (float)Bare / Voxels.Num();
	}

	bool FRevealVolume::TakeDirty(FIntVector& Lo, FIntVector& Hi)
	{
		if (DirtyHi.X < DirtyLo.X) return false;
		Lo = DirtyLo; Hi = DirtyHi;
		DirtyLo = FIntVector(0); DirtyHi = FIntVector(-1);
		return true;
	}

	void FRevealVolume::Params(FLinearColor& A, FLinearColor& B, FLinearColor& C) const
	{
		A = FLinearColor(Min.X, Min.Y, Min.Z, Cell);
		B = FLinearColor(N.X, N.Y, N.Z, TilesX);
		C = FLinearColor(W, H, 0, 0);
	}
}
