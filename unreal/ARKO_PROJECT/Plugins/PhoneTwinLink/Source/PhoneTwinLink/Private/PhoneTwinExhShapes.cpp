// Exhibition mode: shapes that look like the object. The collision cells give a blob; the name and the scan points say
// more: a bed is a box with a headboard, a photo is a thin framed panel, a waste bin is a cylinder with an open top.
// Everything here works on plain arrays (cm, actor frame, Z up) so the automation tests can run it without a world.
#include "PhoneTwinExhibition.h"

namespace PhoneTwin
{
	// ================================================================================================ names
	namespace
	{
		struct FRule { const TCHAR* Word; bool bWhole; EExhShape Kind; const TCHAR* Style; };

		// Korean names from the collision editor. Order matters: the more specific word first (책상 before 책,
		// 휴지통 before 휴지, 화장대 before 화장품, 병풍 before 병, tv장 before tv…).
		const FRule GNameRules[] = {
			{ TEXT("휴지통"), false, EExhShape::Cylinder, TEXT("bin") }, { TEXT("쓰레기통"), false, EExhShape::Cylinder, TEXT("bin") },
			{ TEXT("분리수거"), false, EExhShape::Cylinder, TEXT("bin") }, { TEXT("바구니"), false, EExhShape::Cylinder, TEXT("bin") },
			{ TEXT("병풍"), false, EExhShape::Surface, TEXT("") }, { TEXT("이불"), false, EExhShape::Surface, TEXT("") },
			{ TEXT("화장대"), false, EExhShape::Box, TEXT("dresser") }, { TEXT("서랍"), false, EExhShape::Box, TEXT("dresser") },
			{ TEXT("수납장"), false, EExhShape::Box, TEXT("dresser") }, { TEXT("협탁"), false, EExhShape::Box, TEXT("dresser") },
			{ TEXT("tv장"), false, EExhShape::Box, TEXT("dresser") }, { TEXT("티비장"), false, EExhShape::Box, TEXT("dresser") },
			{ TEXT("거실장"), false, EExhShape::Box, TEXT("dresser") }, { TEXT("콘솔"), false, EExhShape::Box, TEXT("dresser") },
			{ TEXT("장롱"), false, EExhShape::Box, TEXT("wardrobe") }, { TEXT("옷장"), false, EExhShape::Box, TEXT("wardrobe") },
			{ TEXT("붙박이"), false, EExhShape::Box, TEXT("wardrobe") }, { TEXT("신발장"), false, EExhShape::Box, TEXT("wardrobe") },
			{ TEXT("찬장"), false, EExhShape::Box, TEXT("wardrobe") }, { TEXT("장식장"), false, EExhShape::Box, TEXT("wardrobe") },
			{ TEXT("책상"), false, EExhShape::Box, TEXT("table") }, { TEXT("탁자"), false, EExhShape::Box, TEXT("table") },
			{ TEXT("테이블"), false, EExhShape::Box, TEXT("table") }, { TEXT("식탁"), false, EExhShape::Box, TEXT("table") },
			{ TEXT("밥상"), false, EExhShape::Box, TEXT("table") }, { TEXT("좌탁"), false, EExhShape::Box, TEXT("table") },
			{ TEXT("책장"), false, EExhShape::Box, TEXT("box") }, { TEXT("책꽂이"), false, EExhShape::Box, TEXT("box") },
			{ TEXT("선반"), false, EExhShape::Box, TEXT("box") },
			{ TEXT("침대"), false, EExhShape::Box, TEXT("bed") }, { TEXT("매트리스"), false, EExhShape::Box, TEXT("bed") },
			{ TEXT("의자"), false, EExhShape::Box, TEXT("chair") }, { TEXT("소파"), false, EExhShape::Box, TEXT("couch") },
			{ TEXT("쇼파"), false, EExhShape::Box, TEXT("couch") },
			{ TEXT("냉장고"), false, EExhShape::Box, TEXT("fridge") }, { TEXT("김치냉장고"), false, EExhShape::Box, TEXT("fridge") },
			{ TEXT("세탁기"), false, EExhShape::Box, TEXT("box") }, { TEXT("전자레인지"), false, EExhShape::Box, TEXT("box") },
			{ TEXT("노트북"), false, EExhShape::Box, TEXT("box") },
			{ TEXT("성경"), false, EExhShape::Box, TEXT("book") }, { TEXT("공책"), false, EExhShape::Box, TEXT("book") },
			{ TEXT("앨범"), false, EExhShape::Box, TEXT("book") }, { TEXT("사전"), false, EExhShape::Box, TEXT("book") },
			{ TEXT("책"), false, EExhShape::Box, TEXT("book") },
			{ TEXT("상자"), false, EExhShape::Box, TEXT("box") }, { TEXT("박스"), false, EExhShape::Box, TEXT("box") },
			{ TEXT("가방"), false, EExhShape::Box, TEXT("box") }, { TEXT("캐리어"), false, EExhShape::Box, TEXT("box") },
			{ TEXT("트렁크"), false, EExhShape::Box, TEXT("box") },
			{ TEXT("거울"), false, EExhShape::Panel, TEXT("mirror") },
			{ TEXT("액자"), false, EExhShape::Panel, TEXT("frame") }, { TEXT("사진"), false, EExhShape::Panel, TEXT("frame") },
			{ TEXT("그림"), false, EExhShape::Panel, TEXT("frame") }, { TEXT("포스터"), false, EExhShape::Panel, TEXT("frame") },
			{ TEXT("표창"), false, EExhShape::Panel, TEXT("frame") }, { TEXT("상장"), false, EExhShape::Panel, TEXT("frame") },
			{ TEXT("증명서"), false, EExhShape::Panel, TEXT("frame") }, { TEXT("자격증"), false, EExhShape::Panel, TEXT("frame") },
			{ TEXT("졸업장"), false, EExhShape::Panel, TEXT("frame") }, { TEXT("임명장"), false, EExhShape::Panel, TEXT("frame") },
			{ TEXT("감사패"), false, EExhShape::Panel, TEXT("frame") }, { TEXT("칠판"), false, EExhShape::Panel, TEXT("frame") },
			{ TEXT("게시판"), false, EExhShape::Panel, TEXT("frame") }, { TEXT("키보드"), false, EExhShape::Box, TEXT("box") },
			{ TEXT("보드"), false, EExhShape::Panel, TEXT("frame") },
			{ TEXT("달력"), false, EExhShape::Panel, TEXT("calendar") },
			{ TEXT("모니터"), false, EExhShape::Panel, TEXT("screen") }, { TEXT("텔레비"), false, EExhShape::Panel, TEXT("screen") },
			{ TEXT("티비"), false, EExhShape::Panel, TEXT("screen") }, { TEXT("tv"), false, EExhShape::Panel, TEXT("screen") },
			{ TEXT("화면"), false, EExhShape::Panel, TEXT("screen") },
			{ TEXT("창문"), false, EExhShape::Panel, TEXT("window") }, { TEXT("창"), true, EExhShape::Panel, TEXT("window") },
			{ TEXT("현관문"), false, EExhShape::Panel, TEXT("door") }, { TEXT("방문"), false, EExhShape::Panel, TEXT("door") },
			{ TEXT("출입문"), false, EExhShape::Panel, TEXT("door") }, { TEXT("문"), true, EExhShape::Panel, TEXT("door") },
			{ TEXT("door"), false, EExhShape::Panel, TEXT("door") },
			{ TEXT("휴지"), false, EExhShape::Cylinder, TEXT("roll") }, { TEXT("두루마리"), false, EExhShape::Cylinder, TEXT("roll") },
			{ TEXT("키친타월"), false, EExhShape::Cylinder, TEXT("roll") },
			{ TEXT("화장품"), false, EExhShape::Cylinder, TEXT("bottle") }, { TEXT("로션"), false, EExhShape::Cylinder, TEXT("bottle") },
			{ TEXT("향수"), false, EExhShape::Cylinder, TEXT("bottle") }, { TEXT("물병"), false, EExhShape::Cylinder, TEXT("bottle") },
			{ TEXT("꽃병"), false, EExhShape::Cylinder, TEXT("bottle") }, { TEXT("화병"), false, EExhShape::Cylinder, TEXT("bottle") },
			{ TEXT("병"), false, EExhShape::Cylinder, TEXT("bottle") },
			{ TEXT("컵"), false, EExhShape::Cylinder, TEXT("cup") }, { TEXT("머그"), false, EExhShape::Cylinder, TEXT("cup") },
			{ TEXT("그릇"), false, EExhShape::Cylinder, TEXT("cup") }, { TEXT("냄비"), false, EExhShape::Cylinder, TEXT("cup") },
			{ TEXT("통"), false, EExhShape::Cylinder, TEXT("can") }, { TEXT("캔"), false, EExhShape::Cylinder, TEXT("can") },
			{ TEXT("양초"), false, EExhShape::Cylinder, TEXT("can") },
		};

