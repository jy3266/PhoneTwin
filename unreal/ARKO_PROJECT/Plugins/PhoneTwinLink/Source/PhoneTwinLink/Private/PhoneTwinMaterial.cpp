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
#include "Materials/MaterialExpressionSceneTexture.h"
#include "MaterialShared.h"
#include "RHIGlobals.h"
#endif
#include "PhoneTwinExhibition.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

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
			if (Age < 0.0 || Age > 14.0 || Amps[k] <= 0.0) continue;
			float Dw = length(L - Ws[k].xyz) / 100.0, Wr = Age * Cm.y / 100.0;
			float a1 = (Dw - Wr) * 3.2;
			float Ring = max(exp(-a1 * a1), Dw < Wr ? 0.55 * exp(-(Wr - Dw) * 1.1) : 0.0);
			Wave = max(Wave, Ring * exp(-Age * 0.24) * (1.0 - smoothstep(11.0, 14.0, Age)) * Amps[k]);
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

	// Light of a touch: from the spot a collision was touched it seeps out slowly through everything around, lifts the dust as it
	// goes and fades behind itself. W0..W3 = (spot xyz, seconds since; < 0 none) in the same frame as Wq, WA = strengths,
	// WP = (reach cm, seconds it takes to get there, seconds it lingers, brightness). Out: Wl = light here now, Wc = its front.
	static const TCHAR* GExhTouchLight = TEXT(R"HLSL(
float Wl = 0, Wc = 0;
{
	float4 Ws[4] = { W0, W1, W2, W3 };
	float Wa[4] = { WA.x, WA.y, WA.z, WA.w };
	float Wn = sin(Wq.x * 0.071 + Wq.y * 0.043) + sin(Wq.y * 0.089 - Wq.z * 0.057 + 1.7) + sin(Wq.z * 0.077 + Wq.x * 0.031 + 4.1);   // not a perfect ball
	for (int w = 0; w < 4; w++)
	{
		float Age = Ws[w].w;
		if (Age < 0.0 || Wa[w] <= 0.0) continue;
		float Dw = max(0.0, length(Wq - Ws[w].xyz) * (1.0 + 0.07 * Wn));
		float Fr = Dw / max(1.0, WP.x);
		if (Fr > 1.3) continue;
		float Tau = Age - WP.y * pow(Fr, 1.15);   // seconds since the front came by here
		float Att = Wa[w] * exp(-Fr * Fr * 1.5) * (1.0 - smoothstep(0.9, 1.3, Fr));
		Wl = max(Wl, Att * (Tau < 0.0 ? exp(Tau * 2.6) : exp(-Tau / max(0.1, WP.z))));
		Wc = max(Wc, Att * exp(-Tau * Tau * 2.2));
	}
}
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
float3 Wq = P + Off;
)HLSL");
	static const TCHAR* GExhDustEnd = TEXT(R"HLSL(
float Dl = length(P + Off - DL.xyz) / max(1.0, DL.w);
float Lit = exp(-Dl * Dl * 2.2);
float Tw = 0.55 + 0.45 * sin(T * (0.6 + 2.0 * frac(Seed * 17.1)) + Seed * 40.0);
float B = DT.z * Tw + Lit * DT.w * (Kind > 0.5 ? 0.55 : 1.0);
B += (Wl * 0.25 + Wc * 0.9) * WP.w * (0.4 + 0.6 * Tw);
B *= (1.0 - 0.85 * Push) * DX.w;
B *= saturate((length(P - Cam) - 40.0) / 70.0);
return float3(1, 1, 1) * B * Disc;
)HLSL");

	// The point cloud under dust (scan points and the points made in its holes). C = point colour (bytes / 255, as the web
	// draws them), P = world position of the sprite (no offsets), Org = cloud origin + yaw (to the actor frame, cm).
	// Reveal atlas: the z slices of the dust grid side by side, R = cleared now, G = ever. RV0 = (grid min xyz, cell cm),
	// RV1 = (n xyz, tiles across), RV2 = (atlas w, h, -, -). EA = (review 0..1, time, preview 0..1, highlight made points 0..1),
	// EB = (dust far, dust lit gain, colour gain, edge glow), EL = (light xyz actor frame, light radius cm),
	// EH = (made points 0/1, visitor fade 0..1, dust stir cm, colour gamma).
	// EP = (radius under dust cm, bare cm, grain cm, extra glow at full interaction),
	// EG = (full interaction 0..1, saturation, contrast, warm/teal split), EX = (dream 0..1, share of shining points, their gain, scatter cm).
	// Three pieces are put together per use: this one (where is the dust off: M), the colours (Gc), and the use itself.
