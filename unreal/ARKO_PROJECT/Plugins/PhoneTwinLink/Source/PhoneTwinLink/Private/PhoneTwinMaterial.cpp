// The immersive look on the GPU: one material on the static point cloud computes, every frame and for every point, what
// BuildImmersive / BuildGlow used to compute on the CPU (real colours around the audience, drifting blue dust, the trail,
// gold touch waves). Nothing is rebuilt or re-uploaded while playing, so the picture runs at the game's frame rate.
#include "PhoneTwinCloud.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "MaterialDomain.h"
#include "Engine/Texture2D.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#if WITH_EDITOR
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "MaterialShared.h"
#include "RHIGlobals.h"
#endif
#include "PhoneTwinExhibition.h"

DEFINE_LOG_CATEGORY_STATIC(LogPhoneTwinMat, Log, All);

namespace PhoneTwin
{
	// Same numbers as BuildImmersive / BuildGlow (PhoneTwinCloud.cpp) and web/immersive.js. Units: cm in the actor's frame.
	// P = world position of the sprite corner, C = point colour (linear), Stage 0 = emissive colour, 1 = world position offset.
	static const TCHAR* GImmersiveCode = TEXT(R"HLSL(
float3 C0 = C.rgb;
float cy = cos(Org.w), sy = sin(Org.w);
float3 d0 = P - Org.xyz;
float3 L = float3(cy * d0.x + sy * d0.y, -sy * d0.x + cy * d0.y, d0.z);
float3 q = floor(C0 * 255.0 + 0.5);
float Rnd = frac(sin(dot(q, float3(12.9898, 78.233, 37.719))) * 43758.5453);
float S1 = frac(sin(dot(q, float3(39.346, 11.135, 83.155))) * 24634.6345);
float T = Bv.w;
float Mode = Cm.x;
float Reveal = saturate(A.z);
float D = length(L.xy - A.xy) / 100.0;
float3 Col = C0;
float3 Off = float3(0, 0, 0);
if (Mode > 3.5)
{
}
else if (Mode > 2.5)
{
	float Dcm = D * 100.0;
	float FarR = max(G1.y, G1.x + 1.0);
	float t = saturate((Dcm - G1.x) / (FarR - G1.x));
	float Near = Reveal * (1.0 - t * t * (3.0 - 2.0 * t));
	float Dim = lerp(G2.x, G1.w, Reveal);
	float Tw = 1.0 - G2.z * (1.0 - Near) * (0.5 + 0.5 * sin(T * (0.8 + 1.4 * S1) + Rnd * 6.283));
	Col = lerp(C0, float3(1, 1, 1), G2.y * Near) * (lerp(Dim, G1.z, Near) * Tw);
}
else
{
	float R = max(0.05, A.w / 100.0);
	float Near = (1.0 - smoothstep(R * 0.45, R, D)) * Reveal;
	float2 uv = (L.xy - Mem.xy) / max(Mem.zw, float2(1.0, 1.0));
	float M = Trail.SampleLevel(TrailSampler, uv, 0).r;
	float MemK = Mode > 1.5 ? 0.9 : 0.7;
	float FarA0 = Mode > 1.5 ? 0.30 : 0.10;
	float Lit = max(Near, M * MemK);
	float Wave = 0;
	if (Mode > 0.5 && Mode < 1.5)
	{
		float4 Ws[4] = { W0, W1, W2, W3 };
		float Amps[4] = { WA.x, WA.y, WA.z, WA.w };
		for (int k = 0; k < 4; k++)
		{
			float Age = Ws[k].w;
			if (Age < 0.0 || Age > 8.0 || Amps[k] <= 0.0) continue;
			float Dw = length(L - Ws[k].xyz) / 100.0, Wr = Age * Cm.y / 100.0;
			float a1 = (Dw - Wr) * 4.5, a2 = (Dw - Wr * 0.6) * 7.0;
			float Ring = exp(-a1 * a1) + 0.35 * exp(-a2 * a2);
			Wave = max(Wave, Ring * exp(-Age * 0.45) * Amps[k]);
		}
		Lit = max(Lit, Wave * 0.8);
	}
	Lit = min(Lit, 1.0);
	float Far = 1.0 - Lit;
	float Tw = 0.65 + 0.35 * sin(T * (1.2 + Rnd * 3.0) + Rnd * 50.0);
	float FarA = FarA0 * Tw * (1.0 - smoothstep(R, R * 5.0, D) * 0.6);
	float Al = saturate(lerp(FarA, 1.0, Lit) * Bv.y);
	float Shown = min(1.0, Al * 2.5);
	float Px = L.x / 100.0, Py = L.z / 100.0, Pz = L.y / 100.0;
	float Td = T * 0.18 + Rnd * 6.2832;
	float Dx = sin(Td * 1.3 + Py * 2.1 + Pz), Dz = cos(Td * 1.1 + Px * 1.9 - Py);
	float Dy = sin(Td * 0.7 + Px * 1.3) * 0.5 + (Rnd - 0.25) * 0.9 + (Py - Bv.z / 100.0) * 0.15;
	float Amt = Bv.x * Far * Far * (0.3 + 0.7 * Rnd) * 100.0;
	float3 OffL = float3(Dx, Dz, Dy) * Amt;
	Off = float3(cy * OffL.x - sy * OffL.y, sy * OffL.x + cy * OffL.y, OffL.z);
	float Grey = dot(C0, float3(0.299, 0.587, 0.114));
	Col = lerp(float3(0.45, 0.62, 1.0) * (0.35 + Grey), C0 * 1.1, Lit) + float3(1.0, 0.78, 0.4) * (Wave * 0.45);
	Col *= Shown * lerp(0.6, 1.0, Lit) * (1.0 + Wave * 0.9) * lerp(0.6, 1.0, Lit);
}
if (Stage > 0.5) return Off;
return saturate(Col) * Gain.rgb;
)HLSL");