		// AI labels (COCO, English).
		const FRule GLabelRules[] = {
			{ TEXT("bed"), true, EExhShape::Box, TEXT("bed") }, { TEXT("couch"), true, EExhShape::Box, TEXT("couch") },
			{ TEXT("chair"), true, EExhShape::Box, TEXT("chair") }, { TEXT("bench"), true, EExhShape::Box, TEXT("couch") },
			{ TEXT("dining table"), true, EExhShape::Box, TEXT("table") }, { TEXT("refrigerator"), true, EExhShape::Box, TEXT("fridge") },
			{ TEXT("book"), true, EExhShape::Box, TEXT("book") }, { TEXT("suitcase"), true, EExhShape::Box, TEXT("box") },
			{ TEXT("laptop"), true, EExhShape::Box, TEXT("box") }, { TEXT("microwave"), true, EExhShape::Box, TEXT("box") },
			{ TEXT("oven"), true, EExhShape::Box, TEXT("box") }, { TEXT("keyboard"), true, EExhShape::Box, TEXT("box") },
			{ TEXT("remote"), true, EExhShape::Box, TEXT("box") }, { TEXT("cell phone"), true, EExhShape::Box, TEXT("box") },
			{ TEXT("tv"), true, EExhShape::Panel, TEXT("screen") },
			{ TEXT("bottle"), true, EExhShape::Cylinder, TEXT("bottle") }, { TEXT("vase"), true, EExhShape::Cylinder, TEXT("bottle") },
			{ TEXT("cup"), true, EExhShape::Cylinder, TEXT("cup") }, { TEXT("bowl"), true, EExhShape::Cylinder, TEXT("cup") },
			{ TEXT("wine glass"), true, EExhShape::Cylinder, TEXT("cup") },
		};

		/** "문_2", "사진 3" -> "문", "사진" (the editor numbers copies) */
		FString BaseName(const FString& In)
		{
			FString S = In.TrimStartAndEnd().ToLower();
			while (S.Len() && (FChar::IsDigit(S[S.Len() - 1]) || S[S.Len() - 1] == TEXT('_') || S[S.Len() - 1] == TEXT(' ') || S[S.Len() - 1] == TEXT('-')))
				S.LeftChopInline(1);
			return S;
		}

		bool Match(const FString& S, const FRule& R) { return R.bWhole ? S == R.Word : S.Contains(R.Word); }
	}

	EExhShape ExhShapeFor(const FString& Name, const FString& Label, FString& Style)
	{
		const FString N = BaseName(Name), L = Label.TrimStartAndEnd().ToLower();
		for (const FRule& R : GNameRules) if (!N.IsEmpty() && Match(N, R)) { Style = R.Style; return R.Kind; }
		for (const FRule& R : GLabelRules) if (Match(L, R)) { Style = R.Style; return R.Kind; }
		Style.Reset();
		return EExhShape::Surface;
	}

	FString ExhStyleWord(const FString& Style)
	{
		static const TMap<FString, FString> Words = {
			{ TEXT("bed"), TEXT("침대") }, { TEXT("wardrobe"), TEXT("장롱") }, { TEXT("dresser"), TEXT("서랍장") }, { TEXT("fridge"), TEXT("냉장고") },
			{ TEXT("table"), TEXT("탁자") }, { TEXT("chair"), TEXT("의자") }, { TEXT("couch"), TEXT("소파") }, { TEXT("book"), TEXT("책") },
			{ TEXT("box"), TEXT("상자") }, { TEXT("frame"), TEXT("액자") }, { TEXT("mirror"), TEXT("거울") }, { TEXT("door"), TEXT("문") },
			{ TEXT("window"), TEXT("창") }, { TEXT("calendar"), TEXT("달력") }, { TEXT("screen"), TEXT("화면") }, { TEXT("bin"), TEXT("휴지통") },
			{ TEXT("roll"), TEXT("두루마리") }, { TEXT("bottle"), TEXT("병") }, { TEXT("cup"), TEXT("컵") }, { TEXT("can"), TEXT("통") } };
		const FString* W = Words.Find(Style);
		return W ? *W : FString();
	}

	FString ExhShapeWord(EExhShape Shape, const FString& Style)
	{
		const TCHAR* K = Shape == EExhShape::Box ? TEXT("상자형") : Shape == EExhShape::Panel ? TEXT("판") : Shape == EExhShape::Cylinder ? TEXT("원통")
			: Shape == EExhShape::Surface ? TEXT("스캔 표면") : TEXT("칸");
		const FString W = ExhStyleWord(Style);
		return W.Len() ? FString::Printf(TEXT("%s·%s"), K, *W) : FString(K);
	}

	// ================================================================================================ mesh building
	namespace
	{
		double Pct(TArray<double> V, double P)
		{
			if (V.IsEmpty()) return 0;
			V.Sort();
			const double X = FMath::Clamp(P, 0.0, 1.0) * (V.Num() - 1);
			const int32 I = FMath::FloorToInt(X), J = FMath::Min(I + 1, V.Num() - 1);
			return FMath::Lerp(V[I], V[J], X - I);
		}

		/** Appends grid patches; the winding of every quad follows the outward normals the patch gives (Unreal: clockwise from outside). */
		struct FBuilder
		{
			FExhMesh& M;
			explicit FBuilder(FExhMesh& In) : M(In) {}

			/** F(u, v, Position, OutwardNormal). bFaceNormals: replace the given normals by the faces' (relief surfaces). */
			void Patch(const TArray<double>& Us, const TArray<double>& Vs, TFunctionRef<void(double, double, FVector&, FVector&)> F, bool bFaceNormals = false)
			{
				const int32 Nu = Us.Num(), Nv = Vs.Num();
				if (Nu < 2 || Nv < 2) return;
				const int32 Base = M.Pos.Num(), T0 = M.Tri.Num();
				for (int32 j = 0; j < Nv; j++)
					for (int32 i = 0; i < Nu; i++)
					{
						FVector P, N; F(Us[i], Vs[j], P, N);
						M.Pos.Add(P); M.Nrm.Add(N.GetSafeNormal());
					}
				auto Tri = [this](int32 x, int32 y, int32 z)
				{
					if (FVector::CrossProduct(M.Pos[y] - M.Pos[x], M.Pos[z] - M.Pos[x]).SizeSquared() > 1e-10) M.Tri.Append({ x, y, z });
				};
				for (int32 j = 0; j + 1 < Nv; j++)
					for (int32 i = 0; i + 1 < Nu; i++)
					{
						const int32 a = Base + j * Nu + i, b = a + 1, c = a + Nu + 1, d = a + Nu;
						const FVector Geo = FVector::CrossProduct(M.Pos[c] - M.Pos[a], M.Pos[d] - M.Pos[b]);   // along the normal of a->b->c->d turning left
						if (Geo.SizeSquared() < 1e-12) continue;
						const FVector Ref = M.Nrm[a] + M.Nrm[b] + M.Nrm[c] + M.Nrm[d];
						if (FVector::DotProduct(Geo, Ref) > 0) { Tri(a, c, b); Tri(a, d, c); }
						else { Tri(a, b, c); Tri(a, c, d); }
					}
				if (bFaceNormals)
				{
					TArray<FVector> Acc; Acc.Init(FVector::ZeroVector, M.Pos.Num() - Base);
					for (int32 t = T0; t + 2 < M.Tri.Num(); t += 3)
					{
						const int32 A = M.Tri[t], B = M.Tri[t + 1], C = M.Tri[t + 2];
						const FVector Nf = -FVector::CrossProduct(M.Pos[B] - M.Pos[A], M.Pos[C] - M.Pos[A]);
						Acc[A - Base] += Nf; Acc[B - Base] += Nf; Acc[C - Base] += Nf;
					}
					for (int32 v = 0; v < Acc.Num(); v++) if (!Acc[v].IsNearlyZero()) M.Nrm[Base + v] = Acc[v].GetSafeNormal();
				}
			}
		};

		/** -H..H with the knots of a rounded edge of radius R (flat part in Step pieces). */
		TArray<double> EdgeKnots(double H, double R, double Step)
		{
			TArray<double> K;
			const double In = FMath::Max(0.0, H - R);
			K.Add(-H);
			if (R > .05) { K.Add(-H + R * .3); K.Add(-In); }
			const int32 N = FMath::Max(1, FMath::CeilToInt(2 * In / Step));
			for (int32 k = 1; k < N; k++) K.Add(-In + 2 * In * k / N);
			if (R > .05) { K.Add(In); K.Add(H - R * .3); }
			K.Add(H);
			K.Sort();
			TArray<double> U; for (double X : K) if (U.IsEmpty() || X - U.Last() > 1e-3) U.Add(X);
			return U;
		}