#if WITH_EDITOR
	static const TCHAR* GExhReveal = TEXT(R"HLSL(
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
float3 Wq = L;
)HLSL");
	// (GExhTouchLight goes in between)
	static const TCHAR* GExhRevealEnd = TEXT(R"HLSL(
float Rvm = max(max(lerp(Rv.x, Rv.y, saturate(EA.x)), Pre), saturate(Wl * 1.5));
float Thr = 0.16 + 0.6 * Grain;
float M = smoothstep(Thr - 0.08, Thr + 0.08, Rvm);
)HLSL");

	// Colours of what is bare. At full interaction: more saturated, more contrast, lights warm and shadows teal, as graded film.
	static const TCHAR* GExhGrade = TEXT(R"HLSL(
float Full = saturate(EG.x);
float3 Gc = max(C1, float3(0, 0, 0));
float Gl = dot(Gc, float3(0.2126, 0.7152, 0.0722));
Gc = max(lerp(float3(Gl, Gl, Gl), Gc, 1.0 + EG.y * (0.3 + 0.7 * Full)), float3(0, 0, 0));
Gc = 0.18 * pow(max(Gc, float3(0.00001, 0.00001, 0.00001)) / 0.18, 1.0 + EG.z * Full);
Gc *= 1.0 + 3.0 * Full * exp(-Gl * 14.0);
Gc *= lerp(float3(1, 1, 1), lerp(float3(0.6, 1.0, 1.3), float3(1.32, 1.0, 0.64), smoothstep(0.02, 0.42, Gl)), EG.w * Full);
)HLSL");

	// Points of a size in cm, whatever sprite the LiDAR renderer made (its size follows the octree), broken up into small square
	// grains: ragged edges that mix with the neighbours' and a brightness of their own (Gb). UVq = place on the sprite.
	static const TCHAR* GExhDisc = TEXT(R"HLSL(
float CmPerPx = length(ddx(P));
float CmPerUv = CmPerPx / max(length(ddx(UVq)), 0.000001);
float Gs = max(EP.z, CmPerPx * 1.3);
float2 Gi = floor((UVq - 0.5) * CmPerUv / Gs);
float Gh = frac(sin(dot(Gi, float2(12.9898, 78.233)) + Rnd * 91.7 + Rnd2 * 47.3) * 43758.5453);
float Gb = frac(Gh * 7.13 + Rnd2);
float Rr = length((Gi + 0.5) * Gs);
float Rad = max(lerp(EP.x, EP.y, M), 0.01) * (0.84 + 0.32 * Gh) * (1.0 - 0.08 * saturate(EG.x * EX.x) * M);
)HLSL");

	// The object in the hand (its box, FB.w = how much it is singled out): Foc = 1 on it, falling off around it.
	static const TCHAR* GExhFocus = TEXT(R"HLSL(
float3 Fq = max(abs(L - FB.xyz) - FH.xyz, float3(0, 0, 0));
float Foc = exp(-dot(Fq, Fq) / 260.0);
float Fw = saturate(FB.w);
)HLSL");

	static FString GExhPointsColour()
	{
		return FString() + GExhReveal + GExhTouchLight + GExhRevealEnd + GExhFocus + GExhDisc + TEXT(R"HLSL(
float Dl = length(L - EL.xyz) / max(1.0, EL.w);
float Lit = exp(-Dl * Dl * 2.2) * EH.y;
float Tw = 0.8 + 0.2 * sin(T * (0.5 + 1.3 * Rnd2) + Rnd * 40.0);
float Lum = saturate(dot(C0, float3(0.299, 0.587, 0.114)));
// shade of the face and edge the point lies on (its class: ExhFormClass)
float Cls = floor(Ca * 40.0 + 0.5) - 1.0;
bool bKnown = Cls > 0.5 && Cls < 31.5;
float Ed = bKnown ? saturate((Cls - 23.0) / 8.0) * EF.y : 0.0;
float Form = bKnown ? (Cls > 23.5 ? 0.75 : (Cls - 1.0) / 22.0) : 0.6;
Form = lerp(0.6, Form, EF.x);
float3 Dust = (lerp(0.78, 1.16, Gb) * (0.42 + 0.7 * sqrt(Lum)) * (0.12 + 1.45 * Form) * (EB.x * Tw + Lit * EB.y) + Ed * (0.6 + 0.4 * Gb) * (EB.x * 2.4 + Lit * EB.y)) * float3(1, 1, 1);
float3 C1 = pow(saturate(C0), max(EH.w, 0.3));
)HLSL") + GExhGrade + TEXT(R"HLSL(
float Hot = step(0.975, Gb) * (0.5 + 0.5 * sin(T * (1.2 + 3.0 * Rnd2) + Gh * 40.0));
float Fd = saturate(Full * EX.x);
float3 Lc = floor(L / 6.0);
float Ph = frac(Rnd * 13.71 + Rnd2 * 5.37 + sin(dot(Lc, float3(12.9898, 78.233, 37.719))) * 437.5453);
float3 Real = Gc * EB.z * (1.0 + 0.35 * Lit + EP.w * Full) * lerp(lerp(0.62, 1.42, Gb * Gb), 0.5 + 1.5 * pow(Gb, 4.0), Fd) * lerp(1.0, lerp(0.45 + 0.9 * Form, 0.18 + 1.6 * Form, Fd), EF.x);
Real = Real / (1.0 + lerp(0.35, 1.9, Fd) * dot(Real, float3(0.2126, 0.7152, 0.0722))) * (1.0 + 5.0 * Full * Hot * (1.0 - 0.75 * Fd));
float Dh = length(L - EL.xyz) / lerp(75.0, 80.0, Fd);   // darker away from the hand while it is there: the object stands out, the text stays readable
float Fall = max(exp(-Dh * Dh * 0.75), 0.62 * Foc * Fw), Flo = lerp(0.16, 0.07, Fd);
Real *= lerp(1.0, Flo + (1.0 - Flo) * Fall, Full * EH.y) * lerp(1.0, lerp(0.14, 1.0, Foc), Fw);
float Gm = max(Gc.r, max(Gc.g, Gc.b));
float Shine = step(1.0 - EX.y, Ph) * step(Rr, 0.5) * (0.55 + 0.45 * sin(T * (0.6 + 1.6 * Rnd2) + Rnd * 50.0));
Real += lerp(Gc / (Gm + 0.02), float3(1, 1, 1), 0.12) * (0.12 + 0.88 * saturate(Gm * 1.6)) * EX.z * lerp(1.0, 0.35, Foc * Fw) * Shine * Fd * lerp(1.0, 0.3 + 0.7 * Fall, EH.y);
Real += lerp(Gc / (Gm + 0.02), float3(1, 1, 1), 0.4) * (0.22 + 0.5 * saturate(Gm * 1.5)) * Ed * (0.5 + 2.3 * Fd) * lerp(1.0, 0.25 + 0.75 * Fall, Full * EH.y) * lerp(1.0, lerp(0.12, 1.0, Foc), Fw);   // edges glow in the object's colour
Real += lerp(Gc / (Gm + 0.02), float3(1, 1, 1), 0.4) * 0.16 * Form * (0.5 + Gb) * Foc * Fw * Fall;   // what is black in the scan still shows its faces
Real += float3(0.002, 0.008, 0.011) * Fd;
Dust *= 1.0 - lerp(0.7, 0.82 - 0.4 * Foc, Fw) * Fd * (1.0 - saturate(EA.x));
float Edge = M * (1.0 - M) * 4.0 * step(0.02, Rvm) * (1.0 - Pre);
float3 Col = lerp(Dust, Real, M) + lerp(float3(1, 1, 1), Gc * 3.0, 0.7 * Full) * Edge * EB.w * (0.5 + 0.5 * Lit);
// the light of a touch, in the colours it falls on; its front almost white
float3 Wt = Gc / (Gm + 0.02);
Col += (lerp(Wt, float3(1, 1, 1), 0.25) * (0.1 + 0.9 * sqrt(saturate(Gm))) * Wl * 0.6 + lerp(Wt, float3(1, 1, 1), 0.5) * (0.3 + 0.7 * sqrt(saturate(Gm))) * Wc * 1.7)
	* (0.3 + 1.1 * Gb * Gb) * (0.35 + 0.9 * Form + 1.2 * Ed) * WP.w;
Col = lerp(Col, float3(1, 1, 1) * (0.3 + 0.7 * max(M, 0.3)), saturate(EA.w) * EH.x * 0.7);
return max(Col, float3(0, 0, 0));
)HLSL");
	}

	// The same without the grain of the dust line: enough for the size of a point (the mask runs for every layer of points).
	static FString GExhRevealLite()
	{
		FString S = GExhReveal;
		const int32 A = S.Find(TEXT("float Grain = 0;")), B = S.Find(TEXT("float Pre = saturate(EA.z);"));
		check(A > 0 && B > A);
		return S.Left(A) + TEXT("float Grain = 0.5;\n") + S.Mid(B) + GExhTouchLight + GExhRevealEnd;
	}

	static FString GExhPointsMask()
	{
		return GExhRevealLite() + GExhDisc + TEXT(R"HLSL(
float In = Rr < Rad ? 1.0 : 0.0;
return float3(In, In, In);
)HLSL");
	}

	static FString GExhPointsStir()
	{
		return FString() + GExhReveal + GExhTouchLight + GExhRevealEnd + TEXT(R"HLSL(
float Td = T * 0.35 + Rnd * 6.2832;
float3 Off = float3(sin(Td * 1.3 + Rnd2 * 9.0), cos(Td * 1.1 + Rnd * 7.0), sin(Td * 0.8 + Rnd2 * 3.0)) * EH.z * (1.0 - M);
float Fs = saturate(EG.x * EX.x) * M;
float Hs = frac(Rnd * 5.31 + Rnd2 * 7.13);
float3 Fl = float3(sin(L.y * 0.045 + T * 0.31) + sin(L.z * 0.11 + T * 0.23), sin(L.z * 0.05 + T * 0.27 + 1.7) + sin(L.x * 0.09 - T * 0.19), sin(L.x * 0.04 - T * 0.21 + 3.1) + 0.8);
Off += Fl * 0.6 * EX.w * pow(Hs, 9.0) * Fs;
return float3(cy * Off.x - sy * Off.y, sy * Off.x + cy * Off.y, Off.z);
)HLSL");
	}

	// Bits: small squares in the colours of the bare points that come loose from them and drift off while the interaction is
	// at its fullest. One point each (four corners share it): P = its place on the scan, N = away from the surface,
	// UVc = corner (-1..1), Sd = (seed, 1 = one of the few large ones), Cam = camera, BB = (amount 0..1, height cm, size, gain).
	static FString GExhBitsOffset()
	{
		return FString() + GExhReveal + GExhTouchLight + GExhRevealEnd + GExhFocus + TEXT(R"HLSL(
float Seed = Sd.x;
float r1 = frac(Seed * 157.31), r2 = frac(Seed * 91.7 + 0.37), r3 = frac(Seed * 33.17 + 0.71);
float Life = T * lerp(0.05, 0.12, r1) + r2 * 7.0;
float Ph = frac(Life), Cy = floor(Life);
float h1 = frac(sin(Cy * 12.9898 + Seed * 78.233) * 43758.5453);
float h2 = frac(sin(Cy * 39.346 + Seed * 11.135) * 24634.6345);
float h3 = frac(sin(Cy * 73.156 + Seed * 52.235) * 13758.5453);
float h4 = frac(sin(Cy * 27.619 + Seed * 95.121) * 34761.3221);
float Rise = (1.0 - (1.0 - Ph) * (1.0 - Ph)) * lerp(1.5, BB.y, Sd.y > 0.5 ? h1 : h1 * h1 * h1);
float3 Off = normalize(N + float3(h2 - 0.5, h3 - 0.5, h4 - 0.4) * 1.5 + float3(0, 0, 0.001)) * Rise;
Off += float3(sin(Ph * 4.0 + h2 * 6.28), cos(Ph * 3.3 + h3 * 6.28), sin(Ph * 2.7 + h4 * 6.28)) * Rise * 0.2 + float3(0, 0, 1) * Ph * Rise * 0.25;
if (Sd.y > 1.5)
	Off = (Cam - P) * lerp(0.12, 0.55, r1) + (float3(h1, h2, h3) - 0.5) * 80.0 + float3(sin(T * 0.13 + r2 * 9.0), cos(T * 0.11 + r3 * 9.0), sin(T * 0.09 + r1 * 9.0)) * 12.0;
float Size = BB.z * (Sd.y > 1.5 ? lerp(0.6, 2.4, r3 * r3) : Sd.y > 0.5 ? lerp(0.55, 2.6, r3 * r3 * r3) : lerp(0.14, 0.45, r3 * r3));
Size *= smoothstep(0.0, 0.12, Ph) * (1.0 - smoothstep(0.7, 1.0, Ph));
Size *= smoothstep(0.35, 0.85, Rvm) * saturate((BB.x * 1.2 - frac(Seed * 7.77)) * 5.0);
float3 Ctr = P + Off;
float3 V = Ctr - Cam; float Dc = max(length(V), 0.01); V /= Dc;
Size *= smoothstep(25.0, 60.0, Dc);
// nothing large in front of the object in the hand: only what drifts beside it
float3 Fm = Org.xyz + float3(cy * FB.x - sy * FB.y, sy * FB.x + cy * FB.y, FB.z);
float3 Fv = normalize(Fm - Cam + float3(0, 0, 0.001));
float Side = length((Ctr - Cam) - Fv * dot(Ctr - Cam, Fv)) / max(1.0, dot(Ctr - Cam, Fv)) * length(Fm - Cam) / clamp(length(FH.xyz) * 0.75, 20.0, 45.0);
Size *= lerp(1.0, Sd.y > 0.5 ? smoothstep(0.75, 1.15, Side) : lerp(0.5, 1.0, smoothstep(0.6, 1.1, Side)), Fw);
float3 Rt = cross(float3(0, 0, 1), V);
Rt = length(Rt) < 0.001 ? float3(1, 0, 0) : normalize(Rt);
float3 Up = cross(V, Rt);
return Off + (Rt * UVc.x + Up * UVc.y) * Size;
)HLSL");
	}

	static FString GExhBitsColour()
	{
		return FString() + TEXT(R"HLSL(
float Seed = Sd.x;
float3 C1 = pow(saturate(C.rgb), 2.2);
)HLSL") + GExhGrade + TEXT(R"HLSL(
float b = frac(Seed * 51.3);
float Gain = Sd.y > 1.5 ? lerp(0.5, 2.2, b * b) : b > 0.7 ? 2.6 : 0.8;
return Gc * BB.w * Gain * (0.8 + 0.2 * sin(EA.y * (1.0 + 2.0 * b) + Seed * 60.0));
)HLSL");
	}

	static const TCHAR* GExhBitsMask = TEXT(R"HLSL(
float2 q = max(abs(UVc) - 0.72, 0.0);
float In = length(q) < 0.28 ? 1.0 : 0.0;
return float3(In, In, In);
)HLSL");

	// Eye-dome lighting (as point cloud viewers draw depth): a pixel gets darker the more its neighbours stand in front of it,
	// so edges and folds of the scan read as shapes. ED = (strength, radius px at 1080 lines, 0..1, -).
	static const TCHAR* GExhDepthShade = TEXT(R"HLSL(
float d0 = Dep.r;
if (d0 > 60000.0) return Col.rgb;
float2 uv = GetDefaultSceneTextureUV(Parameters, 1);
float2 px = View.BufferSizeAndInvSize.zw * ED.y * max(1.0, View.ViewSizeAndInvSize.y / 1080.0);
float l0 = log2(max(d0, 1.0)); float s = 0.0;
for (int i = 0; i < 8; i++)
{
	float a = i * 0.785398 + 0.39;
	float2 dir = float2(cos(a), sin(a)) * px;
	float d1 = SceneTextureLookup(ClampSceneTextureUV(uv + dir, 1), 1, false).r;
	float d2 = SceneTextureLookup(ClampSceneTextureUV(uv + dir * 3.0, 1), 1, false).r;
	float e1 = max(0.0, l0 - log2(max(d1, 1.0))), e2 = max(0.0, l0 - log2(max(d2, 1.0)));
	s += min(e1, 0.015) * (1.0 - ED.w * smoothstep(0.02, 0.05, e1)) + min(e2, 0.015) * (1.0 - ED.w * smoothstep(0.02, 0.05, e2));
}
return Col.rgb * lerp(1.0, exp(-ED.x * s / 16.0), ED.z);
)HLSL");
#endif

	const TCHAR* ExhSurfaceMaterialPath() { return TEXT("/Game/PhoneTwinRuntime/M_PhoneTwinExhSurface.M_PhoneTwinExhSurface"); }
	const TCHAR* ExhDustMaterialPath() { return TEXT("/Game/PhoneTwinRuntime/M_PhoneTwinExhDust.M_PhoneTwinExhDust"); }
	const TCHAR* ExhPointsMaterialPath() { return TEXT("/Game/PhoneTwinRuntime/M_PhoneTwinExhPoints.M_PhoneTwinExhPoints"); }
	const TCHAR* ExhBitsMaterialPath() { return TEXT("/Game/PhoneTwinRuntime/M_PhoneTwinExhBits.M_PhoneTwinExhBits"); }
	const TCHAR* ExhShadeMaterialPath() { return TEXT("/Game/PhoneTwinRuntime/M_PhoneTwinExhShade.M_PhoneTwinExhShade"); }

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
			UMaterialExpression* Red(UMaterialExpression* E)
			{
				auto* Mk = New<UMaterialExpressionComponentMask>(); Mk->R = true; Mk->G = Mk->B = Mk->A = false;
				Mk->Input.Connect(0, E);
				return Mk;
			}
			UMaterialExpression* RevealTexture()
			{
				auto* T = New<UMaterialExpressionTextureObjectParameter>();
				T->ParameterName = TEXT("PT_Reveal");
				T->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
				T->SamplerType = SAMPLERTYPE_LinearColor;
				return T;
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
			{ TEXT("W0"), G.Vec4(TEXT("PT_W0"), FLinearColor(0, 0, 0, -1)), 0 }, { TEXT("W1"), G.Vec4(TEXT("PT_W1"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("W2"), G.Vec4(TEXT("PT_W2"), FLinearColor(0, 0, 0, -1)), 0 }, { TEXT("W3"), G.Vec4(TEXT("PT_W3"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("WA"), G.Vec4(TEXT("PT_WA"), FLinearColor(0, 0, 0, 0)), 0 }, { TEXT("WP"), G.Vec4(TEXT("PT_WP"), FLinearColor(260, 12, 5, 1)), 0 },
			{ TEXT("DT"), G.Vec4(TEXT("PT_DT"), FLinearColor(0, .45f, .05f, 1.2f)), 0 }, { TEXT("DX"), G.Vec4(TEXT("PT_DX"), FLinearColor(40, 1, 0, 1)), 0 } };
		UMaterialEditorOnlyData* Ed = M->GetEditorOnlyData();
		Ed->EmissiveColor.Connect(0, G.Custom(*(FString(GExhDustCode) + GExhTouchLight + GExhDustEnd), TEXT("PhoneTwinMoteColour"), In, 0));
		Ed->WorldPositionOffset.Connect(0, G.Custom(*(FString(GExhDustCode) + GExhTouchLight + GExhDustEnd), TEXT("PhoneTwinMoteOffset"), In, 1));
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
		const TArray<FGraph::FIn> In = { { TEXT("C"), VC, 0 }, { TEXT("P"), WP, 0 }, { TEXT("UVq"), G.Tex(0), 0 },
			{ TEXT("W0"), G.Vec4(TEXT("PT_W0"), FLinearColor(0, 0, 0, -1)), 0 }, { TEXT("W1"), G.Vec4(TEXT("PT_W1"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("W2"), G.Vec4(TEXT("PT_W2"), FLinearColor(0, 0, 0, -1)), 0 }, { TEXT("W3"), G.Vec4(TEXT("PT_W3"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("WA"), G.Vec4(TEXT("PT_WA"), FLinearColor(0, 0, 0, 0)), 0 }, { TEXT("WP"), G.Vec4(TEXT("PT_WP"), FLinearColor(260, 12, 5, 1)), 0 },
			{ TEXT("Org"), G.Vec4(TEXT("PT_Org"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("FB"), G.Vec4(TEXT("PT_FB"), FLinearColor(0, 0, 0, 0)), 0 }, { TEXT("FH"), G.Vec4(TEXT("PT_FH"), FLinearColor(50, 50, 50, 0)), 0 },
			{ TEXT("RV0"), G.Vec4(TEXT("PT_RV0"), FLinearColor(0, 0, 0, 4)), 0 },
			{ TEXT("RV1"), G.Vec4(TEXT("PT_RV1"), FLinearColor(1, 1, 1, 1)), 0 },
			{ TEXT("RV2"), G.Vec4(TEXT("PT_RV2"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("Rev"), G.RevealTexture(), 0 },
			{ TEXT("EA"), G.Vec4(TEXT("PT_EA"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("EB"), G.Vec4(TEXT("PT_EB"), FLinearColor(.06f, .6f, 1.1f, .6f)), 0 },
			{ TEXT("EL"), G.Vec4(TEXT("PT_EL"), FLinearColor(0, 0, -1e5f, 170)), 0 },
			{ TEXT("EH"), G.Vec4(TEXT("PT_EH"), FLinearColor(0, 0, .3f, 1)), 0 },
			{ TEXT("EP"), G.Vec4(TEXT("PT_EP"), FLinearColor(.8f, 1.1f, .3f, 1)), 0 },
			{ TEXT("EG"), G.Vec4(TEXT("PT_EG"), FLinearColor(0, .5f, .25f, .5f)), 0 },
			{ TEXT("EX"), G.Vec4(TEXT("PT_EX"), FLinearColor(1, .02f, 12, 12)), 0 },
			{ TEXT("Ca"), VC, 4 }, { TEXT("EF"), G.Vec4(TEXT("PT_EF"), FLinearColor(1, 1, 0, 0)), 0 } };
		UMaterialEditorOnlyData* Ed = M->GetEditorOnlyData();
		Ed->EmissiveColor.Connect(0, G.Custom(*GExhPointsColour(), TEXT("PhoneTwinDustPoints"), In, 0));
		Ed->WorldPositionOffset.Connect(0, G.Custom(*GExhPointsStir(), TEXT("PhoneTwinDustStir"), In, 1));
		Ed->OpacityMask.Connect(0, G.Red(G.Custom(*GExhPointsMask(), TEXT("PhoneTwinDustDisc"), In, 2)));
		M->PreEditChange(nullptr);
		M->PostEditChange();
		return M;
	}

	UMaterial* BuildExhBitsMaterial(UObject* Outer, FName Name, EObjectFlags Flags)
	{
		// opaque (masked), so the camera's focus blur turns the ones in front of and behind the object into soft squares
		UMaterial* M = NewObject<UMaterial>(Outer, Name, Flags);
		M->MaterialDomain = MD_Surface;
		M->SetShadingModel(MSM_Unlit);
		M->BlendMode = BLEND_Masked;
		M->OpacityMaskClipValue = .5f;
		M->TwoSided = true;
		FGraph G{ M };
		auto* WP = G.New<UMaterialExpressionWorldPosition>();
		WP->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
		const TArray<FGraph::FIn> In = { { TEXT("C"), G.New<UMaterialExpressionVertexColor>(), 0 }, { TEXT("P"), WP, 0 },
			{ TEXT("UVc"), G.Tex(0), 0 }, { TEXT("Sd"), G.Tex(1), 0 },
			{ TEXT("N"), G.New<UMaterialExpressionVertexNormalWS>(), 0 }, { TEXT("Cam"), G.New<UMaterialExpressionCameraPositionWS>(), 0 },
			{ TEXT("W0"), G.Vec4(TEXT("PT_W0"), FLinearColor(0, 0, 0, -1)), 0 }, { TEXT("W1"), G.Vec4(TEXT("PT_W1"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("W2"), G.Vec4(TEXT("PT_W2"), FLinearColor(0, 0, 0, -1)), 0 }, { TEXT("W3"), G.Vec4(TEXT("PT_W3"), FLinearColor(0, 0, 0, -1)), 0 },
			{ TEXT("WA"), G.Vec4(TEXT("PT_WA"), FLinearColor(0, 0, 0, 0)), 0 }, { TEXT("WP"), G.Vec4(TEXT("PT_WP"), FLinearColor(260, 12, 5, 1)), 0 },
			{ TEXT("Org"), G.Vec4(TEXT("PT_Org"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("FB"), G.Vec4(TEXT("PT_FB"), FLinearColor(0, 0, 0, 0)), 0 }, { TEXT("FH"), G.Vec4(TEXT("PT_FH"), FLinearColor(50, 50, 50, 0)), 0 },
			{ TEXT("RV0"), G.Vec4(TEXT("PT_RV0"), FLinearColor(0, 0, 0, 4)), 0 },
			{ TEXT("RV1"), G.Vec4(TEXT("PT_RV1"), FLinearColor(1, 1, 1, 1)), 0 },
			{ TEXT("RV2"), G.Vec4(TEXT("PT_RV2"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("Rev"), G.RevealTexture(), 0 },
			{ TEXT("EA"), G.Vec4(TEXT("PT_EA"), FLinearColor(0, 0, 0, 0)), 0 },
			{ TEXT("EG"), G.Vec4(TEXT("PT_EG"), FLinearColor(0, .5f, .25f, .5f)), 0 },
			{ TEXT("BB"), G.Vec4(TEXT("PT_BB"), FLinearColor(0, 50, 1, 1.5f)), 0 } };
		UMaterialEditorOnlyData* Ed = M->GetEditorOnlyData();
		Ed->EmissiveColor.Connect(0, G.Custom(*GExhBitsColour(), TEXT("PhoneTwinBitColour"), In, 0));
		Ed->WorldPositionOffset.Connect(0, G.Custom(*GExhBitsOffset(), TEXT("PhoneTwinBitOffset"), In, 1));
		Ed->OpacityMask.Connect(0, G.Red(G.Custom(GExhBitsMask, TEXT("PhoneTwinBitSquare"), In, 2)));
		M->PreEditChange(nullptr);
		M->PostEditChange();
		return M;
	}

	UMaterial* BuildExhShadeMaterial(UObject* Outer, FName Name, EObjectFlags Flags)
	{
		UMaterial* M = NewObject<UMaterial>(Outer, Name, Flags);
		M->MaterialDomain = MD_PostProcess;
		M->SetShadingModel(MSM_Unlit);
		M->BlendableLocation = BL_SceneColorBeforeDOF;
		FGraph G{ M };
		auto* Sc = G.New<UMaterialExpressionSceneTexture>(); Sc->SceneTextureId = PPI_PostProcessInput0;
		auto* Dp = G.New<UMaterialExpressionSceneTexture>(); Dp->SceneTextureId = PPI_SceneDepth;
		const TArray<FGraph::FIn> In = { { TEXT("Col"), Sc, 0 }, { TEXT("Dep"), Dp, 0 }, { TEXT("ED"), G.Vec4(TEXT("PT_ED"), FLinearColor(90, 1.5f, 1, 0)), 0 } };
		M->GetEditorOnlyData()->EmissiveColor.Connect(0, G.Custom(GExhDepthShade, TEXT("PhoneTwinDepthShade"), In, 0));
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
#if WITH_EDITOR
		// -PhoneTwinFreshMaterials: built from this code instead of the saved asset (trying out a change before PhoneTwin.SaveMaterial)
		const bool bFresh = FParse::Param(FCommandLine::Get(), TEXT("PhoneTwinFreshMaterials"));
#else
		const bool bFresh = false;
#endif
		UMaterialInterface* M = bFresh ? nullptr : LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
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

	UMaterialInterface* GetExhBitsMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached; static bool bTried = false;
#if WITH_EDITOR
		return GetSavedOrBuilt(ExhBitsMaterialPath(), &BuildExhBitsMaterial, TEXT("M_PhoneTwinExhBits_Transient"), Cached, bTried);
#else
		return GetSavedOrBuilt(ExhBitsMaterialPath(), nullptr, nullptr, Cached, bTried);
#endif
	}

	UMaterialInterface* GetExhShadeMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached; static bool bTried = false;
#if WITH_EDITOR
		return GetSavedOrBuilt(ExhShadeMaterialPath(), &BuildExhShadeMaterial, TEXT("M_PhoneTwinExhShade_Transient"), Cached, bTried);
#else
		return GetSavedOrBuilt(ExhShadeMaterialPath(), nullptr, nullptr, Cached, bTried);
#endif
	}
}