	const TCHAR* ImmersiveMaterialPath() { return TEXT("/Game/PhoneTwinRuntime/M_PhoneTwinImmersive.M_PhoneTwinImmersive"); }   // always cooked (DefaultGame.ini)

#if WITH_EDITOR
	UMaterial* BuildImmersiveMaterial(UObject* Outer, FName Name, EObjectFlags Flags)
	{
		UMaterial* M = NewObject<UMaterial>(Outer, Name, Flags);
		M->MaterialDomain = MD_Surface;
		M->SetShadingModel(MSM_Unlit);
		M->BlendMode = BLEND_Masked;
		M->OpacityMaskClipValue = .5f;
		M->TwoSided = true;
		M->bUsedWithLidarPointCloud = true;
		UMaterialEditorOnlyData* Ed = M->GetEditorOnlyData();

		auto Add = [M](UMaterialExpression* E) { E->Material = M; M->GetExpressionCollection().AddExpression(E); return E; };
		auto* VC = Cast<UMaterialExpressionVertexColor>(Add(NewObject<UMaterialExpressionVertexColor>(M)));
		auto* WP = Cast<UMaterialExpressionWorldPosition>(Add(NewObject<UMaterialExpressionWorldPosition>(M)));
		WP->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;   // the point's own place, also in the pixel shader
		// a vector parameter's first pin is RGB only: append its alpha pin to get all four values
		auto Vec4 = [&](const TCHAR* ParamName, const FLinearColor& Default) -> UMaterialExpression*
		{
			auto* P = Cast<UMaterialExpressionVectorParameter>(Add(NewObject<UMaterialExpressionVectorParameter>(M)));
			P->ParameterName = ParamName; P->DefaultValue = Default;
			auto* Ap = Cast<UMaterialExpressionAppendVector>(Add(NewObject<UMaterialExpressionAppendVector>(M)));
			Ap->A.Connect(0, P); Ap->B.Connect(4, P);
			return Ap;
		};
		auto* Gain = Cast<UMaterialExpressionVectorParameter>(Add(NewObject<UMaterialExpressionVectorParameter>(M)));
		Gain->ParameterName = TEXT("PC__Gain"); Gain->DefaultValue = FLinearColor::White;   // the LiDAR component sets it (Cloud->Gain)
		auto* Tex = Cast<UMaterialExpressionTextureObjectParameter>(Add(NewObject<UMaterialExpressionTextureObjectParameter>(M)));
		Tex->ParameterName = TEXT("PT_Trail");
		Tex->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
		Tex->SamplerType = SAMPLERTYPE_LinearColor;

		struct FIn { const TCHAR* Name; UMaterialExpression* E; int32 Out; };
		const TArray<FIn> Shared = {
			{ TEXT("C"), VC, 0 }, { TEXT("P"), WP, 0 },
			{ TEXT("Org"), Vec4(TEXT("PT_Org"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("A"), Vec4(TEXT("PT_A"), FLinearColor(0, 0, 0, 160)), 0 },
			{ TEXT("Bv"), Vec4(TEXT("PT_B"), FLinearColor(.6f, 1, 0, 0)), 0 },
			{ TEXT("Cm"), Vec4(TEXT("PT_C"), FLinearColor(4, 180, 0, 0)), 0 },
			{ TEXT("W0"), Vec4(TEXT("PT_W0"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("W1"), Vec4(TEXT("PT_W1"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("W2"), Vec4(TEXT("PT_W2"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("W3"), Vec4(TEXT("PT_W3"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("WA"), Vec4(TEXT("PT_WA"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("Mem"), Vec4(TEXT("PT_Mem"), FLinearColor(-300, -300, 600, 600)), 0 },
			{ TEXT("G1"), Vec4(TEXT("PT_G1"), FLinearColor(120, 450, 1, .18f)), 0 },
			{ TEXT("G2"), Vec4(TEXT("PT_G2"), FLinearColor(.35f, .35f, .2f, 0)), 0 },
			{ TEXT("Trail"), Tex, 0 }, { TEXT("Gain"), Gain, 0 },
		};
		auto MakeCustom = [&](float Stage)
		{
			auto* Cu = Cast<UMaterialExpressionCustom>(Add(NewObject<UMaterialExpressionCustom>(M)));
			Cu->Code = GImmersiveCode; Cu->OutputType = CMOT_Float3; Cu->Description = Stage > .5f ? TEXT("PhoneTwinOffset") : TEXT("PhoneTwinColour");
			Cu->Inputs.Reset();
			for (const FIn& I : Shared) { FCustomInput C; C.InputName = I.Name; C.Input.Connect(I.Out, I.E); Cu->Inputs.Add(C); }
			auto* K = Cast<UMaterialExpressionConstant>(Add(NewObject<UMaterialExpressionConstant>(M))); K->R = Stage;
			FCustomInput S; S.InputName = TEXT("Stage"); S.Input.Connect(0, K); Cu->Inputs.Add(S);
			return Cu;
		};
		Ed->EmissiveColor.Connect(0, MakeCustom(0));
		Ed->WorldPositionOffset.Connect(0, MakeCustom(1));
		Ed->OpacityMask.Connect(4, VC);   // round points: the LiDAR vertex factory puts the circle in the vertex alpha
		M->PreEditChange(nullptr);
		M->PostEditChange();
		return M;
	}
#endif

	UMaterialInterface* GetImmersiveMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached;
		static bool bTried = false;
		if (Cached.IsValid()) return Cached.Get();
		if (bTried) return nullptr;
		bTried = true;
		// a saved asset (made by the editor module) works in packaged games too
		UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, ImmersiveMaterialPath(), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!M) M = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/PhoneTwinScans/M_PhoneTwinImmersive.M_PhoneTwinImmersive"), nullptr, LOAD_NoWarn | LOAD_Quiet);   // older place
#if WITH_EDITOR
		if (!M)
		{
			UMaterial* Built = BuildImmersiveMaterial(GetTransientPackage(), TEXT("M_PhoneTwinImmersive_Transient"), RF_Transient);
			Built->AddToRoot();
			M = Built;
		}
		// the first frames must not draw the default material: wait for this one's shaders (cached after the first time)
		if (UMaterial* Base = M ? M->GetMaterial() : nullptr)
			if (FMaterialResource* R = Base->GetMaterialResource(GMaxRHIFeatureLevel)) R->FinishCompilation();
#endif
		if (M) { UE_LOG(LogPhoneTwinMat, Log, TEXT("immersive material: %s"), *M->GetPathName()); }
		else { UE_LOG(LogPhoneTwinMat, Warning, TEXT("immersive material not available: falling back to rebuilding the cloud on the CPU")); }
		Cached = M;
		return M;
	}

	// ================================================================================================ exhibition materials
	// Dusty surface (lit). C = vertex colour (scan, sRGB bytes), R = TexCoord0 (x dust cleared now, y ever), P = world position (cm),
	// SA = (review 0..1, time s, dust tint, edge glow), SB = (review glow, -, -, -). Stage 0 base colour, 1 emissive, 2 roughness.
	static const TCHAR* GExhSurfaceCode = TEXT(R"HLSL(
float3 Real = pow(saturate(C.rgb), 2.2);
float Grain = 0; float Amp = 0.5; float Wsum = 0;
float3 X = P / 2.3;
for (int o = 0; o < 3; o++)
{
	float3 I = floor(X); float3 Fr = frac(X); Fr = Fr * Fr * (3.0 - 2.0 * Fr);
	float V = 0;
	for (int k = 0; k < 8; k++)
	{
		float3 c = float3(k & 1, (k >> 1) & 1, (k >> 2) & 1);
		float h = frac(sin(dot(I + c, float3(127.1, 311.7, 74.7))) * 43758.5453);
		float3 w = lerp(1.0 - Fr, Fr, c);
		V += h * w.x * w.y * w.z;
	}
	Grain += V * Amp; Wsum += Amp; Amp *= 0.5; X = X * 2.13 + 17.3;
}
Grain /= Wsum;
float Rv = lerp(R.x, R.y, saturate(SA.x));
float Thr = 0.18 + 0.62 * Grain;
float M = smoothstep(Thr - 0.1, Thr + 0.1, Rv);
float3 Dust = (0.16 + 0.2 * Grain) * SA.z * float3(1, 1, 1);
if (Stage < 0.5) return lerp(Dust, Real, M);
if (Stage < 1.5)
{
	float Edge = M * (1.0 - M) * 4.0 * step(0.02, Rv);
	float3 E = float3(1, 1, 1) * Edge * SA.w;
	E += saturate(SA.x) * SB.x * (Real * M * 0.6 + Dust * (1.0 - M) * 0.05);
	return E;
}
return lerp(1.0, 0.55, M).xxx;
)HLSL");

	// Dust motes and the visitor's light: camera-facing quads made from one point each (all four corners share it).
	// P = world position (cm, before the offset), UVc = corner (-1..1), Sd = (seed, kind 0 air / 1 on a surface / 2 the light),
	// N = normal (surface motes), Cam = camera, DL = (light xyz, lit radius), DH = (hand xyz, sweep 0..1),
	// DT = (time, mote cm, air brightness, lit gain), DX = (light size cm, light gain, -, fade 0..1). Stage 0 emissive, 1 offset.
	static const TCHAR* GExhDustCode = TEXT(R"HLSL(
float Seed = Sd.x; float Kind = Sd.y; float T = DT.x;
float3 Off = float3(0, 0, 0);
float3 ToH = P - DH.xyz; float Dh = length(ToH);
float Push = DH.w * saturate(1.0 - Dh / 45.0); Push *= Push;
if (Kind < 1.5)
{
	float A = Seed * 43.98;
	float Sp = 0.05 + 0.08 * frac(Seed * 13.7);
	float AmpD = Kind < 0.5 ? 22.0 : 1.2;
	Off = float3(sin(T * Sp * 1.3 + A), cos(T * Sp * 1.1 + A * 1.7), sin(T * Sp * 0.7 + A * 2.3) * 0.6) * AmpD;
	float3 Away = Dh > 0.01 ? ToH / Dh : float3(0, 0, 1);
	Off += (normalize(N + Away * 0.8 + float3(0, 0, 0.001)) * (Kind > 0.5 ? 38.0 : 22.0) + float3(0, 0, 12.0)) * Push * (0.4 + 0.6 * frac(Seed * 31.3));
}
if (Stage > 0.5)
{
	float3 Ctr = P + Off;
	float3 V = normalize(Ctr - Cam);
	float3 Rt = cross(float3(0, 0, 1), V);
	Rt = length(Rt) < 0.001 ? float3(1, 0, 0) : normalize(Rt);
	float3 Up = cross(V, Rt);
	float Size = Kind > 1.5 ? DX.x : DT.y * (0.6 + 0.8 * frac(Seed * 7.3));
	return Off + (Rt * UVc.x + Up * UVc.y) * Size;
}
float R2 = dot(UVc, UVc);
if (Kind > 1.5)
{
	float Br = 0.86 + 0.14 * sin(T * 1.6);
	float Core = exp(-R2 * 70.0) * 30.0 + exp(-R2 * 16.0) * 3.0, Glow = exp(-R2 * 4.0) * 0.9;
	return float3(1, 1, 1) * (Core + Glow) * DX.y * Br * DX.w;
}
float Disc = saturate(1.0 - R2); Disc *= Disc;
float Dl = length(P + Off - DL.xyz) / max(1.0, DL.w);
float Lit = exp(-Dl * Dl * 2.2);
float Tw = 0.55 + 0.45 * sin(T * (0.6 + 2.0 * frac(Seed * 17.1)) + Seed * 40.0);
float B = DT.z * Tw + Lit * DT.w * (Kind > 0.5 ? 0.55 : 1.0);
B *= (1.0 - 0.85 * Push) * DX.w;
B *= saturate((length(P - Cam) - 40.0) / 70.0);
return float3(1, 1, 1) * B * Disc;
)HLSL");

	// The point cloud under dust (scan points and the points made in its holes). C = point colour (bytes / 255, as the web
	// draws them), P = world position of the sprite (no offsets), Org = cloud origin + yaw (to the actor frame, cm).
	// Reveal atlas: the z slices of the dust grid side by side, R = cleared now, G = ever. RV0 = (grid min xyz, cell cm),
	// RV1 = (n xyz, tiles across), RV2 = (atlas w, h, -, -). EA = (review 0..1, time, preview 0..1, highlight made points 0..1),
	// EB = (dust far, dust lit gain, colour gain, edge glow), EL = (light xyz actor frame, light radius cm),
	// EH = (made points 0/1, visitor fade 0..1, dust stir cm, colour gamma). Stage 0 = emissive, 1 = world position offset.
	static const TCHAR* GExhPointsCode = TEXT(R"HLSL(
float cy = cos(Org.w), sy = sin(Org.w);
float3 d0 = P - Org.xyz;
float3 L = float3(cy * d0.x + sy * d0.y, -sy * d0.x + cy * d0.y, d0.z);
float3 C0 = C.rgb;
float T = EA.y;
float3 q = floor(C0 * 255.0 + 0.5);
float Rnd = frac(sin(dot(q, float3(12.9898, 78.233, 37.719))) * 43758.5453);
float Rnd2 = frac(sin(dot(q, float3(39.346, 11.135, 83.155))) * 24634.6345);
float2 Rv = float2(0, 0);
float3 Nn = RV1.xyz;
float3 g = (L - RV0.xyz) / max(RV0.w, 0.01) - 0.5;
if (RV2.x > 0.5 && g.x > -1.0 && g.y > -1.0 && g.z > -1.0 && g.x < Nn.x && g.y < Nn.y && g.z < Nn.z)
{
	g = clamp(g, float3(0, 0, 0), Nn - 1.0);
	float z0 = floor(g.z); float fz = g.z - z0; float z1 = min(z0 + 1.0, Nn.z - 1.0);
	float TX = max(RV1.w, 1.0);
	float2 T0 = float2(z0 - TX * floor(z0 / TX), floor(z0 / TX));
	float2 T1 = float2(z1 - TX * floor(z1 / TX), floor(z1 / TX));
	float2 xy = g.xy + 0.5;
	float4 Sa = Rev.SampleLevel(RevSampler, (T0 * Nn.xy + xy) / RV2.xy, 0);
	float4 Sb = Rev.SampleLevel(RevSampler, (T1 * Nn.xy + xy) / RV2.xy, 0);
	Rv = lerp(float2(Sa.r, Sa.g), float2(Sb.r, Sb.g), fz);
}
float Grain = 0; float Amp = 0.5; float Ws = 0;
float3 X = L / 2.3;
for (int o = 0; o < 2; o++)
{
	float3 I = floor(X); float3 Fr = frac(X); Fr = Fr * Fr * (3.0 - 2.0 * Fr);
	float V = 0;
	for (int k = 0; k < 8; k++)
	{
		float3 c = float3(k & 1, (k >> 1) & 1, (k >> 2) & 1);
		float h = frac(sin(dot(I + c, float3(127.1, 311.7, 74.7))) * 43758.5453);
		float3 w = lerp(1.0 - Fr, Fr, c);
		V += h * w.x * w.y * w.z;
	}
	Grain += V * Amp; Ws += Amp; Amp *= 0.5; X = X * 2.13 + 17.3;
}
Grain /= Ws;
float Pre = saturate(EA.z);
float Rvm = max(lerp(Rv.x, Rv.y, saturate(EA.x)), Pre);
float Thr = 0.16 + 0.6 * Grain;
float M = smoothstep(Thr - 0.08, Thr + 0.08, Rvm);
if (Stage > 0.5)
{
	float Td = T * 0.35 + Rnd * 6.2832;
	float3 Off = float3(sin(Td * 1.3 + Rnd2 * 9.0), cos(Td * 1.1 + Rnd * 7.0), sin(Td * 0.8 + Rnd2 * 3.0)) * EH.z * (1.0 - M);
	return float3(cy * Off.x - sy * Off.y, sy * Off.x + cy * Off.y, Off.z);
}
float Dl = length(L - EL.xyz) / max(1.0, EL.w);
float Lit = exp(-Dl * Dl * 2.2) * EH.y;
float Tw = 0.7 + 0.3 * sin(T * (0.5 + 1.3 * Rnd2) + Rnd * 40.0);
float Lum = dot(C0, float3(0.299, 0.587, 0.114));
float3 Dust = (0.55 + 0.45 * Rnd) * (0.65 + 0.5 * Lum) * (EB.x * Tw + Lit * EB.y) * float3(1, 1, 1);
float3 Real = pow(saturate(C0), max(EH.w, 0.3)) * EB.z * (1.0 + 0.35 * Lit);
float Edge = M * (1.0 - M) * 4.0 * step(0.02, Rvm) * (1.0 - Pre);
float3 Col = lerp(Dust, Real, M) + float3(1, 1, 1) * Edge * EB.w * (0.5 + 0.5 * Lit);
Col = lerp(Col, float3(1, 1, 1) * (0.3 + 0.7 * max(M, 0.3)), saturate(EA.w) * EH.x * 0.7);
return max(Col, float3(0, 0, 0));
)HLSL");

	const TCHAR* ExhSurfaceMaterialPath() { return TEXT("/Game/PhoneTwinRuntime/M_PhoneTwinExhSurface.M_PhoneTwinExhSurface"); }
	const TCHAR* ExhDustMaterialPath() { return TEXT("/Game/PhoneTwinRuntime/M_PhoneTwinExhDust.M_PhoneTwinExhDust"); }
	const TCHAR* ExhPointsMaterialPath() { return TEXT("/Game/PhoneTwinRuntime/M_PhoneTwinExhPoints.M_PhoneTwinExhPoints"); }

#if WITH_EDITOR
	namespace
	{
		struct FGraph
		{
			UMaterial* M;
			UMaterialExpression* Add(UMaterialExpression* E) { E->Material = M; M->GetExpressionCollection().AddExpression(E); return E; }
			template<class T> T* New() { return Cast<T>(Add(NewObject<T>(M))); }
			UMaterialExpression* Vec4(const TCHAR* Name, const FLinearColor& Default)
			{
				auto* P = New<UMaterialExpressionVectorParameter>(); P->ParameterName = Name; P->DefaultValue = Default;
				auto* Ap = New<UMaterialExpressionAppendVector>(); Ap->A.Connect(0, P); Ap->B.Connect(4, P);
				return Ap;
			}
			UMaterialExpression* Tex(int32 Index) { auto* T = New<UMaterialExpressionTextureCoordinate>(); T->CoordinateIndex = Index; return T; }
			struct FIn { const TCHAR* Name; UMaterialExpression* E; int32 Out; };
			UMaterialExpressionCustom* Custom(const TCHAR* Code, const TCHAR* Desc, const TArray<FIn>& In, float Stage)
			{
				auto* Cu = New<UMaterialExpressionCustom>();
				Cu->Code = Code; Cu->OutputType = CMOT_Float3; Cu->Description = Desc;
				Cu->Inputs.Reset();
				for (const FIn& I : In) { FCustomInput C; C.InputName = I.Name; C.Input.Connect(I.Out, I.E); Cu->Inputs.Add(C); }
				auto* K = New<UMaterialExpressionConstant>(); K->R = Stage;
				FCustomInput S; S.InputName = TEXT("Stage"); S.Input.Connect(0, K); Cu->Inputs.Add(S);
				return Cu;
			}
		};
	}

	UMaterial* BuildExhSurfaceMaterial(UObject* Outer, FName Name, EObjectFlags Flags)
	{
		UMaterial* M = NewObject<UMaterial>(Outer, Name, Flags);
		M->MaterialDomain = MD_Surface;
		M->SetShadingModel(MSM_DefaultLit);
		M->BlendMode = BLEND_Opaque;
		M->TwoSided = true;
		FGraph G{ M };
		auto* VC = G.New<UMaterialExpressionVertexColor>();
		auto* WP = G.New<UMaterialExpressionWorldPosition>();
		const TArray<FGraph::FIn> In = { { TEXT("C"), VC, 0 }, { TEXT("R"), G.Tex(0), 0 }, { TEXT("P"), WP, 0 },
			{ TEXT("SA"), G.Vec4(TEXT("PT_SA"), FLinearColor(0, 0, 1, .6f)), 0 }, { TEXT("SB"), G.Vec4(TEXT("PT_SB"), FLinearColor(1, 0, 0, 0)), 0 } };
		UMaterialEditorOnlyData* Ed = M->GetEditorOnlyData();
		Ed->BaseColor.Connect(0, G.Custom(GExhSurfaceCode, TEXT("PhoneTwinDustBase"), In, 0));
		Ed->EmissiveColor.Connect(0, G.Custom(GExhSurfaceCode, TEXT("PhoneTwinDustGlow"), In, 1));
		auto* Mask = G.New<UMaterialExpressionComponentMask>(); Mask->R = true; Mask->G = Mask->B = Mask->A = false;
		Mask->Input.Connect(0, G.Custom(GExhSurfaceCode, TEXT("PhoneTwinDustRough"), In, 2));
		Ed->Roughness.Connect(0, Mask);
		auto* Spec = G.New<UMaterialExpressionConstant>(); Spec->R = .3f;
		Ed->Specular.Connect(0, Spec);
		M->PreEditChange(nullptr);
		M->PostEditChange();
		return M;
	}

	UMaterial* BuildExhDustMaterial(UObject* Outer, FName Name, EObjectFlags Flags)
	{
		UMaterial* M = NewObject<UMaterial>(Outer, Name, Flags);
		M->MaterialDomain = MD_Surface;
		M->SetShadingModel(MSM_Unlit);
		M->BlendMode = BLEND_Additive;
		M->TwoSided = true;
		FGraph G{ M };
		auto* WP = G.New<UMaterialExpressionWorldPosition>();
		WP->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;   // the mote's own point, also in the pixel shader
		const TArray<FGraph::FIn> In = { { TEXT("P"), WP, 0 }, { TEXT("UVc"), G.Tex(0), 0 }, { TEXT("Sd"), G.Tex(1), 0 },
			{ TEXT("N"), G.New<UMaterialExpressionVertexNormalWS>(), 0 }, { TEXT("Cam"), G.New<UMaterialExpressionCameraPositionWS>(), 0 },
			{ TEXT("DL"), G.Vec4(TEXT("PT_DL"), FLinearColor(0, 0, 0, 180)), 0 }, { TEXT("DH"), G.Vec4(TEXT("PT_DH"), FLinearColor(0, 0, -1e5f, 0)), 0 },
			{ TEXT("DT"), G.Vec4(TEXT("PT_DT"), FLinearColor(0, .45f, .05f, 1.2f)), 0 }, { TEXT("DX"), G.Vec4(TEXT("PT_DX"), FLinearColor(40, 1, 0, 1)), 0 } };
		UMaterialEditorOnlyData* Ed = M->GetEditorOnlyData();
		Ed->EmissiveColor.Connect(0, G.Custom(GExhDustCode, TEXT("PhoneTwinMoteColour"), In, 0));
		Ed->WorldPositionOffset.Connect(0, G.Custom(GExhDustCode, TEXT("PhoneTwinMoteOffset"), In, 1));
		M->PreEditChange(nullptr);
		M->PostEditChange();
		return M;
	}

	UMaterial* BuildExhPointsMaterial(UObject* Outer, FName Name, EObjectFlags Flags)
	{
		UMaterial* M = NewObject<UMaterial>(Outer, Name, Flags);
		M->MaterialDomain = MD_Surface;
		M->SetShadingModel(MSM_Unlit);
		M->BlendMode = BLEND_Masked;
		M->OpacityMaskClipValue = .5f;
		M->TwoSided = true;
		M->bUsedWithLidarPointCloud = true;
		FGraph G{ M };
		auto* VC = G.New<UMaterialExpressionVertexColor>();
		auto* WP = G.New<UMaterialExpressionWorldPosition>();
		WP->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;   // the point's own place, also in the pixel shader
		auto* Tex = G.New<UMaterialExpressionTextureObjectParameter>();
		Tex->ParameterName = TEXT("PT_Reveal");
		Tex->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
		Tex->SamplerType = SAMPLERTYPE_LinearColor;
		const TArray<FGraph::FIn> In = { { TEXT("C"), VC, 0 }, { TEXT("P"), WP, 0 },
			{ TEXT("Org"), G.Vec4(TEXT("PT_Org"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("RV0"), G.Vec4(TEXT("PT_RV0"), FLinearColor(0, 0, 0, 4)), 0 },
			{ TEXT("RV1"), G.Vec4(TEXT("PT_RV1"), FLinearColor(1, 1, 1, 1)), 0 },
			{ TEXT("RV2"), G.Vec4(TEXT("PT_RV2"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("Rev"), Tex, 0 },
			{ TEXT("EA"), G.Vec4(TEXT("PT_EA"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("EB"), G.Vec4(TEXT("PT_EB"), FLinearColor(.06f, .6f, 1.1f, .6f)), 0 },
			{ TEXT("EL"), G.Vec4(TEXT("PT_EL"), FLinearColor(0, 0, -1e5f, 170)), 0 },
			{ TEXT("EH"), G.Vec4(TEXT("PT_EH"), FLinearColor(0, 0, .3f, 1)), 0 } };
		UMaterialEditorOnlyData* Ed = M->GetEditorOnlyData();
		Ed->EmissiveColor.Connect(0, G.Custom(GExhPointsCode, TEXT("PhoneTwinDustPoints"), In, 0));
		Ed->WorldPositionOffset.Connect(0, G.Custom(GExhPointsCode, TEXT("PhoneTwinDustStir"), In, 1));
		Ed->OpacityMask.Connect(4, VC);   // round points: the LiDAR vertex factory puts the circle in the vertex alpha
		M->PreEditChange(nullptr);
		M->PostEditChange();
		return M;
	}
#endif

	static UMaterialInterface* GetSavedOrBuilt(const TCHAR* Path, UMaterial* (*Build)(UObject*, FName, EObjectFlags), const TCHAR* TransientName, TWeakObjectPtr<UMaterialInterface>& Cached, bool& bTried)
	{
		if (Cached.IsValid()) return Cached.Get();
		if (bTried) return nullptr;
		bTried = true;
		UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
#if WITH_EDITOR
		if (!M && Build) { UMaterial* B = Build(GetTransientPackage(), TransientName, RF_Transient); B->AddToRoot(); M = B; }
		if (UMaterial* Base = M ? M->GetMaterial() : nullptr)
			if (FMaterialResource* R = Base->GetMaterialResource(GMaxRHIFeatureLevel)) R->FinishCompilation();
#endif
		if (M) { UE_LOG(LogPhoneTwinMat, Log, TEXT("exhibition material: %s"), *M->GetPathName()); }
		else { UE_LOG(LogPhoneTwinMat, Warning, TEXT("exhibition material %s not available (packaged without PhoneTwin.SaveMaterial?)"), Path); }
		Cached = M;
		return M;
	}

	UMaterialInterface* GetExhSurfaceMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached; static bool bTried = false;
#if WITH_EDITOR
		return GetSavedOrBuilt(ExhSurfaceMaterialPath(), &BuildExhSurfaceMaterial, TEXT("M_PhoneTwinExhSurface_Transient"), Cached, bTried);
#else
		return GetSavedOrBuilt(ExhSurfaceMaterialPath(), nullptr, nullptr, Cached, bTried);
#endif
	}

	UMaterialInterface* GetExhDustMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached; static bool bTried = false;
#if WITH_EDITOR
		return GetSavedOrBuilt(ExhDustMaterialPath(), &BuildExhDustMaterial, TEXT("M_PhoneTwinExhDust_Transient"), Cached, bTried);
#else
		return GetSavedOrBuilt(ExhDustMaterialPath(), nullptr, nullptr, Cached, bTried);
#endif
	}

	UMaterialInterface* GetExhPointsMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached; static bool bTried = false;
#if WITH_EDITOR
		return GetSavedOrBuilt(ExhPointsMaterialPath(), &BuildExhPointsMaterial, TEXT("M_PhoneTwinExhPoints_Transient"), Cached, bTried);
#else
		return GetSavedOrBuilt(ExhPointsMaterialPath(), nullptr, nullptr, Cached, bTried);
#endif
	}
}