		/** A box with rounded edges: centre C, axes AX AY AZ (unit, orthogonal), half sizes H. */
		void RoundedBox(FBuilder& B, const FVector& C, const FVector& AX, const FVector& AY, const FVector& AZ, FVector H, double R, double Step)
		{
			H = H.ComponentMax(FVector(.25));
			R = FMath::Clamp(R, 0.0, .45 * H.GetMin());
			const FVector Ax[3] = { AX, AY, AZ };
			for (int32 a = 0; a < 3; a++)
				for (int32 s = -1; s <= 1; s += 2)
				{
					const int32 u = (a + 1) % 3, v = (a + 2) % 3;
					B.Patch(EdgeKnots(H[u], R, Step), EdgeKnots(H[v], R, Step), [&](double X, double Y, FVector& P, FVector& N)
					{
						FVector L; L[a] = s * H[a]; L[u] = X; L[v] = Y;
						const FVector Q(FMath::Clamp(L.X, -(H.X - R), H.X - R), FMath::Clamp(L.Y, -(H.Y - R), H.Y - R), FMath::Clamp(L.Z, -(H.Z - R), H.Z - R));
						const FVector D = L - Q; const double Len = D.Size();
						FVector Nl = FVector::ZeroVector; Nl[a] = s;
						if (R > .05 && Len > 1e-6) Nl = D / Len;
						const FVector Lr = R > .05 ? Q + Nl * R : L;
						P = C + Ax[0] * Lr.X + Ax[1] * Lr.Y + Ax[2] * Lr.Z;
						N = Ax[0] * Nl.X + Ax[1] * Nl.Y + Ax[2] * Nl.Z;
					});
				}
		}

		/** Turned shape: the profile (r, z) runs with the solid on its left (bottom centre -> out -> up -> top centre). */
		void Lathe(FBuilder& B, const FVector& Base, const FVector& AX, const FVector& AY, const FVector& AZ, const TArray<FVector2D>& Prof, double Step)
		{
			double MaxR = 1; for (const FVector2D& Q : Prof) MaxR = FMath::Max(MaxR, Q.X);
			const int32 Seg = FMath::Clamp(FMath::CeilToInt(2 * UE_DOUBLE_PI * MaxR / Step), 16, 128);
			TArray<double> Th; for (int32 k = 0; k <= Seg; k++) Th.Add(2 * UE_DOUBLE_PI * k / Seg);
			for (int32 i = 0; i + 1 < Prof.Num(); i++)
			{
				const FVector2D A = Prof[i], D = Prof[i + 1] - Prof[i];
				const double L = D.Size(); if (L < 1e-4) continue;
				const FVector2D Nn(D.Y / L, -D.X / L);
				const int32 Ns = FMath::Max(1, FMath::CeilToInt(L / Step));
				TArray<double> T; for (int32 k = 0; k <= Ns; k++) T.Add((double)k / Ns);
				B.Patch(Th, T, [&](double th, double t, FVector& P, FVector& N)
				{
					const FVector2D Q = A + D * t; const double c = FMath::Cos(th), s = FMath::Sin(th);
					P = Base + AX * (Q.X * c) + AY * (Q.X * s) + AZ * Q.Y;
					N = AX * (Nn.X * c) + AY * (Nn.X * s) + AZ * Nn.Y;
				});
			}
		}

		/** A panel: back plane O + U u + V v, outward N; rows Vk (cm along V) with their spans L..R (cm along U). */
		struct FPanel
		{
			FVector O = FVector::ZeroVector, U = FVector::YAxisVector, V = FVector::ZAxisVector, N = FVector::XAxisVector;
			TArray<double> Vk, L, R;
			void Span(double v, double& l, double& r) const
			{
				if (v <= Vk[0]) { l = L[0]; r = R[0]; return; }
				if (v >= Vk.Last()) { l = L.Last(); r = R.Last(); return; }
				int32 k = 0; while (k + 2 < Vk.Num() && Vk[k + 1] < v) k++;
				const double t = (v - Vk[k]) / FMath::Max(1e-6, Vk[k + 1] - Vk[k]);
				l = FMath::Lerp(L[k], L[k + 1], t); r = FMath::Lerp(R[k], R[k + 1], t);
			}
			double MinL() const { double m = 1e12; for (double x : L) m = FMath::Min(m, x); return m; }
			double MaxR() const { double m = -1e12; for (double x : R) m = FMath::Max(m, x); return m; }
		};

		/** The panel as a closed slab Thick deep; FrameW > 0 raises a frame FrameH high along its outline (the picture sits recessed). */
		int32 ReliefPanel(FBuilder& B, const FPanel& S, double Thick, double FrameW, double FrameH, double Step, int32* FrontCount = nullptr)
		{
			const double V0 = S.Vk[0], V1 = S.Vk.Last();
			const bool bFrame = FrameW > .2 && FrameH > .05;
			TArray<double> Vs = { V0, V1 };
			auto AddV = [&](double v) { if (v > V0 + .05 && v < V1 - .05) Vs.Add(v); };
			if (bFrame) for (double d : { FrameW * .5, FrameW, FrameW + .3 }) { AddV(V0 + d); AddV(V1 - d); }
			const int32 NvI = FMath::Max(1, FMath::CeilToInt((V1 - V0) / Step));
			for (int32 k = 1; k < NvI; k++) AddV(V0 + (V1 - V0) * k / NvI);
			Vs.Sort();
			{ TArray<double> U; for (double X : Vs) if (U.IsEmpty() || X - U.Last() > .05) U.Add(X); Vs = MoveTemp(U); }

			double Wmax = 1; for (int32 k = 0; k < S.Vk.Num(); k++) Wmax = FMath::Max(Wmax, S.R[k] - S.L[k]);
			const int32 NcI = FMath::Max(1, FMath::CeilToInt(Wmax / Step));
			const int32 NCols = bFrame ? NcI + 7 : NcI + 1;
			TArray<double> Cols; for (int32 i = 0; i < NCols; i++) Cols.Add(i);
			auto FrameOf = [&](double l, double r) { return bFrame ? FMath::Min(FrameW, FMath::Max(0.0, (r - l) * .5 - .6)) : 0.0; };
			auto ColU = [&](int32 i, double l, double r) -> double
			{
				const double w = r - l;
				if (!bFrame) return l + w * i / NcI;
				const double f = FrameOf(l, r);
				const double K[4] = { 0, f * .5, f, f + .3 };
				if (i < 4) return l + K[i];
				if (i >= NcI + 3) return r - K[NcI + 6 - i];
				const double a = l + f + .3, b = r - f - .3;
				return a + (b - a) * (i - 3) / NcI;
			};
			auto Depth = [&](double u, double v, double l, double r) -> double
			{
				const double f = FrameOf(l, r);
				if (f <= .2) return Thick;
				const double d = FMath::Min(FMath::Min(u - l, r - u), FMath::Min(v - V0, V1 - v));
				if (d >= f + .25) return Thick;
				if (d >= f * .5) return Thick + FrameH;
				return Thick + FrameH * (.55 + .45 * FMath::Max(0.0, d) / (f * .5));
			};
			auto At = [&](double u, double v, double n) { return S.O + S.U * u + S.V * v + S.N * n; };

			// front (relief) and back
			const int32 FrontStart = B.M.Pos.Num();
			if (FrontCount) *FrontCount = Cols.Num() * Vs.Num();
			B.Patch(Cols, Vs, [&](double ci, double v, FVector& P, FVector& N)
			{
				double l, r; S.Span(v, l, r); const double u = ColU((int32)ci, l, r);
				P = At(u, v, Depth(u, v, l, r)); N = S.N;
			}, true);
			B.Patch(Cols, Vs, [&](double ci, double v, FVector& P, FVector& N)
			{
				double l, r; S.Span(v, l, r);
				P = At(ColU((int32)ci, l, r), v, 0); N = -S.N;
			});
			// the edge all round
			const TArray<double> T01 = { 0, 1 };
			for (int32 Side = 0; Side < 2; Side++)
				B.Patch(T01, Vs, [&](double t, double v, FVector& P, FVector& N)
				{
					double l, r; S.Span(v, l, r);
					double l2, r2; S.Span(v + .5, l2, r2);
					const double u = Side == 0 ? l : r, du = Side == 0 ? l2 - l : r2 - r;
					P = At(u, v, t * Depth(u, v, l, r));
					N = Side == 0 ? -S.U + S.V * (du / .5) : S.U - S.V * (du / .5);
				}, true);
			for (int32 Side = 0; Side < 2; Side++)
				B.Patch(Cols, T01, [&](double ci, double t, FVector& P, FVector& N)
				{
					const double v = Side == 0 ? V0 : V1;
					double l, r; S.Span(v, l, r); const double u = ColU((int32)ci, l, r);
					P = At(u, v, t * Depth(u, v, l, r)); N = Side == 0 ? -S.V : S.V;
				}, true);
			return FrontStart;
		}

		// ------------------------------------------------------------------------------------------ fitting helpers
		/** Eigen decomposition of a symmetric 3x3 (Jacobi); values ascending with their vectors. */
		void Eigen3(double A[3][3], double W[3], FVector Vec[3])
		{
			double V[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
			for (int32 Sweep = 0; Sweep < 60; Sweep++)
			{
				if (A[0][1] * A[0][1] + A[0][2] * A[0][2] + A[1][2] * A[1][2] < 1e-20) break;
				for (int32 p = 0; p < 2; p++)
					for (int32 q = p + 1; q < 3; q++)
					{
						if (FMath::Abs(A[p][q]) < 1e-30) continue;
						const double Th = (A[q][q] - A[p][p]) / (2 * A[p][q]);
						const double t = (Th >= 0 ? 1.0 : -1.0) / (FMath::Abs(Th) + FMath::Sqrt(Th * Th + 1));
						const double c = 1 / FMath::Sqrt(t * t + 1), s = t * c;
						for (int32 k = 0; k < 3; k++) { const double x = A[k][p], y = A[k][q]; A[k][p] = c * x - s * y; A[k][q] = s * x + c * y; }
						for (int32 k = 0; k < 3; k++) { const double x = A[p][k], y = A[q][k]; A[p][k] = c * x - s * y; A[q][k] = s * x + c * y; }
						for (int32 k = 0; k < 3; k++) { const double x = V[k][p], y = V[k][q]; V[k][p] = c * x - s * y; V[k][q] = s * x + c * y; }
					}
			}
			int32 Ord[3] = { 0, 1, 2 };
			for (int32 i = 0; i < 3; i++) for (int32 j = i + 1; j < 3; j++) if (A[Ord[j]][Ord[j]] < A[Ord[i]][Ord[i]]) Swap(Ord[i], Ord[j]);
			for (int32 i = 0; i < 3; i++) { W[i] = A[Ord[i]][Ord[i]]; Vec[i] = FVector(V[0][Ord[i]], V[1][Ord[i]], V[2][Ord[i]]); }
		}

		double ShapeStep(double Area) { return FMath::Clamp(FMath::Sqrt(FMath::Max(1.0, Area) / 26000.0), 1.8, 5.0); }

		/** Robust low/high of the points along an axis, widened to the cells (the volume the editor gave the object). */
		void Extent(const FExhFitIn& In, const FVector& C, const FVector& Ax, double& Lo, double& Hi, bool bWithCells = true)
		{
			TArray<double> P; P.Reserve(In.Points.Num());
			for (const FVector& X : In.Points) P.Add(FVector::DotProduct(X - C, Ax));
			Lo = P.Num() ? Pct(P, .01) : 1e12; Hi = P.Num() ? Pct(P, .99) : -1e12;
			if (bWithCells && In.Cells.Num())
			{
				TArray<double> Q; Q.Reserve(In.Cells.Num());
				for (const FVector& X : In.Cells) Q.Add(FVector::DotProduct(X - C, Ax));
				Lo = FMath::Min(Lo, Pct(Q, .005) - In.CellSize * .5); Hi = FMath::Max(Hi, Pct(Q, .995) + In.CellSize * .5);
			}
		}

		void Colour(FExhMesh& M, const FColorGrid* Colors, double Reach)
		{
			M.Col.SetNumUninitialized(M.Pos.Num());
			M.Box = FBox(ForceInit);
			for (int32 v = 0; v < M.Pos.Num(); v++)
			{
				FColor C(128, 128, 128, 255);
				if (Colors && !Colors->Sample(M.Pos[v], Colors->Cell * 1.2, C) && !Colors->Sample(M.Pos[v], Reach, C)) Colors->Sample(M.Pos[v], Reach * 2.5, C);
				M.Col[v] = C;
				M.Box += M.Pos[v];
			}
		}

		// ------------------------------------------------------------------------------------------ box family
		bool FitBox(const FString& Style, const FExhFitIn& In, FExhMesh& Out, FString& Info)
		{
			const TArray<FVector>& Pts = In.Points;
			if (Pts.Num() < 30 && In.Cells.Num() < 8) return false;
			const TArray<FVector>& Src = Pts.Num() >= 30 ? Pts : In.Cells;
			// the turn of the box: the one with the smallest footprint (robust extents)
			const int32 Stride = FMath::Max(1, Src.Num() / 5000);
			TArray<FVector2D> S2; for (int32 i = 0; i < Src.Num(); i += Stride) S2.Add(FVector2D(Src[i].X, Src[i].Y));
			double BestA = 1e18, BestT = 0;
			TArray<double> Xs, Ys; Xs.SetNumUninitialized(S2.Num()); Ys.SetNumUninitialized(S2.Num());
			for (int32 Deg = 0; Deg < 90; Deg++)
			{
				const double T = FMath::DegreesToRadians((double)Deg), c = FMath::Cos(T), s = FMath::Sin(T);
				for (int32 i = 0; i < S2.Num(); i++) { Xs[i] = S2[i].X * c + S2[i].Y * s; Ys[i] = -S2[i].X * s + S2[i].Y * c; }
				const double A = (Pct(Xs, .98) - Pct(Xs, .02)) * (Pct(Ys, .98) - Pct(Ys, .02));
				if (A < BestA - 1e-6) { BestA = A; BestT = T; }
			}
			FVector AX(FMath::Cos(BestT), FMath::Sin(BestT), 0), AY(-FMath::Sin(BestT), FMath::Cos(BestT), 0);
			const FVector AZ = FVector::UpVector;
			FVector O = FVector::ZeroVector;
			double X0, X1, Y0, Y1; Extent(In, O, AX, X0, X1); Extent(In, O, AY, Y0, Y1);
			// height: standing on the floor when its lowest points are near it; the top depends on what it is
			TArray<double> Z; for (const FVector& P : Pts) Z.Add(P.Z);
			double CellTop = -1e12, CellBot = 1e12;
			if (In.Cells.Num()) { TArray<double> Q; for (const FVector& C : In.Cells) Q.Add(C.Z); CellTop = Pct(Q, .995) + In.CellSize * .5; CellBot = Pct(Q, .005) - In.CellSize * .5; }
			const double PLow = Z.Num() ? Pct(Z, .02) : CellBot;
			// furniture stands on the floor even when its underside was not scanned (dark, in shadow); small things sit where they are
			const bool bFurniture = Style != TEXT("book") && Style != TEXT("box");
			const double Bot = PLow - In.FloorZ < (bFurniture ? 45 : 16) ? In.FloorZ : PLow;
			double Top = Z.Num() ? FMath::Max(Pct(Z, .98), CellTop) : CellTop;
			if (Style == TEXT("bed")) Top = Z.Num() ? Pct(Z, .70) : Top;
			else if (Style == TEXT("dresser")) Top = Z.Num() ? Pct(Z, .80) : Top;
			else if (Style == TEXT("table")) Top = Z.Num() ? Pct(Z, .95) : Top;
			Top = FMath::Max(Top, Bot + 2.0);
			// long side along AX
			if (Y1 - Y0 > X1 - X0)
			{
				const FVector T = AX; AX = AY; AY = -T;   // still turning left: AX x AY = up
				Extent(In, O, AX, X0, X1); Extent(In, O, AY, Y0, Y1);
			}
			const FVector Ctr = AX * (X0 + X1) * .5 + AY * (Y0 + Y1) * .5 + AZ * (Bot + Top) * .5;
			const FVector H((X1 - X0) * .5, (Y1 - Y0) * .5, (Top - Bot) * .5);
			const double Area = 8 * (H.X * H.Y + H.Y * H.Z + H.Z * H.X);
			const double Step = ShapeStep(Area);
			FBuilder B(Out);

			// the front: the side facing the room with the most points on it
			FVector F = AX, Sd = AY; double Hf = H.X, Hs = H.Y;
			{
				double Best = -1;
				const FVector Dirs[4] = { AX, -AX, AY, -AY }; const double Hd[4] = { H.X, H.X, H.Y, H.Y };
				for (int32 k = 0; k < 4; k++)
				{
					const FVector Face = Ctr + Dirs[k] * Hd[k];
					int32 Cnt = 0; for (int32 i = 0; i < Pts.Num(); i += FMath::Max(1, Pts.Num() / 20000)) if (FMath::Abs(FVector::DotProduct(Pts[i] - Face, Dirs[k])) < 4) Cnt++;
					FVector ToRoom = In.RoomCentre - Ctr; ToRoom.Z = 0;
					const double Score = (Cnt + 1) * (FVector::DotProduct(ToRoom.GetSafeNormal(), Dirs[k]) > 0 ? 1.0 : .3);
					if (Score > Best) { Best = Score; F = Dirs[k]; Hf = Hd[k]; Hs = Hd[k < 2 ? 2 : 0]; Sd = FVector::CrossProduct(AZ, F); }
				}
			}
			const FVector FrontC = Ctr + F * Hf;
			auto Part = [&](const FVector& At, const FVector& Half, double R) { RoundedBox(B, At, Sd, F, AZ, Half, R, FMath::Min(Step, 2.0)); };

			const double MinD = FMath::Min3(H.X, H.Y, H.Z) * 2;
			FString Extra;
			if (Style == TEXT("bed"))
			{
				// mattress on its base; a headboard where one end stands clearly higher, pillows against it
				const double Mat = Top;
				double EndTop[2] = { -1e12, -1e12 };
				for (int32 e = 0; e < 2; e++)
				{
					TArray<double> Ze;
					for (const FVector& P : Pts) { const double x = FVector::DotProduct(P - Ctr, AX) * (e ? 1 : -1); if (x > H.X * .64) Ze.Add(P.Z); }
					if (Ze.Num() > 20) EndTop[e] = Pct(Ze, .95);
				}
				const int32 He = EndTop[1] > EndTop[0] ? 1 : 0;
				const bool bHead = EndTop[He] - Mat > 15;
				RoundedBox(B, Ctr, AX, AY, AZ, H, FMath::Min(7.0, H.Z * .35), Step);
				if (bHead)
				{
					const double HTop = FMath::Min(EndTop[He], Mat + 80);
					const FVector HC = Ctr + AX * ((He ? 1 : -1) * (H.X - 3.5)) + AZ * ((HTop + Bot) * .5 - Ctr.Z);
					RoundedBox(B, HC, AX, AY, AZ, FVector(3.5, H.Y, (HTop - Bot) * .5), 2.5, Step);
					const int32 NP = H.Y * 2 > 120 ? 2 : 1;
					const double PW = FMath::Min(32.0, H.Y / NP - 5);
					for (int32 k = 0; k < NP; k++)
					{
						const double y = NP == 1 ? 0 : (k ? 1 : -1) * H.Y * .5;
						const FVector PC = Ctr + AX * ((He ? 1 : -1) * (H.X - 7 - 23)) + AY * y + AZ * (Mat + 5 - Ctr.Z);
						RoundedBox(B, PC, AX, AY, AZ, FVector(22, PW, 6), 5.5, FMath::Min(Step, 2.0));
					}
					Extra = FString::Printf(TEXT(" · 머리판 %.0f cm · 베개 %d"), HTop - In.FloorZ, NP);
				}
			}
			else if (Style == TEXT("table") && H.Z * 2 > 25)
			{
				const double Tk = FMath::Clamp(H.Z * 2 * .06, 2.5, 5.0);
				RoundedBox(B, Ctr + AZ * (H.Z - Tk * .5), AX, AY, AZ, FVector(H.X, H.Y, Tk * .5), 1.0, Step);
				const double LegH = (H.Z * 2 - Tk) * .5;
				for (int32 sx = -1; sx <= 1; sx += 2) for (int32 sy = -1; sy <= 1; sy += 2)
					RoundedBox(B, Ctr + AX * (sx * (H.X - 6)) + AY * (sy * (H.Y - 6)) + AZ * (-H.Z + LegH), AX, AY, AZ, FVector(2.5, 2.5, LegH), .8, FMath::Min(Step, 2.0));
				Extra = TEXT(" · 상판과 다리 4");
			}
			else if ((Style == TEXT("chair") || Style == TEXT("couch")) && H.Z * 2 > 30)
			{
				// the back is on the side whose outer band stands highest
				FVector Back = AX; double HB = H.X, HO = H.Y; FVector Other = AY; double BestZ = -1e12;
				const FVector Dirs[4] = { AX, -AX, AY, -AY }; const double Hd[4] = { H.X, H.X, H.Y, H.Y };
				for (int32 k = 0; k < 4; k++)
				{
					TArray<double> Zb; for (const FVector& P : Pts) if (FVector::DotProduct(P - Ctr, Dirs[k]) > Hd[k] * .5) Zb.Add(P.Z);
					const double Zk = Zb.Num() > 10 ? Pct(Zb, .95) : -1e12;
					if (Zk > BestZ) { BestZ = Zk; Back = Dirs[k]; HB = Hd[k]; HO = Hd[k < 2 ? 2 : 0]; Other = FVector::CrossProduct(AZ, Back); }
				}
				const double Seat = FMath::Min(Bot + FMath::Max(35.0, H.Z * 2 * .45), Top - 10);
				if (Style == TEXT("chair"))
				{
					const double Tk = 5;
					RoundedBox(B, Ctr + AZ * (Seat - Tk * .5 - Ctr.Z), Back, Other, AZ, FVector(HB, HO, Tk * .5), 1.2, Step);
					RoundedBox(B, Ctr + Back * (HB - 2.5) + AZ * ((Seat + Top) * .5 - Ctr.Z), Back, Other, AZ, FVector(2.5, HO, (Top - Seat) * .5), 1.2, Step);
					const double LegH = (Seat - Tk - Bot) * .5;
					for (int32 sx = -1; sx <= 1; sx += 2) for (int32 sy = -1; sy <= 1; sy += 2)
						RoundedBox(B, Ctr + Back * (sx * (HB - 3)) + Other * (sy * (HO - 3)) + AZ * (Bot + LegH - Ctr.Z), Back, Other, AZ, FVector(2, 2, LegH), .6, FMath::Min(Step, 2.0));
					Extra = TEXT(" · 앉는 판·등받이·다리 4");
				}
				else
				{
					const double BackT = FMath::Clamp(HB * 2 * .22, 15.0, 30.0), ArmT = 14;
					RoundedBox(B, Ctr + Back * (-BackT * .5) + AZ * ((Bot + Seat) * .5 - Ctr.Z), Back, Other, AZ, FVector(HB - BackT * .5, HO, (Seat - Bot) * .5), 6, Step);
					RoundedBox(B, Ctr + Back * (HB - BackT * .5), Back, Other, AZ, FVector(BackT * .5, HO, H.Z), 6, Step);
					const double ArmTop = Bot + (Top - Bot) * .68;
					for (int32 s = -1; s <= 1; s += 2)
						RoundedBox(B, Ctr + Other * (s * (HO - ArmT * .5)) + AZ * ((Bot + ArmTop) * .5 - Ctr.Z), Back, Other, AZ, FVector(HB, ArmT * .5, (ArmTop - Bot) * .5), 5, Step);
					Extra = TEXT(" · 앉는 곳·등받이·팔걸이");
				}
			}
			else
			{
				const double R = Style == TEXT("book") ? FMath::Min(.8, MinD * .2) : FMath::Clamp(MinD * .03, .6, 3.0);
				RoundedBox(B, Ctr, AX, AY, AZ, H, R, Step);
				const double W = Hs * 2, Hh = H.Z * 2;
				if (Style == TEXT("wardrobe") && W > 30 && Hh > 60)
				{
					// doors about half a metre wide: a seam between them and a pair of handles at every seam
					const int32 Doors = FMath::Clamp(FMath::RoundToInt(W / 50), 1, 8);
					const double Hz = FMath::Min(In.FloorZ + 100, Bot + Hh * .55) - Ctr.Z;
					for (int32 k = 1; k < Doors; k++)
					{
						const double s = -Hs + W * k / Doors;
						Part(FrontC + Sd * s + AZ * 0, FVector(.35, .3, H.Z - 3), .1);
						B.M.Lines.Add({ FrontC + Sd * s - AZ * (H.Z - 3), FrontC + Sd * s + AZ * (H.Z - 3), F });
						for (int32 Lr = -1; Lr <= 1; Lr += 2) Part(FrontC + Sd * (s + Lr * 3.5) + F * 1.3 + AZ * Hz, FVector(.8, 1.3, 7), .6);
					}
					if (Doors == 1) Part(FrontC + Sd * (Hs - 6) + F * 1.3 + AZ * Hz, FVector(.8, 1.3, 7), .6);
					Extra = FString::Printf(TEXT(" · 문 %d · 손잡이 %d"), Doors, Doors == 1 ? 1 : (Doors - 1) * 2);
				}
				else if (Style == TEXT("dresser") && W > 20 && Hh > 25)
				{
					const int32 Rows = FMath::Clamp(FMath::RoundToInt(Hh / 22), 1, 4);
					const int32 PerRow = W > 90 ? 2 : 1;
					for (int32 k = 0; k < Rows; k++)
					{
						const double z0 = -H.Z + Hh * k / Rows, z1 = -H.Z + Hh * (k + 1) / Rows;
						if (k > 0) Part(FrontC + AZ * z0, FVector(Hs - 2, .3, .35), .1);
						if (k > 0) B.M.Lines.Add({ FrontC + AZ * z0 - Sd * (Hs - 2), FrontC + AZ * z0 + Sd * (Hs - 2), F });
						if (k == 0 && PerRow == 2) B.M.Lines.Add({ FrontC - AZ * (H.Z - 2), FrontC + AZ * (H.Z - 2), F });   // between the left and the right drawers
						for (int32 j = 0; j < PerRow; j++)
						{
							const double s = PerRow == 1 ? 0 : (j ? 1 : -1) * Hs * .5;
							Part(FrontC + Sd * s + F * 1.1 + AZ * ((z0 + z1) * .5), FVector(FMath::Min(6.0, Hs * .3), 1.1, .8), .5);
						}
					}
					Extra = FString::Printf(TEXT(" · 서랍 %d"), Rows * PerRow);
				}
				else if (Style == TEXT("fridge") && Hh > 60)
				{
					Part(FrontC + AZ * (Hh * .15), FVector(Hs - 1.5, .3, .35), .1);
					B.M.Lines.Add({ FrontC + AZ * (Hh * .15) - Sd * (Hs - 1.5), FrontC + AZ * (Hh * .15) + Sd * (Hs - 1.5), F });
					Part(FrontC + Sd * (Hs - 6) + F * 1.6 + AZ * (Hh * .3), FVector(.9, 1.6, FMath::Min(22.0, Hh * .12)), .7);
					Part(FrontC + Sd * (Hs - 6) + F * 1.6 + AZ * (-Hh * .15), FVector(.9, 1.6, FMath::Min(22.0, Hh * .12)), .7);
					Extra = TEXT(" · 문 2 · 손잡이 2");
				}
			}
			Info = FString::Printf(TEXT("%.0f × %.0f × %.0f cm%s"), H.X * 2, H.Y * 2, H.Z * 2, *Extra);
			return Out.Pos.Num() > 0;
		}

		// ------------------------------------------------------------------------------------------ panel family
		bool FitPanel(const FString& Style, const FExhFitIn& In, FExhMesh& Out, FString& Info, TArray<int32>* Plain)
		{
			const TArray<FVector>& All = In.Points;
			if (All.Num() < 30) return false;
			FVector C = FVector::ZeroVector; for (const FVector& P : All) C += P; C /= All.Num();
			double A[3][3] = {};
			for (const FVector& P : All) { const FVector D = P - C; for (int32 i = 0; i < 3; i++) for (int32 j = 0; j < 3; j++) A[i][j] += D[i] * D[j]; }
			for (int32 i = 0; i < 3; i++) for (int32 j = 0; j < 3; j++) A[i][j] /= All.Num();
			double W[3]; FVector E[3]; Eigen3(A, W, E);
			FVector N = E[0].GetSafeNormal();
			// standing panels stand straight unless they clearly lean (a photo leaning on the wall keeps its tilt)
			if (FMath::Abs(N.Z) < FMath::Sin(FMath::DegreesToRadians(9.0))) { N.Z = 0; N.Normalize(); }
			FVector ToRoom = In.RoomCentre - C;
			if (FMath::Abs(N.Z) > .9) { if (N.Z < 0) N = -N; }
			else { ToRoom.Z = 0; if (FVector::DotProduct(FVector(N.X, N.Y, 0), ToRoom) < 0) N = -N; }
			FVector U = FMath::Abs(N.Z) > .9 ? E[2] - N * FVector::DotProduct(E[2], N) : FVector::CrossProduct(FVector::UpVector, N);
			U.Normalize();
			const FVector V = FVector::CrossProduct(N, U).GetSafeNormal();

			// the front: the foremost plane with a good share of the points (a frame standing in front of the wall, not the wall)
			TArray<double> Off; Off.Reserve(All.Num());
			double OMin = 1e12, OMax = -1e12;
			for (const FVector& P : All) { const double o = FVector::DotProduct(P - C, N); Off.Add(o); OMin = FMath::Min(OMin, o); OMax = FMath::Max(OMax, o); }
			const int32 NB = FMath::Clamp(FMath::CeilToInt(OMax - OMin) + 1, 1, 400);
			TArray<int32> Hist; Hist.SetNumZeroed(NB);
			for (double o : Off) Hist[FMath::Clamp((int32)(o - OMin), 0, NB - 1)]++;
			TArray<int32> Sm; Sm.SetNumZeroed(NB);
			for (int32 b = 0; b < NB; b++) for (int32 d = -1; d <= 1; d++) if (b + d >= 0 && b + d < NB) Sm[b] += Hist[b + d];
			int32 MaxB = 0; for (int32 b = 0; b < NB; b++) if (Sm[b] > Sm[MaxB]) MaxB = b;
			int32 FrontB = MaxB;
			for (int32 b = NB - 2; b > MaxB + 1 && FrontB == MaxB; b--)
			{
				if (Sm[b] < Sm[MaxB] * .3 || Sm[b] < 12 || Sm[b] < Sm[b - 1] || Sm[b] < Sm[b + 1]) continue;   // a hump of its own…
				int32 Valley = Sm[b]; for (int32 k = MaxB + 1; k < b; k++) Valley = FMath::Min(Valley, Sm[k]);
				if (Valley < Sm[b] * .5) FrontB = b;                                                                // …with a gap behind it
			}
			TArray<double> Near; for (double o : Off) if (FMath::Abs(o - (OMin + FrontB + .5)) <= 2.5) Near.Add(o);
			const double Front = Near.Num() ? Pct(Near, .5) : OMin + FrontB + .5;

			// the outline, row by row, from the points on (or just behind) that plane
			TArray<FVector2D> UV;
			for (int32 i = 0; i < All.Num(); i++)
				if (Off[i] > Front - 5 && Off[i] < Front + 4) UV.Add(FVector2D(FVector::DotProduct(All[i] - C, U), FVector::DotProduct(All[i] - C, V)));
			if (UV.Num() < 30) for (int32 i = 0; i < All.Num(); i++) UV.Add(FVector2D(FVector::DotProduct(All[i] - C, U), FVector::DotProduct(All[i] - C, V)));
			TArray<double> Vv; for (const FVector2D& Q : UV) Vv.Add(Q.Y);
			const double VLo = Pct(Vv, .01), VHi = Pct(Vv, .99);
			if (VHi - VLo < 2) return false;
			const double RowH = FMath::Max(2.0, (VHi - VLo) / 90);
			const int32 NR = FMath::Max(2, FMath::CeilToInt((VHi - VLo) / RowH));
			TArray<TArray<double>> RowU; RowU.SetNum(NR);
			for (const FVector2D& Q : UV) { const int32 r = FMath::FloorToInt((Q.Y - VLo) / RowH); if (r >= 0 && r < NR) RowU[r].Add(Q.X); }
			TArray<double> L, R; TArray<bool> Has; L.SetNumZeroed(NR); R.SetNumZeroed(NR); Has.SetNumZeroed(NR);
			for (int32 r = 0; r < NR; r++) if (RowU[r].Num() >= 3) { L[r] = Pct(RowU[r], .03); R[r] = Pct(RowU[r], .97); Has[r] = true; }
			int32 Known = 0; for (bool b : Has) Known += b;
			if (Known < 2) return false;
			for (int32 r = 0; r < NR; r++)   // rows without points: between their neighbours
				if (!Has[r])
				{
					int32 a = r - 1; while (a >= 0 && !Has[a]) a--;
					int32 b = r + 1; while (b < NR && !Has[b]) b++;
					if (a < 0) { L[r] = L[b]; R[r] = R[b]; }
					else if (b >= NR) { L[r] = L[a]; R[r] = R[a]; }
					else { const double t = double(r - a) / (b - a); L[r] = FMath::Lerp(L[a], L[b], t); R[r] = FMath::Lerp(R[a], R[b], t); }
				}
			auto Median5 = [NR](const TArray<double>& X)
			{
				TArray<double> Y = X;
				for (int32 r = 0; r < NR; r++) { TArray<double> W5; for (int32 d = -2; d <= 2; d++) W5.Add(X[FMath::Clamp(r + d, 0, NR - 1)]); W5.Sort(); Y[r] = W5[2]; }
				return Y;
			};
			L = Median5(L); R = Median5(R);
			if (Style == TEXT("mirror")) { L = Median5(L); R = Median5(R); }   // a traced outline: once more, smoother
			// photos, doors, calendars and screens are rectangles (holes in the scan must not bite into them); other outlines
			// (an arched mirror) keep their curve, and the rows close to a straight side snap onto it
			const bool bRect = Style != TEXT("mirror");
			if (bRect)
			{
				TArray<double> Us; for (const FVector2D& Q : UV) Us.Add(Q.X);
				const double U0 = Pct(Us, .02), U1 = Pct(Us, .98);
				for (int32 r = 0; r < NR; r++) { L[r] = U0; R[r] = U1; }
			}
			else
			{
				auto Straighten = [NR](TArray<double>& X)
				{
					TArray<double> S = X; S.Sort(); const double M = S[NR / 2];
					for (double& x : X) if (FMath::Abs(x - M) < 3.0) x = M;
				};
				Straighten(L); Straighten(R);
			}
			FPanel P;
			for (int32 r = 0; r < NR; r++)
			{
				if (R[r] - L[r] < 2) { const double m = (L[r] + R[r]) * .5; L[r] = m - 1; R[r] = m + 1; }
				P.Vk.Add(VLo + (r + .5) * RowH); P.L.Add(L[r]); P.R.Add(R[r]);
			}
			P.Vk[0] = VLo; P.Vk.Last() = VHi;
			P.U = U; P.V = V; P.N = N;
			const double Wd = P.MaxR() - P.MinL(), Ht = VHi - VLo;
			const double Step = ShapeStep(2 * Wd * Ht);

			double Thick = 1.2, FrameW = 0, FrameH = 0;
			if (Style == TEXT("frame")) { Thick = 1.2; FrameW = FMath::Clamp(FMath::Min(Wd, Ht) * .07, 1.5, 4.5); FrameH = 1.2; }
			else if (Style == TEXT("mirror")) { Thick = 1.5; FrameW = FMath::Clamp(FMath::Min(Wd, Ht) * .06, 2.5, 6.0); FrameH = 1.8; }
			else if (Style == TEXT("window")) { Thick = 2.0; FrameW = FMath::Clamp(FMath::Min(Wd, Ht) * .06, 3.0, 7.0); FrameH = 2.5; }
			else if (Style == TEXT("screen")) { Thick = 3.0; FrameW = 1.6; FrameH = .5; }
			else if (Style == TEXT("door")) { Thick = 4.0; }
			else if (Style == TEXT("calendar")) { Thick = .6; }
			P.O = C + N * (Front - Thick);
			FBuilder B(Out);
			int32 FrontCount = 0;
			const int32 FrontStart = ReliefPanel(B, P, Thick, FrameW, FrameH, Step, &FrontCount);
			if (Style == TEXT("mirror") && Plain)   // the glass shows no scan points (it reflects): neutral silver, not the room behind it
				for (int32 v = FrontStart; v < FrontStart + FrontCount && v < Out.Pos.Num(); v++)
					if (FMath::Abs(FVector::DotProduct(Out.Pos[v] - P.O, N) - Thick) < .05) Plain->Add(v);
			FString Extra;
			const double Lm = P.MinL(), Rm = P.MaxR();
			if (Style == TEXT("door"))
			{
				// a knob at hand height on one side, and the frame round the doorway
				const double Vz = FMath::Abs(V.Z) > .3 ? FMath::Clamp((In.FloorZ + 95 - C.Z) / V.Z, VLo + 10, VHi - 10) : (VLo + VHi) * .5;
				double l, r; P.Span(Vz, l, r);
				const FVector Kb = P.O + U * (r - 7) + V * Vz + N * Thick;
				Lathe(B, Kb, U, V, N, { { 0, 0 }, { 3.2, 0 }, { 3.2, .8 }, { 1.1, .9 }, { 1.1, 4.4 }, { 2.3, 4.8 }, { 2.6, 6.0 }, { 2.2, 7.1 }, { 0, 7.5 } }, 1.0);
				const double JD = Thick + 1.5;
				for (int32 s = 0; s < 2; s++)
					RoundedBox(B, P.O + U * (s ? Rm + 3 : Lm - 3) + V * ((VLo + VHi + 6) * .5) + N * (JD * .5), U, V, N, FVector(3, (VHi + 6 - VLo) * .5, JD * .5), .5, Step);
				RoundedBox(B, P.O + U * ((Lm + Rm) * .5) + V * (VHi + 3) + N * (JD * .5), U, V, N, FVector((Rm - Lm) * .5 + 6, 3, JD * .5), .5, Step);
				Extra = TEXT(" · 손잡이·문틀");
			}
			else if (Style == TEXT("calendar"))
			{
				double l, r; P.Span(VHi, l, r);
				RoundedBox(B, P.O + U * ((l + r) * .5) + V * (VHi - 1.2) + N * (Thick + .8), U, V, N, FVector((r - l) * .5, 1.2, .8), .6, FMath::Min(Step, 2.0));
				Extra = TEXT(" · 위 묶음");
			}
			else if (Style == TEXT("window") && Wd > 30)
				RoundedBox(B, P.O + U * ((Lm + Rm) * .5) + V * ((VLo + VHi) * .5) + N * ((Thick + FrameH) * .5), U, V, N, FVector(1.6, Ht * .5 - FrameW * .5, (Thick + FrameH) * .5), .4, Step);
			const double Tilt = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(FMath::Abs(N.Z), 0.0, 1.0)));
			Info = FString::Printf(TEXT("%.0f × %.0f cm, 두께 %.1f%s%s%s"), Wd, Ht, Thick + FrameH, FrameW > 0 ? *FString::Printf(TEXT(", 테두리 %.1f"), FrameW) : TEXT(""),
				Tilt > 2 ? *FString::Printf(TEXT(", 기울기 %.0f°"), Tilt) : TEXT(""), *Extra);
			return Out.Pos.Num() > 0;
		}

		// ------------------------------------------------------------------------------------------ turned family
		bool FitCylinder(const FString& Style, const FExhFitIn& In, FExhMesh& Out, FString& Info)
		{
			const TArray<FVector>& Pts = In.Points;
			if (Pts.Num() < 20) return false;
			// circle through the points seen from above (least squares), checked against the cells the editor drew
			FBox2D CB(ForceInit); for (const FVector& C : In.Cells) CB += FVector2D(C.X, C.Y);
			if (In.Cells.Num()) CB = CB.ExpandBy(In.CellSize * .5);
			TArray<double> Xs, Ys; for (const FVector& P : Pts) { Xs.Add(P.X); Ys.Add(P.Y); }
			const double Ex = Pct(Xs, .98) - Pct(Xs, .02), Ey = Pct(Ys, .98) - Pct(Ys, .02), D = FMath::Max(Ex, Ey);
			FVector2D Cen(0, 0); double Rad = 0; bool bFit = false;
			TArray<int32> Use; for (int32 i = 0; i < Pts.Num(); i++) Use.Add(i);
			const FVector2D Org((Pct(Xs, .98) + Pct(Xs, .02)) * .5, (Pct(Ys, .98) + Pct(Ys, .02)) * .5);   // fit around here (well conditioned)
			for (int32 Iter = 0; Iter < 3; Iter++)
			{
				double M[3][3] = {}, Bv[3] = {};
				for (int32 i : Use)
				{
					const double x = Pts[i].X - Org.X, y = Pts[i].Y - Org.Y, r = -(x * x + y * y);
					const double Row[3] = { x, y, 1 };
					for (int32 a = 0; a < 3; a++) { for (int32 b = 0; b < 3; b++) M[a][b] += Row[a] * Row[b]; Bv[a] += Row[a] * r; }
				}
				// solve M s = Bv (Cramer)
				auto Det = [](double Q[3][3]) { return Q[0][0] * (Q[1][1] * Q[2][2] - Q[1][2] * Q[2][1]) - Q[0][1] * (Q[1][0] * Q[2][2] - Q[1][2] * Q[2][0]) + Q[0][2] * (Q[1][0] * Q[2][1] - Q[1][1] * Q[2][0]); };
				const double Dm = Det(M); if (FMath::Abs(Dm) < 1e-9) break;
				double Sol[3];
				for (int32 k = 0; k < 3; k++) { double Q[3][3]; for (int32 a = 0; a < 3; a++) for (int32 b = 0; b < 3; b++) Q[a][b] = b == k ? Bv[a] : M[a][b]; Sol[k] = Det(Q) / Dm; }
				const FVector2D Cl(-Sol[0] * .5, -Sol[1] * .5);
				const double R2 = Cl.X * Cl.X + Cl.Y * Cl.Y - Sol[2]; if (R2 <= 0) break;
				Cen = Cl + Org; Rad = FMath::Sqrt(R2); bFit = true;
				TArray<double> Res; for (int32 i : Use) Res.Add(FMath::Abs(FVector2D::Distance(FVector2D(Pts[i].X, Pts[i].Y), Cen) - Rad));
				const double Mad = FMath::Max(1.0, Pct(Res, .5) * 2.5);
				TArray<int32> Keep; for (int32 k = 0; k < Use.Num(); k++) if (Res[k] <= Mad) Keep.Add(Use[k]);
				if (Keep.Num() < 12) break;
				Use = MoveTemp(Keep);
			}
			const bool bOk = bFit && Rad > D * .3 && Rad < D * .8 && (!In.Cells.Num() || CB.ExpandBy(Rad * .5).IsInside(Cen));
			if (!bOk)
			{
				if (In.Cells.Num()) { Cen = CB.GetCenter(); Rad = (CB.GetSize().X + CB.GetSize().Y) * .25; }
				else { Cen = FVector2D((Pct(Xs, .98) + Pct(Xs, .02)) * .5, (Pct(Ys, .98) + Pct(Ys, .02)) * .5); Rad = D * .5; }
			}
			Rad = FMath::Max(Rad, D * .46);   // an arc seen from one side fits small: the width across is the diameter
			if (In.Cells.Num()) Rad = FMath::Min(Rad, FMath::Max(CB.GetSize().X, CB.GetSize().Y) * .55);
			Rad = FMath::Max(Rad, 1.5);
			TArray<double> Z; for (const FVector& P : Pts) Z.Add(P.Z);
			const double PLow = Pct(Z, .02), Top = Pct(Z, .98);
			const double Bot = PLow - In.FloorZ < 10 ? In.FloorZ : PLow;
			const double Hh = FMath::Max(2.0, Top - Bot), R = Rad;
			const double Step = ShapeStep(2 * UE_DOUBLE_PI * R * (Hh + R));
			TArray<FVector2D> Prof;
			const double c = FMath::Min(.8, R * .08);   // small rounding of the edges
			if (Style == TEXT("bin") || Style == TEXT("cup"))
			{
				const double Rb = Style == TEXT("bin") ? R * .86 : R * .9, Wl = FMath::Clamp(R * .05, .5, 1.0);
				Prof = { { 0, 0 }, { Rb - c, 0 }, { Rb, c }, { R, Hh - c }, { R - c * .5, Hh }, { R - Wl, Hh }, { Rb - Wl, Wl }, { 0, Wl } };
			}
			else if (Style == TEXT("roll"))
			{
				const double Hole = FMath::Max(1.0, R * .3);
				Prof = { { Hole, 0 }, { R - c, 0 }, { R, c }, { R, Hh - c }, { R - c, Hh }, { Hole, Hh }, { Hole, 0 } };
			}
			else if (Style == TEXT("bottle"))
			{
				const double Rn = FMath::Max(.8, R * .36);
				Prof = { { 0, 0 }, { R - c, 0 }, { R, c }, { R, Hh * .62 }, { Rn * 1.05, Hh * .80 }, { Rn, Hh * .86 }, { Rn, Hh * .9 }, { Rn * 1.18, Hh * .9 }, { Rn * 1.18, Hh }, { 0, Hh } };
			}
			else
				Prof = { { 0, 0 }, { R - c, 0 }, { R, c }, { R, Hh - c }, { R - c, Hh }, { 0, Hh } };
			FBuilder B(Out);
			Lathe(B, FVector(Cen.X, Cen.Y, Bot), FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector, Prof, Step);
			Info = FString::Printf(TEXT("반지름 %.1f, 높이 %.0f cm%s"), R, Hh, bOk ? TEXT("") : TEXT(" (원 맞춤 실패 → 칸 크기)"));
			return Out.Pos.Num() > 0;
		}
	}

	// ================================================================================================ entry
	bool BuildFittedMesh(EExhShape Kind, const FString& Style, const FExhFitIn& In, const FColorGrid* Colors, FExhMesh& Out, FString& Info)
	{
		Out = FExhMesh(); Info.Reset();
		bool bOk = false;
		TArray<int32> Plain;   // vertices with a set colour (a mirror's glass)
		switch (Kind)
		{
		case EExhShape::Box: bOk = FitBox(Style, In, Out, Info); break;
		case EExhShape::Panel: bOk = FitPanel(Style, In, Out, Info, &Plain); break;
		case EExhShape::Cylinder: bOk = FitCylinder(Style, In, Out, Info); break;
		case EExhShape::Surface:
		{
			// the object's own scan points as 1.5 cm cubes: a surface close to what was scanned, not the editor's coarser cells
			if (In.Points.Num() < 40) return false;
			const double H = 1.5;
			TSet<FIntVector> Seen;
			for (const FVector& P : In.Points) Seen.Add(FIntVector(FMath::FloorToInt(P.X / H), FMath::FloorToInt(P.Y / H), FMath::FloorToInt(P.Z / H)));
			TArray<FVector> Cubes; Cubes.Reserve(Seen.Num());
			for (const FIntVector& K : Seen) Cubes.Add((FVector(K) + FVector(.5)) * H);
			bOk = BuildShapeMesh(Cubes, H, Colors, 2, Out);
			Info = FString::Printf(TEXT("점 %d개로 만든 표면"), In.Points.Num());
			return bOk;
		}
		default: return false;
		}
		if (!bOk || Out.Pos.Num() < 3 || Out.Tri.Num() < 3) { Out = FExhMesh(); return false; }
		Colour(Out, Colors, 6.0);
		if (Plain.Num()) Out.Plain.Init(0, Out.Pos.Num());
		for (int32 v : Plain) { Out.Col[v] = FColor(168, 174, 180); Out.Plain[v] = 1; }
		Out.CellCm = 2;
		return true;
	}

	// ================================================================================================ a name from the points
	bool ExhIsGenericName(const FString& Name)
	{
		const FString N = BaseName(Name);
		for (const TCHAR* W : { TEXT(""), TEXT("새 사물"), TEXT("새사물"), TEXT("사물"), TEXT("물건"), TEXT("물체"), TEXT("object"), TEXT("new object"), TEXT("unknown"), TEXT("?"), TEXT("모양") })
			if (N == W) return true;
		return false;
	}

	EExhShape ExhGuessShape(const TArray<FVector>& Points, double FloorZ, FString& Style, FString& Name)
	{
		Style.Reset(); Name.Reset();
		if (Points.Num() < 40) return EExhShape::Surface;
		const int32 Stride = FMath::Max(1, Points.Num() / 6000);
		TArray<FVector> P; for (int32 i = 0; i < Points.Num(); i += Stride) P.Add(Points[i]);
		// how thin: the smallest spread of the points (PCA)
		FVector C = FVector::ZeroVector; for (const FVector& X : P) C += X; C /= P.Num();
		double A[3][3] = {};
		for (const FVector& X : P) { const FVector D = X - C; for (int32 i = 0; i < 3; i++) for (int32 j = 0; j < 3; j++) A[i][j] += D[i] * D[j]; }
		for (int32 i = 0; i < 3; i++) for (int32 j = 0; j < 3; j++) A[i][j] /= P.Num();
		double Ev[3]; FVector E[3]; Eigen3(A, Ev, E);
		const double S0 = FMath::Sqrt(FMath::Max(0.0, Ev[0])), S1 = FMath::Sqrt(FMath::Max(0.0, Ev[1]));
		// footprint turned to its smallest area (as FitBox), long side L, short side Wd, height from the floor
		double BestA = 1e18, L = 0, Wd = 0;
		TArray<double> Xs, Ys; Xs.SetNumUninitialized(P.Num()); Ys.SetNumUninitialized(P.Num());
		for (int32 Deg = 0; Deg < 90; Deg += 3)
		{
			const double T = FMath::DegreesToRadians((double)Deg), c = FMath::Cos(T), s = FMath::Sin(T);
			for (int32 i = 0; i < P.Num(); i++) { Xs[i] = P[i].X * c + P[i].Y * s; Ys[i] = -P[i].X * s + P[i].Y * c; }
			const double Ex = Pct(Xs, .98) - Pct(Xs, .02), Ey = Pct(Ys, .98) - Pct(Ys, .02);
			if (Ex * Ey < BestA) { BestA = Ex * Ey; L = FMath::Max(Ex, Ey); Wd = FMath::Min(Ex, Ey); }
		}
		TArray<double> Z; for (const FVector& X : P) Z.Add(X.Z);
		const double Bot = Pct(Z, .02) - FloorZ, Top = Pct(Z, .98) - FloorZ, Hh = Top - Bot;
		const bool bOnFloor = Bot < 25;
		auto Set = [&](EExhShape K, const TCHAR* St, const TCHAR* Nm) { Style = St; Name = Nm; return K; };

		// a thin panel: standing (a picture, a door) or lying (a book; a rug stays as scanned)
		if (S0 < 1.6 && S1 > 6)
		{
			const bool bUpright = FMath::Abs(E[0].Z) < .4;
			if (bUpright)
			{
				if (bOnFloor && Hh > 150 && L > 55 && L < 130) return Set(EExhShape::Panel, TEXT("door"), TEXT("문"));
				return Set(EExhShape::Panel, TEXT("frame"), TEXT("액자"));
			}
			if (!bOnFloor && L < 45) return Set(EExhShape::Box, TEXT("book"), TEXT("책"));
			return EExhShape::Surface;
		}
		if (bOnFloor)
		{
			if (Top > 140 && L > 60) return Set(EExhShape::Box, TEXT("wardrobe"), L >= 80 ? TEXT("장롱") : TEXT("수납장"));
			if (Top < 80 && L > 150 && Wd > 80) return Set(EExhShape::Box, TEXT("bed"), TEXT("침대"));
			if (Top > 55 && Top < 90 && L > 60)
			{
				// a table: little in the middle band (legs only); a chest of drawers: full all the way down
				int32 Mid = 0; for (const FVector& X : P) if (X.Z - FloorZ > Top * .2 && X.Z - FloorZ < Top * .7) Mid++;
				return (double)Mid / P.Num() < .15 ? Set(EExhShape::Box, TEXT("table"), TEXT("탁자")) : Set(EExhShape::Box, TEXT("dresser"), TEXT("서랍장"));
			}
			if (Top > 30 && Top < 140 && L > 40) return Set(EExhShape::Box, TEXT("dresser"), TEXT("수납장"));
			if (Top < 60 && L < 60) return Set(EExhShape::Box, TEXT("box"), TEXT("상자"));
			return EExhShape::Surface;
		}
		// small things on furniture: round from above = a bottle / can / cup, else a box (a flat one = a book)
		if (FMath::Max3(L, Wd, Hh) < 50)
		{
			FVector2D M(0, 0); for (const FVector& X : P) M += FVector2D(X.X, X.Y); M /= P.Num();
			TArray<double> R; for (const FVector& X : P) R.Add(FVector2D::Distance(FVector2D(X.X, X.Y), M));
			const double Rm = Pct(R, .5), Rs = Pct(R, .9) - Pct(R, .1);
			const bool bRound = L < Wd * 1.35 && Rm > 1 && Rs < Rm * .9;
			if (bRound)
			{
				const double D = L;
				if (Hh > D * 2.2) return Set(EExhShape::Cylinder, TEXT("bottle"), TEXT("병"));
				if (Hh > D * .9) return Set(EExhShape::Cylinder, TEXT("can"), TEXT("통"));
				return Set(EExhShape::Cylinder, TEXT("cup"), TEXT("그릇"));
			}
			if (Hh < L * .35) return Set(EExhShape::Box, TEXT("book"), TEXT("책"));
			return Set(EExhShape::Box, TEXT("box"), TEXT("상자"));
		}
		return EExhShape::Surface;
	}
}
