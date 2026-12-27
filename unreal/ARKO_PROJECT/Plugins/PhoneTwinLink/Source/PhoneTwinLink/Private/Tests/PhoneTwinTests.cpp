#include "Algo/Sort.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "PhoneTwinCore.h"
#include "PhoneTwinCloud.h"
#include "PhoneTwinCalmSound.h"
#include "PhoneTwinExhibition.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "RHIGlobals.h"
#include "UObject/Package.h"
#include "Misc/App.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace PhoneTwin;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinPlyTest, "PhoneTwin.Ply", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinPlyTest::RunTest(const FString&)
{
	const FString Path = FPaths::ProjectSavedDir() / TEXT("PhoneTwinTest.ply");
	TArray<FVector3f> S = { {0, 0, 0}, {1.5f, -2.25f, 3.f}, {-0.125f, 4.f, 0.5f} };
	TArray<FColor> C = { FColor(255, 0, 0), FColor(0, 255, 0), FColor(1, 2, 3) };
	TestTrue(TEXT("save"), SavePly(Path, S, C));
	TArray<FVector3f> S2; TArray<FColor> C2; FString Err;
	TestTrue(TEXT("load binary"), LoadPly(Path, S2, C2, Err));
	TestEqual(TEXT("count"), S2.Num(), 3);
	if (S2.Num() == 3) { TestEqual(TEXT("xyz"), S2[1], S[1]); TestEqual(TEXT("rgb"), C2[2], C[2]); }

	const FString Ascii = FPaths::ProjectSavedDir() / TEXT("PhoneTwinTestAscii.ply");
	FFileHelper::SaveStringToFile(TEXT("ply\nformat ascii 1.0\nelement vertex 2\nproperty double x\nproperty double y\nproperty double z\nproperty float red\nproperty float green\nproperty float blue\nelement face 0\nproperty list uchar int vertex_indices\nend_header\n1 2 3 1 0 0\n-1 -2 -3 0 0.5 1\n"), *Ascii);
	TestTrue(TEXT("load ascii"), LoadPly(Ascii, S2, C2, Err));
	if (S2.Num() == 2) { TestEqual(TEXT("ascii xyz"), S2[1], FVector3f(-1, -2, -3)); TestEqual(TEXT("float colour"), (int32)C2[1].G, 127); }
	TestFalse(TEXT("reject missing"), LoadPly(FPaths::ProjectSavedDir() / TEXT("does_not_exist.ply"), S2, C2, Err));
	IFileManager::Get().Delete(*Path); IFileManager::Get().Delete(*Ascii);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinFrameTest, "PhoneTwin.Frames", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinFrameTest::RunTest(const FString&)
{
	// S: Y up. A on the floor at (1, 0, 2), B 3 m away along S -z.
	FScanMeta M; M.bHasAB = true; M.A = FVector3f(1, 0, 2); M.B = FVector3f(1, 0, -1);
	const FScanFrame F = FScanFrame::FromMeta(M);
	TestTrue(TEXT("aligned"), F.bAligned);
	TestTrue(TEXT("A -> origin"), F.Point(M.A).Equals(FVector::ZeroVector, 1e-3));
	TestTrue(TEXT("B -> +X 300cm"), F.Point(M.B).Equals(FVector(300, 0, 0), 1e-3));
	TestTrue(TEXT("up stays up"), F.Point(FVector3f(1, 1.5f, 2)).Equals(FVector(0, 0, 150), 1e-3));
	// Heading -z in S (right-handed, Y up), "left" is -x. It must land on Unreal -Y, like the ESP32 room frame's +Y.
	TestTrue(TEXT("left is -Y"), F.Point(FVector3f(0, 0, 2)).Equals(FVector(0, -100, 0), 1e-3));
	TestTrue(TEXT("room left is -Y"), RoomToUnreal(0, 1, 0).Equals(FVector(0, -100, 0)));
	TestTrue(TEXT("dir"), F.Dir(FVector3f(0, 0, -1)).Equals(FVector(1, 0, 0), 1e-6));
	TestEqual(TEXT("room yaw ccw -> unreal yaw"), RoomRotToUnreal(90, 0, 0).Yaw, -90.0);
	FScanMeta None; TestFalse(TEXT("no AB"), FScanFrame::FromMeta(None).bAligned);
	TestTrue(TEXT("raw mapping"), FScanFrame().Point(FVector3f(1, 2, 3)).Equals(FVector(100, 300, 200)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinGridTest, "PhoneTwin.Grid", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinGridTest::RunTest(const FString&)
{
	TArray<FVector> P;
	for (int32 x = 0; x < 200; x++) for (int32 y = 0; y < 200; y++) P.Add(FVector(x, y, 0));        // floor 2x2 m, 1 cm spacing
	for (int32 y = 0; y < 200; y++) for (int32 z = 0; z < 200; z++) P.Add(FVector(150, y, z));      // wall at x = 150
	FPointGrid G; G.Build(P, 3.0);
	TestTrue(TEXT("dedup"), G.Num() < P.Num());
	FVector Hit;
	const double D = G.Nearest(FVector(130, 100, 100), 30, 10, Hit);
	TestTrue(TEXT("wall distance ~20cm"), FMath::Abs(D - 20) < 2.5);
	TestTrue(TEXT("hit on wall"), FMath::Abs(Hit.X - 150) < 1e-3);
	TestTrue(TEXT("out of range"), G.Nearest(FVector(50, 100, 100), 30, 10, Hit) > 1e6);
	TestTrue(TEXT("floor ignored"), G.Nearest(FVector(50, 100, 5), 30, 10, Hit) > 1e6);
	TestTrue(TEXT("floor counted"), G.Nearest(FVector(50, 100, 5), 30, -1, Hit) < 6);
	TestTrue(TEXT("long range"), FMath::Abs(G.Nearest(FVector(50, 100, 100), 150, 10, Hit) - 100) < 2.5);
	TestTrue(TEXT("floor estimate"), FMath::Abs(EstimateFloorZ(P)) < 2.5);
	TestEqual(TEXT("intensity far"), Intensity(30, 30, 3), 0.f);
	TestEqual(TEXT("intensity contact"), Intensity(2, 30, 3), 1.f);
	TestTrue(TEXT("intensity mid"), FMath::Abs(Intensity(16.5, 30, 3) - .5f) < 1e-3);
	// shapes: felt from far, rising ever faster (same numbers in Collisions.java and collision_core.js)
	TestEqual(TEXT("object out of range"), ObjectIntensity(120, 120, 3), 0.f);
	TestEqual(TEXT("object contact"), ObjectIntensity(2, 120, 3), 1.f);
	TestTrue(TEXT("clear at once at the edge"), ObjectIntensity(119.9, 120, 3) > .549f);
	TestTrue(TEXT("object mid (t=.5)"), FMath::Abs(ObjectIntensity(61.5, 120, 3) - .775f) < 1e-4);
	TestEqual(TEXT("nothing a little farther than the hand band"), ObjectIntensity(8.5, 8, 4), 0.f);
	TestEqual(TEXT("steady"), HapticShape(EHaptic::Steady, .7), 1.f);
	TestTrue(TEXT("tick has gaps"), HapticShape(EHaptic::Tick, .1) == 1.f && HapticShape(EHaptic::Tick, .6) == 0.f);
	TestTrue(TEXT("pulse quickens"), HapticRate(EHaptic::Pulse, 1) > HapticRate(EHaptic::Pulse, 0));
	TestTrue(TEXT("names"), HapticFromName(TEXT("heartbeat")) == EHaptic::Heartbeat && HapticFromName(TEXT("?")) == EHaptic::Steady);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinPacketTest, "PhoneTwin.Packets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinPacketTest::RunTest(const FString&)
{
	FPhonePose P;
	TestTrue(TEXT("PTP1"), ParsePTP(TEXT("PTP1,42,1,0.5,1.2,-3,0,0,-1,0,1,0,phone_scan_20261011_1530\n"), P));
	TestEqual(TEXT("seq"), P.Seq, 42u); TestTrue(TEXT("valid"), P.bValid);
	TestEqual(TEXT("pos"), P.P, FVector3f(.5f, 1.2f, -3)); TestEqual(TEXT("scan"), P.ScanId, FString(TEXT("phone_scan_20261011_1530")));
	TestTrue(TEXT("old PTP1: walk follows valid"), P.bWalk);
	TestTrue(TEXT("PTP1 walk=0"), ParsePTP(TEXT("PTP1,43,1,0,0,0,0,0,-1,0,1,0,s,0"), P) && P.bValid && !P.bWalk);
	TestTrue(TEXT("PTP1 walk=1"), ParsePTP(TEXT("PTP1,44,1,0,0,0,0,0,-1,0,1,0,s,1"), P) && P.bWalk);
	TestFalse(TEXT("short PTP1"), ParsePTP(TEXT("PTP1,1,1,0,0"), P));
	{
		FString Id; FVector3f MA, MB;
		TestTrue(TEXT("PTM1"), ParsePTM(TEXT("PTM1,phone_scan_1,0.1000,-1.2000,0.3000,1.1000,-1.2000,0.3000\n"), Id, MA, MB));
		TestEqual(TEXT("PTM1 id"), Id, FString(TEXT("phone_scan_1")));
		TestTrue(TEXT("PTM1 A/B"), MA.Equals(FVector3f(.1f, -1.2f, .3f), 1e-4f) && MB.Equals(FVector3f(1.1f, -1.2f, .3f), 1e-4f));
		TestFalse(TEXT("PTM1 A=B rejected"), ParsePTM(TEXT("PTM1,s,0,0,0,0,0,0"), Id, MA, MB));
		TestFalse(TEXT("short PTM1"), ParsePTM(TEXT("PTM1,s,0,0"), Id, MA, MB));
	}
	FEspPose E;
	TestTrue(TEXT("PTE1"), ParsePTE(TEXT("PTE1,7,1,1.25,-0.5,1.1,90,-10,5"), E));
	TestEqual(TEXT("esp yaw"), E.Yaw, 90.0); TestEqual(TEXT("esp y"), E.Y, -0.5);
	TestFalse(TEXT("other tag"), ParsePTE(TEXT("PTH1,7,1,1,1,1,1,1,1"), E));
	TestEqual(TEXT("PTH1"), MakePTH(9, true, .5f, false, 0, 12.34), FString(TEXT("PTH1,9,1,128,0,0,123\n")));
	TestEqual(TEXT("PTH1 out of range"), MakePTH(10, true, 0, false, -1, 1e9), FString(TEXT("PTH1,10,1,0,0,-1,-1\n")));
	TestEqual(TEXT("PTH1 invalid"), MakePTH(11, false, 1, true, 3, 5), FString(TEXT("PTH1,11,0,255,1,3,-1\n")));
	TestEqual(TEXT("PTU1"), MakePTU(12, true, TEXT("esp32"), FVector(1.5, -0.25, 1.2), 90, 3, 12.34, .5f), FString(TEXT("PTU1,12,1,esp32,1.500,-0.250,1.200,90.0,3,123,128\n")));
	TestEqual(TEXT("PTU1 out of range"), MakePTU(13, true, TEXT("phone"), FVector::ZeroVector, 0, -1, -1, 0), FString(TEXT("PTU1,13,1,phone,0.000,0.000,0.000,0.0,-1,-1,0\n")));
	TestEqual(TEXT("PTU1 with scan"), MakePTU(14, true, TEXT("phone"), FVector::ZeroVector, 0, -1, -1, 0, TEXT("phone_scan_1,x")), FString(TEXT("PTU1,14,1,phone,0.000,0.000,0.000,0.0,-1,-1,0,phone_scan_1_x\n")));

	// OSC: "/a" + ",ifs" + int 1 + float 1.0 + "hi" — every part padded to 4 bytes, big-endian numbers
	const TArray<uint8> Osc = FOscMessage(TEXT("/a")).Int(1).Float(1.f).Str(TEXT("hi")).Encode();
	const uint8 Want[] = { '/', 'a', 0, 0, ',', 'i', 'f', 's', 0, 0, 0, 0, 0, 0, 0, 1, 0x3f, 0x80, 0, 0, 'h', 'i', 0, 0 };
	TestEqual(TEXT("osc size"), Osc.Num(), (int32)sizeof(Want));
	TestTrue(TEXT("osc bytes"), Osc.Num() == sizeof(Want) && FMemory::Memcmp(Osc.GetData(), Want, sizeof(Want)) == 0);
	TestEqual(TEXT("osc 4-byte string gets 4 zeros"), FOscMessage(TEXT("/abc")).Encode().Num(), 8 + 4);

	// OSC in (UWB tag from the Pi): our own encoder round-trips, bundles unpack, bad data is refused
	TArray<FOscIn> In;
	const TArray<uint8> Pos = FOscMessage(TEXT("/tag/position")).Float(120.5f).Float(-40.f).Float(100.f).Encode();
	TestTrue(TEXT("osc parse"), ParseOscPacket(Pos.GetData(), Pos.Num(), In) && In.Num() == 1);
	if (In.Num() == 1) { TestEqual(TEXT("osc address"), In[0].Address, FString(TEXT("/tag/position"))); TestEqual(TEXT("osc nums"), In[0].Num.Num(), 3);
		if (In[0].Num.Num() == 3) TestEqual(TEXT("osc x"), In[0].Num[0], 120.5); }
	const TArray<uint8> Q = FOscMessage(TEXT("/tag/quality")).Float(.05f).Int(4).Str(TEXT("ok")).Int(1).Encode();
	TArray<uint8> Bundle; Bundle.Append((const uint8*)"#bundle\0", 8); Bundle.AddZeroed(8);
	for (const TArray<uint8>* Part : { &Pos, &Q }) { const int32 N = Part->Num(); Bundle.Add(N >> 24); Bundle.Add((N >> 16) & 255); Bundle.Add((N >> 8) & 255); Bundle.Add(N & 255); Bundle.Append(*Part); }
	In.Reset();
	TestTrue(TEXT("osc bundle"), ParseOscPacket(Bundle.GetData(), Bundle.Num(), In) && In.Num() == 2);
	if (In.Num() == 2) { TestEqual(TEXT("bundle nums"), In[1].Num.Num(), 3); TestEqual(TEXT("bundle str"), In[1].Str.Num(), 1); }
	In.Reset();
	TestFalse(TEXT("osc truncated"), ParseOscPacket(Pos.GetData(), Pos.Num() - 2, In));
	TestFalse(TEXT("osc not osc"), ParseOscPacket((const uint8*)"PTE1,1,1", 8, In));

	FScanMeta M;
	TestTrue(TEXT("meta"), ParseMeta(TEXT("{\"id\":\"s1\",\"a\":[0,0,0],\"b\":[2,0,0],\"objects\":[{\"id\":3,\"name\":\"사물 3\",\"c\":[1,1,1],\"r\":0.2}],\"ai\":[{\"label\":\"chair\",\"name\":\"의자\",\"c\":[0,0.4,1],\"r\":0.35}]}"), M));
	TestTrue(TEXT("meta ab"), M.bHasAB);
	TestEqual(TEXT("meta objects"), M.Objects.Num(), 2);
	if (M.Objects.Num() == 2) { TestEqual(TEXT("placed id"), M.Objects[0].Id, 3); TestEqual(TEXT("ai id"), M.Objects[1].Id, 100); TestEqual(TEXT("ai name"), M.Objects[1].Name, FString(TEXT("의자"))); }
	TestTrue(TEXT("meta null ab"), ParseMeta(TEXT("{\"id\":\"s2\",\"a\":null,\"b\":null}"), M) && !M.bHasAB);
	TArray<FScanEntry> L;
	TestTrue(TEXT("index"), ParseIndex(TEXT("{\"version\":1,\"scans\":[{\"id\":\"a\",\"points\":5},{\"id\":\"../evil\"}]}"), L));
	TestEqual(TEXT("index filters bad ids"), L.Num(), 1);
	if (L.Num() == 1) TestEqual(TEXT("default ply path"), L[0].Ply, FString(TEXT("scans/a.ply")));

	// Apeficiation gateway frame (corner origin) -> scan frame R with marks A, B
	FUwbMarks U; U.A = FVector(1, 1.5, 1); U.B = FVector(1, 2.5, 1.02); U.bValid = true;   // A->B points along the gateway's +Y
	TestTrue(TEXT("uwb A -> origin"), U.ToRoom(FVector(1, 1.5, 1.2)).Equals(FVector(0, 0, 1.2), 1e-9));
	TestTrue(TEXT("uwb B -> +X 1 m"), U.ToRoom(FVector(1, 2.5, 1.0)).Equals(FVector(1, 0, 1.0), 1e-9));
	TestTrue(TEXT("uwb left of A->B -> +Y"), U.ToRoom(FVector(0, 1.5, 1.0)).Equals(FVector(0, 1, 1.0), 1e-9));
	TestEqual(TEXT("uwb yaw along A->B = 0"), U.YawToRoom(90.0), 0.0, 1e-9);
	U.bMirror = true;
	TestTrue(TEXT("uwb mirror keeps A, B"), U.ToRoom(FVector(1, 2.5, 1.0)).Equals(FVector(1, 0, 1.0), 1e-9) && U.ToRoom(FVector(1, 1.5, 1.0)).Equals(FVector(0, 0, 1.0), 1e-9));
	TestTrue(TEXT("uwb mirror swaps sides"), U.ToRoom(FVector(0, 1.5, 1.0)).Equals(FVector(0, -1, 1.0), 1e-9));
	FUwbMarks None; TestTrue(TEXT("uwb no marks = as sent"), None.ToRoom(FVector(3, 2, 1)).Equals(FVector(3, 2, 1)));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinCalmTest, "PhoneTwin.CalmSound", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinCalmTest::RunTest(const FString&)
{
	// every AI label gets its own voice; unknown labels still get a pentatonic singing bowl
	TestTrue(TEXT("cup voice"), CalmVoiceFor(TEXT("cup")).Idea.Contains(TEXT("싱잉볼")));
	TestTrue(TEXT("keyboard rains"), CalmVoiceFor(TEXT("Keyboard")).Drops > 0);
	TestTrue(TEXT("unknown label"), CalmVoiceFor(TEXT("zebra")).PadHz > 0);
	TestNotEqual(TEXT("cup and book differ"), CalmVoiceFor(TEXT("cup")).BellHz, CalmVoiceFor(TEXT("book")).BellHz);

	FCalmSynth S; S.Init(CalmVoiceFor(TEXT("tv")), 48000);
	TArray<float> B; B.SetNumZeroed(4800);
	S.Render(B.GetData(), B.Num());
	TestTrue(TEXT("silent when far"), S.Peak() < 1e-4f);
	S.SetNear(1); for (int32 i = 0; i < 20; i++) S.Render(B.GetData(), B.Num());   // 2 s: the pad has glided in
	const float Pad = S.Peak();
	TestTrue(TEXT("pad sounds when near"), Pad > .03f);
	TestTrue(TEXT("pad stays soft"), Pad < .6f);
	S.SetNear(0); for (int32 i = 0; i < 80; i++) S.Render(B.GetData(), B.Num());
	TestTrue(TEXT("pad fades away"), S.Peak() < .01f);
	S.Touch(1); S.Render(B.GetData(), B.Num());
	TestTrue(TEXT("chime rings on touch"), S.Peak() > .03f);
	bool bFinite = true; for (float X : B) bFinite &= FMath::IsFinite(X) && FMath::Abs(X) <= 1.f;
	TestTrue(TEXT("no overload"), bFinite);
	for (int32 i = 0; i < 120; i++) S.Render(B.GetData(), B.Num());
	TestTrue(TEXT("chime decays"), S.Peak() < .01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinGlowTest, "PhoneTwin.Glow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinGlowTest::RunTest(const FString&)
{
	FGlowParams P;   // brightest within 120 cm, dim beyond 450 cm
	TestEqual(TEXT("bright at the audience"), GlowBrightness(P, 0), P.NearBrightness);
	TestEqual(TEXT("dim far away"), GlowBrightness(P, 1000), P.FarBrightness);
	const float Mid = GlowBrightness(P, 285);
	TestTrue(TEXT("fades in between"), Mid > P.FarBrightness && Mid < P.NearBrightness);
	P.Reveal = 0;
	TestEqual(TEXT("idle brightness without audience"), GlowBrightness(P, 0), P.IdleBrightness);
	P.Reveal = 1;

	TArray<FLidarPointCloudPoint> Base, Out;
	for (int32 i = 0; i < 2000; i++) Base.Emplace(FVector3f(i < 1000 ? 10.f : 900.f, (float)(i % 100), 50.f), FColor(200, 60, 40), true, (uint8)0);
	BuildGlow(Base, P, FVector3f(0, 0, 0), 3.0, Out);
	TestEqual(TEXT("every point kept"), Out.Num(), 2000);
	int32 Moved = 0; double NearR = 0, FarR = 0;
	for (int32 i = 0; i < Out.Num(); i++)
	{
		Moved += Out[i].Location != Base[i].Location ? 1 : 0;
		(i < 1000 ? NearR : FarR) += Out[i].Color.R;
	}
	TestEqual(TEXT("points stay in place"), Moved, 0);
	TestTrue(TEXT("near points brighter than far ones"), NearR > FarR * 2.5);
	P.MaxPoints = 500; BuildGlow(Base, P, FVector3f(0, 0, 0), 3.0, Out);
	TestTrue(TEXT("point budget"), Out.Num() <= 650);

	// immersive look (web 몰입 보기): real colours near the audience, drifting dust far away, gold touch waves
	FImmersiveParams I;   // 물결, 1.6 m
	TArray<FLidarPointCloudPoint> Out2;
	BuildImmersive(Base, I, FVector3f(0, 0, 0), 3.0, Out2);
	int32 NearN = 0, FarN = 0, NearMoved = 0, FarMoved = 0; double NearC = 0, FarB = 0;
	for (const FLidarPointCloudPoint& Q : Out2)
	{
		const bool bNear = Q.Location.X < 300.f;
		(bNear ? NearN : FarN)++;
		if (bNear) { NearC += Q.Color.R; if (Q.Location.Y < 50.f) NearMoved += FMath::Abs(Q.Location.X - 10.f) > .5f || FMath::Abs(Q.Location.Z - 50.f) > .5f ? 1 : 0; }   // within 0.5 m: fully lit
		else { FarB += Q.Color.B; } if (!bNear) FarMoved += FMath::Abs(Q.Location.X - 900.f) > 1.f || FMath::Abs(Q.Location.Z - 50.f) > 1.f ? 1 : 0;
	}
	TestEqual(TEXT("immersive: every near point drawn"), NearN, 1000);
	TestEqual(TEXT("immersive: near points stay in place"), NearMoved, 0);
	TestTrue(TEXT("immersive: near points keep the scan colour (red)"), NearC / FMath::Max(1, NearN) > 150.0);
	TestEqual(TEXT("immersive: far points all drawn (no blobs from thinning)"), FarN, 1000);
	TestTrue(TEXT("immersive: far points are faint blue dust"), FarB / FMath::Max(1, FarN) < 80.0 && FarB > 0);
	TestTrue(TEXT("immersive: far dust drifts"), FarMoved > FarN * 0.9);

	I.Waves[0].At = FVector3f(900.f, 0.f, 50.f); I.Waves[0].Start = 2.0; I.Waves[0].Amp = 1;   // touched 1 s ago at 9 m
	TestTrue(TEXT("slow: the light is 55 cm from the touch after 1 s"), WaveAt(I, FVector3f(900.f, 55.f, 50.f), 3.0) > .7f);
	TestTrue(TEXT("and has not reached 1.8 m yet"), WaveAt(I, FVector3f(900.f, 180.f, 50.f), 3.0) < .01f);
	TestTrue(TEXT("light stays behind the front"), WaveAt(I, FVector3f(900.f, 100.f, 50.f), 5.0) > .1f);
	TestTrue(TEXT("no wave far ahead of the ring"), WaveAt(I, FVector3f(900.f, 400.f, 50.f), 3.0) < .01f);
	TestTrue(TEXT("wave gone after 14 s"), WaveAt(I, FVector3f(900.f, 180.f, 50.f), 16.5) == 0.f);
	TArray<FLidarPointCloudPoint> Base2, Out3;
	for (int32 i = 0; i < 1000; i++) Base2.Emplace(FVector3f(900.f + (i % 10), 55.f, 50.f), FColor(40, 40, 40), true, (uint8)0);
	BuildImmersive(Base2, I, FVector3f(0, 0, 0), 3.0, Out3);
	double Gold = 0; for (const FLidarPointCloudPoint& Q : Out3) Gold += (double)Q.Color.R - Q.Color.B;
	TestTrue(TEXT("points on the ring light up gold"), Out3.Num() > 900 && Gold / FMath::Max(1, Out3.Num()) > 5.0);
	I.Mode = 0; BuildImmersive(Base2, I, FVector3f(0, 0, 0), 3.0, Out3);
	double Dim = 0; for (const FLidarPointCloudPoint& Q : Out3) Dim += Q.Color.R;
	TestTrue(TEXT("기억 look has no waves"), Dim / FMath::Max(1, Out3.Num()) < 60.0);

	FTrailMemory M; M.Reset(FVector2f(-300.f), FVector2f(600.f));
	M.Update(.1f, FVector2f(0.f), 160.f, 8.f, true);
	TestTrue(TEXT("trail where the audience was"), M.Sample(0, 0) > .9f && M.Sample(250, 250) < .01f);
	M.Update(8.f, FVector2f(0.f), 160.f, 8.f, false);
	TestTrue(TEXT("trail halves in 8 s"), FMath::Abs(M.Sample(0, 0) - .5f) < .06f);
	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinCollisionTest, "PhoneTwin.Collisions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinCollisionTest::RunTest(const FString&)
{
	using namespace PhoneTwin;
	TArray<FScanObject> O;
	TestTrue(TEXT("parse"), ParseCollisions(TEXT("{\"voxel\":0.1,\"collisions\":[{\"id\":100,\"label\":\"chair\",\"name\":\"의자\",\"source\":\"ai\",\"cells\":[0,0,0,2,0,0],\"nearSound\":\"rain.wav\",\"touchSound\":\"/Game/Bell\",\"volume\":0.5,\"fullDistance\":0.3,\"maxDistance\":2,\"muted\":true},{\"id\":200,\"label\":\"x\",\"cells\":[]},{\"id\":300,\"label\":\"cup\",\"voxel\":0.02,\"haptic\":\"tick\",\"hapticRange\":0.6,\"hapticGain\":0.8,\"cells\":[10,0,0]}]}"), O));
	TestEqual(TEXT("empty shape dropped"), O.Num(), 2);
	if (O.Num() == 2)
	{
		TestTrue(TEXT("own finer grid"), O[1].Voxel == .02f && O[1].Cells[0].Equals(FVector3f(.21f, .01f, .01f), 1e-4f));
		TestTrue(TEXT("haptic fields"), O[1].Haptic == TEXT("tick") && O[1].HapticRange == .6f && O[1].HapticGain == .8f && O[0].HapticRange < 0);
	}
	if (O.Num() >= 1)
	{
		TestEqual(TEXT("cells"), O[0].Cells.Num(), 2);
		TestTrue(TEXT("cell centre"), O[0].Cells[1].Equals(FVector3f(.25f, .05f, .05f), 1e-4f));
		TestTrue(TEXT("centre between cells"), O[0].C.Equals(FVector3f(.15f, .05f, .05f), 1e-4f));
		TestEqual(TEXT("sound"), O[0].NearSound, FString(TEXT("rain.wav")));
		TestEqual(TEXT("touch"), O[0].TouchSound, FString(TEXT("/Game/Bell")));
		TestEqual(TEXT("max"), O[0].MaxDistance, 2.f);
		TestTrue(TEXT("muted, ai"), O[0].bMuted && O[0].bAi);
	}
	// 2 stereo frames at 48 kHz, with an unrelated chunk before the data
	const uint8 W[] = { 'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0, 1,0, 2,0, 0x80,0xBB,0,0, 0,0xEE,2,0, 4,0, 16,0,
		'L','I','S','T',3,0,0,0, 1,2,3,0, 'd','a','t','a',8,0,0,0, 1,0, 2,0, 0xFF,0xFF, 4,0 };
	TArray<int16> Pcm; int32 Rate = 0, Ch = 0; FString Err;
	TArray<uint8> Bytes(W, UE_ARRAY_COUNT(W));
	TestTrue(TEXT("wav"), ParseWav(Bytes, Pcm, Rate, Ch, Err));
	TestEqual(TEXT("wav rate"), Rate, 48000); TestEqual(TEXT("wav channels"), Ch, 2);
	TestEqual(TEXT("wav samples"), Pcm.Num(), 4);
	if (Pcm.Num() == 4) TestEqual(TEXT("wav negative"), (int32)Pcm[2], -1);
	// playback: 4 samples long, stereo; looping wraps around, a one-shot is silent until Restart and silent again after its end
	const FString WavPath = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("pt"), TEXT(".wav"));
	FFileHelper::SaveArrayToFile(Bytes, *WavPath);
	TArray<uint8> Out; const int16* S;
	UPhoneTwinFileWave* Loop = NewObject<UPhoneTwinFileWave>();
	TestTrue(TEXT("load"), Loop->LoadFile(WavPath, true, Err));
	Loop->OnGeneratePCMAudio(Out, 6); S = (const int16*)Out.GetData();
	TestEqual(TEXT("loop wraps"), (int32)S[4], 1);
	UPhoneTwinFileWave* Once = NewObject<UPhoneTwinFileWave>();
	Once->LoadFile(WavPath, false, Err);
	Once->OnGeneratePCMAudio(Out, 2); S = (const int16*)Out.GetData();
	TestEqual(TEXT("silent before restart"), (int32)S[0], 0);
	Once->Restart();
	Once->OnGeneratePCMAudio(Out, 6); S = (const int16*)Out.GetData();
	TestEqual(TEXT("plays after restart"), (int32)S[1], 2);
	TestEqual(TEXT("silent at the end"), (int32)S[4], 0);
	IFileManager::Get().Delete(*WavPath);
	Bytes[34] = 24;
	TestFalse(TEXT("24-bit refused"), ParseWav(Bytes, Pcm, Rate, Ch, Err));
	return true;
}

// the GPU look: the material graph builds and its shaders (with the LiDAR vertex factory) compile without errors
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinMaterialTest, "PhoneTwin.Material", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinMaterialTest::RunTest(const FString&)
{
	using namespace PhoneTwin;
#if WITH_EDITOR
	UMaterial* M = BuildImmersiveMaterial(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_PhoneTwinTest")), RF_Transient);
	TestTrue(TEXT("used with LiDAR point clouds"), M && M->bUsedWithLidarPointCloud);
	if (!FApp::CanEverRender()) { AddInfo(TEXT("no renderer (-nullrhi): shaders are not compiled here")); return true; }
	FMaterialResource* R = M ? M->GetMaterialResource(GMaxRHIFeatureLevel) : nullptr;
	TestNotNull(TEXT("resource"), R);
	if (R)
	{
		R->FinishCompilation();
		for (const FString& E : R->GetCompileErrors()) AddError(E);
		TestEqual(TEXT("compile errors"), R->GetCompileErrors().Num(), 0);
	}
	TestNotNull(TEXT("material for the actor"), GetImmersiveMaterial());
	// exhibition: the dusty surface (lit) and the dust motes / visitor light (additive, offset in the vertex shader)
	for (UMaterial* E : { BuildExhSurfaceMaterial(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_PhoneTwinExhTestA")), RF_Transient),
		BuildExhDustMaterial(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_PhoneTwinExhTestB")), RF_Transient),
		BuildExhPointsMaterial(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_PhoneTwinExhTestC")), RF_Transient),
		BuildExhBitsMaterial(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_PhoneTwinExhTestD")), RF_Transient),
		BuildExhShadeMaterial(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_PhoneTwinExhTestE")), RF_Transient) })
	{
		FMaterialResource* ER = E ? E->GetMaterialResource(GMaxRHIFeatureLevel) : nullptr;
		TestNotNull(TEXT("exhibition material resource"), ER);
		if (!ER) continue;
		ER->FinishCompilation();
		for (const FString& Err : ER->GetCompileErrors()) AddError(E->GetName() + TEXT(": ") + Err);
		TestEqual(TEXT("exhibition material compile errors"), ER->GetCompileErrors().Num(), 0);
	}
	TestNotNull(TEXT("exhibition surface material for the actor"), GetExhSurfaceMaterial());
	TestNotNull(TEXT("exhibition dust material for the actor"), GetExhDustMaterial());
	TestNotNull(TEXT("exhibition point material for the actor"), GetExhPointsMaterial());
	TestNotNull(TEXT("exhibition bits material for the actor"), GetExhBitsMaterial());
	TestNotNull(TEXT("exhibition depth shading for the actor"), GetExhShadeMaterial());
#endif
	return true;
}

// exhibition as a point cloud: the holes of the scan filled on the predicted shape and in the floor, names guessed from
// the points, and the dust over the room as a voxel grid laid out as the shader reads it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinExhFillTest, "PhoneTwin.ExhFill", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinExhFillTest::RunTest(const FString&)
{
	using namespace PhoneTwin;
	// a 40 cm box standing 10 cm above the floor (centre z 30), as a mesh of 2 cm quads with outward normals
	FExhMesh Box;
	const FVector Ctr(0, 0, 30); const double H = 20;
	for (int32 Ax = 0; Ax < 3; Ax++)
		for (int32 Sg = -1; Sg <= 1; Sg += 2)
		{
			const FVector N = FVector(Ax == 0, Ax == 1, Ax == 2) * Sg;
			const FVector U = FVector(Ax == 1, Ax == 2, Ax == 0), V = FVector::CrossProduct(N, U);
			const int32 Steps = 20, B0 = Box.Pos.Num();
			for (int32 j = 0; j <= Steps; j++) for (int32 i = 0; i <= Steps; i++)
			{
				Box.Pos.Add(Ctr + N * H + U * (-H + 2 * H * i / Steps) + V * (-H + 2 * H * j / Steps));
				Box.Nrm.Add(N); Box.Col.Add(FColor(128, 128, 128));
			}
			for (int32 j = 0; j < Steps; j++) for (int32 i = 0; i < Steps; i++)
			{
				const int32 A = B0 + j * (Steps + 1) + i;
				Box.Tri.Append({ A, A + Steps + 1, A + 1, A + 1, A + Steps + 1, A + Steps + 2 });
			}
		}
	// "scan points" on every side but the back (+X) and the floor-facing bottom, with a 16 cm hole in the top; the top red
	TArray<FVector> Scan; TArray<FColor> ScanCol;
	for (double a = -H; a <= H; a += 1.2) for (double b = -H; b <= H; b += 1.2)
	{
		auto Add = [&](const FVector& P, FColor C) { Scan.Add(P); ScanCol.Add(C); };
		if (FMath::Abs(a) > 8 || FMath::Abs(b) > 8) Add(Ctr + FVector(a, b, H), FColor(220, 20, 20));   // top, with its hole
		Add(Ctr + FVector(-H, a, b), FColor(20, 20, 220));   // front
		Add(Ctr + FVector(a, H, b), FColor(20, 20, 220)); Add(Ctr + FVector(a, -H, b), FColor(20, 20, 220));   // sides
	}
	FPointHash Hash; Hash.Build(Scan, 5);
	FColorGrid Own; Own.Reset(2.5); for (int32 i = 0; i < Scan.Num(); i++) Own.Add(Scan[i], ScanCol[i]);
	FExhFillParams FP; FP.FloorZ = 0;
	TArray<FVector> Fill; TArray<FColor> FillCol;
	const int32 Made = FillMeshHoles(Box, Hash, &Own, nullptr, FColor(90, 90, 90), FP, 11, Fill, FillCol);
	int32 InTopHole = 0, Back = 0, OnSeen = 0, Bottom = 0, RedTop = 0;
	for (int32 i = 0; i < Fill.Num(); i++)
	{
		const FVector D = Fill[i] - Ctr;
		if (D.Z > H - 1 && FMath::Abs(D.X) < 9.5 && FMath::Abs(D.Y) < 9.5) { InTopHole++; if (FillCol[i].R > 120 && FillCol[i].B < 100) RedTop++; }
		else if (D.X > H - 1) Back++;
		else if (D.Z < -H + 1) Bottom++;
		else OnSeen++;
	}
	TestTrue(*FString::Printf(TEXT("points were made (%d)"), Made), Made > 100 && Made == Fill.Num());
	TestTrue(*FString::Printf(TEXT("the hole in the top is filled (%d points, 16 x 16 cm ~ 110)"), InTopHole), InTopHole > 50);
	TestTrue(*FString::Printf(TEXT("the unseen back is filled (%d points, 40 x 40 cm ~ 700)"), Back), Back > 400);
	TestEqual(TEXT("nothing on the underside (it stands near the floor)"), Bottom, 0);
	TestTrue(*FString::Printf(TEXT("almost nothing on the scanned sides (%d)"), OnSeen), OnSeen < Made / 20 + 3);
	TestTrue(*FString::Printf(TEXT("the hole takes the top's colour (%d / %d red)"), RedTop, InTopHole), RedTop >= InTopHole * 8 / 10);

	// the floor: a 2 m square of points with a 25 cm hole in the middle; a patch under an object stays empty
	TArray<FVector> Floor; TArray<FColor> FloorCol;
	for (double y = -100; y <= 100; y += 1.5) for (double x = -100; x <= 100; x += 1.5)
	{
		if (FVector2D(x, y).Size() < 25) continue;
		if (x > 50 && x < 80 && y > 50 && y < 80) continue;
		Floor.Add(FVector(x, y, 0)); FloorCol.Add(FColor(150, 110, 70));
	}
	TSet<FIntPoint> Blocked;
	for (int32 y = FMath::FloorToInt(50 / ExhFloorCell); y <= FMath::FloorToInt(80 / ExhFloorCell); y++)
		for (int32 x = FMath::FloorToInt(50 / ExhFloorCell); x <= FMath::FloorToInt(80 / ExhFloorCell); x++) Blocked.Add(FIntPoint(x, y));
	FPointHash FH; FH.Build(Floor, 5);
	TArray<FVector> FF; TArray<FColor> FFC;
	const int32 FMade = FillFloorHoles(Floor, FloorCol, Blocked, FH, FP, 5, FF, FFC);
	int32 InHole = 0, InBlocked = 0, Outside = 0, Brown = 0;
	for (int32 i = 0; i < FF.Num(); i++)
	{
		const FVector& P = FF[i];
		if (FVector2D(P.X, P.Y).Size() < 27) { InHole++; if (FFC[i].R > 120 && FFC[i].B < 100) Brown++; }
		else if (P.X > 48 && P.X < 82 && P.Y > 48 && P.Y < 82) InBlocked++;
		else if (FMath::Abs(P.X) > 101 || FMath::Abs(P.Y) > 101) Outside++;
	}
	TestTrue(*FString::Printf(TEXT("the floor's hole is filled (%d points, ~870 for a 25 cm hole)"), InHole), InHole > 500 && FMade == FF.Num());
	TestEqual(TEXT("nothing under the object"), InBlocked, 0);
	TestEqual(TEXT("nothing beyond the floor"), Outside, 0);
	TestTrue(*FString::Printf(TEXT("the floor's colour (%d / %d)"), Brown, InHole), Brown >= InHole * 9 / 10);
	TestTrue(*FString::Printf(TEXT("the made floor lies on the floor (%d)"), FF.Num()), !FF.ContainsByPredicate([](const FVector& P) { return FMath::Abs(P.Z) > .5; }));

	// a mirror: glass 40 x 60 cm facing +X (the shape coloured it), the room reflected as scan points 3 to 80 cm behind it
	{
		FExhMesh Mirror;
		const int32 S = 20;
		for (int32 j = 0; j <= S; j++) for (int32 i = 0; i <= S; i++)
		{
			Mirror.Pos.Add(FVector(0, -20 + 40.0 * i / S, 100 + 60.0 * j / S)); Mirror.Nrm.Add(FVector(1, 0, 0));
			Mirror.Col.Add(FColor(168, 174, 180)); Mirror.Plain.Add(1);
		}
		for (int32 j = 0; j < S; j++) for (int32 i = 0; i < S; i++) { const int32 A = j * (S + 1) + i; Mirror.Tri.Append({ A, A + 1, A + S + 1, A + 1, A + S + 2, A + S + 1 }); }
		TArray<FVector> Refl; for (double y = -18; y <= 18; y += 1.5) for (double z = 102; z <= 158; z += 1.5) Refl.Add(FVector(-3 - FMath::Abs(y) * 2, y, z));
		FPointHash RH; RH.Build(Refl, 5);
		TArray<FVector> G; TArray<FColor> GC;
		FExhFillParams GP; GP.FloorZ = 0;
		const int32 GM = FillMeshHoles(Mirror, RH, nullptr, nullptr, FColor(50, 50, 50), GP, 3, G, GC);
		int32 Silver = 0; for (const FColor& Cc : GC) if (Cc.B > 85 && FMath::Abs((int32)Cc.R - (int32)Cc.B) < 30) Silver++;
		TestTrue(*FString::Printf(TEXT("the glass is drawn although points lie behind it (%d, 2400 cm2 ~ 1800)"), GM), GM > 1200);
		TestTrue(*FString::Printf(TEXT("in the glass's own silver (%d / %d)"), Silver, GM), Silver >= GM * 9 / 10);
		FExhGlass Glass;
		TestTrue(TEXT("glass found"), Glass.Make(Mirror));
		int32 Hid = 0; for (const FVector& P : Refl) Hid += Glass.Behind(P);
		TestTrue(*FString::Printf(TEXT("the reflection is hidden (%d / %d)"), Hid, Refl.Num()), Hid >= Refl.Num() * 95 / 100);
		TestFalse(TEXT("not what stands in front of the glass"), Glass.Behind(FVector(30, 0, 130)));
		TestFalse(TEXT("not the wall beside the mirror"), Glass.Behind(FVector(-1, 35, 130)) || Glass.Behind(FVector(-1, 0, 175)));
	}

	// names guessed from the points (the editor's 새 사물)
	TestTrue(TEXT("새 사물 3 is a placeholder"), ExhIsGenericName(TEXT("새 사물 3")) && ExhIsGenericName(TEXT("")) && !ExhIsGenericName(TEXT("침대")));
	auto BoxPts = [](const FVector& Lo, const FVector& Hi, bool bBottom)
	{
		TArray<FVector> P;
		for (double a = 0; a <= 1.0001; a += .04) for (double b = 0; b <= 1.0001; b += .04)
		{
			const FVector S = Hi - Lo;
			P.Add(Lo + FVector(a * S.X, b * S.Y, S.Z)); if (bBottom) P.Add(Lo + FVector(a * S.X, b * S.Y, 0));
			P.Add(Lo + FVector(0, a * S.Y, b * S.Z)); P.Add(Lo + FVector(S.X, a * S.Y, b * S.Z));
			P.Add(Lo + FVector(a * S.X, 0, b * S.Z)); P.Add(Lo + FVector(a * S.X, S.Y, b * S.Z));
		}
		return P;
	};
	struct FGuess { const TCHAR* What; TArray<FVector> P; EExhShape Kind; const TCHAR* Style; };
	TArray<FVector> Frame; for (double a = 0; a <= 40; a += 1) for (double b = 0; b <= 30; b += 1) { Frame.Add(FVector(a, 0, 120 + b)); Frame.Add(FVector(a, .8, 120 + b)); }
	TArray<FVector> Bottle; for (double z = 80; z <= 105; z += 1) for (int32 k = 0; k < 36; k++) Bottle.Add(FVector(FMath::Cos(k * 10.0 * PI / 180) * 4, FMath::Sin(k * 10.0 * PI / 180) * 4, z));
	const FGuess Guesses[] = {
		{ TEXT("a long low box on the floor"), BoxPts(FVector(0, 0, 0), FVector(200, 150, 45), false), EExhShape::Box, TEXT("bed") },
		{ TEXT("a tall box on the floor"), BoxPts(FVector(0, 0, 0), FVector(120, 55, 190), false), EExhShape::Box, TEXT("wardrobe") },
		{ TEXT("a thin upright panel on the wall"), Frame, EExhShape::Panel, TEXT("frame") },
		{ TEXT("a small round thing on a table"), Bottle, EExhShape::Cylinder, TEXT("bottle") },
	};
	for (const FGuess& G : Guesses)
	{
		FString Style, Name;
		const EExhShape K = ExhGuessShape(G.P, 0, Style, Name);
		TestTrue(*FString::Printf(TEXT("%s -> %s %s (%s)"), G.What, *ExhShapeWord(K, Style), *Name, G.Style), K == G.Kind && Style == G.Style && !Name.IsEmpty());
	}

	// the dust grid: swept bare at the hand, nothing far away, settles back after the delay, the record stays
	FRevealVolume Vol;
	TestTrue(TEXT("grid made"), Vol.Init(FBox(FVector(-100, -100, 0), FVector(100, 100, 200)), 400000, 4096));
	TestTrue(*FString::Printf(TEXT("atlas holds every slice (%d x %d, %d x %d x %d, tiles %d)"), Vol.W, Vol.H, Vol.N.X, Vol.N.Y, Vol.N.Z, Vol.TilesX),
		Vol.W == Vol.TilesX * Vol.N.X && Vol.H >= FMath::DivideAndRoundUp(Vol.N.Z, Vol.TilesX) * Vol.N.Y && Vol.W <= 4096 && Vol.H <= 4096 && (int64)Vol.N.X * Vol.N.Y * Vol.N.Z <= 400000);
	const FVector Hand(0, 0, 100);
	const int32 At = Vol.VoxelAt(Hand), Far = Vol.VoxelAt(FVector(90, 90, 10));
	TestTrue(TEXT("voxels found"), At >= 0 && Far >= 0 && Vol.VoxelAt(FVector(500, 0, 0)) < 0);
	for (int32 i = 0; i < 10; i++) Vol.Sweep(Hand, 30, .1, 5.0, i * .1);
	TestTrue(*FString::Printf(TEXT("bare at the hand (%.2f)"), Vol.NowAt(At)), Vol.NowAt(At) > .9f);
	TestEqual(TEXT("dust far away"), Vol.NowAt(Far), 0.f);
	{
		const FIntVector C = Vol.Coord(At);
		const uint8* T = &Vol.Tex[Vol.TexelOf(C.X, C.Y, C.Z) * 4];
		TestTrue(TEXT("texel: R now, G ever (as the shader reads them)"), T[2] > 220 && T[1] > 220 && Vol.EverAt(At) > .85f);
		// the shader's atlas place for this voxel: tile (z % tiles, z / tiles)
		const int32 Tx = (C.Z % Vol.TilesX) * Vol.N.X + C.X, Ty = (C.Z / Vol.TilesX) * Vol.N.Y + C.Y;
		TestEqual(TEXT("atlas layout"), Vol.TexelOf(C.X, C.Y, C.Z), Ty * Vol.W + Tx);
	}
	FIntVector Lo, Hi;
	TestTrue(TEXT("a dirty box round the hand"), Vol.TakeDirty(Lo, Hi) && Hi.X - Lo.X < Vol.N.X && Vol.Coord(At).X >= Lo.X && Vol.Coord(At).X <= Hi.X);
	TestFalse(TEXT("then nothing"), Vol.TakeDirty(Lo, Hi));
	Vol.Settle(1.0, 7.0, 1.2, 1.5);   // swept at 0.9 s: still held at 1.5 s
	TestTrue(TEXT("held while the hand was just there"), Vol.NowAt(At) > .9f);
	for (int32 i = 0; i < 10; i++) Vol.Settle(1.0, 7.0, 1.2, 3.0 + i);
	TestEqual(TEXT("settled back"), Vol.NowAt(At), 0.f);
	TestTrue(TEXT("the record stays"), Vol.EverAt(At) > .85f && Vol.Active.IsEmpty());
	TestEqual(TEXT("share of an object's voxels ever bare"), Vol.EverShare({ At, Far }), .5f);
	Vol.SetAll(false);
	TestEqual(TEXT("a new visitor: no record"), Vol.EverShare({ At, Far }), 0.f);
	return true;
}

// exhibition: closed, smooth, outward-facing shapes from collision cells; dust swept off and settling back
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinExhFormTest, "PhoneTwin.ExhForm", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinExhFormTest::RunTest(const FString&)
{
	using namespace PhoneTwin;
	// a 40 cm box 10 cm above the floor (centre z 30), every side with outward normals
	FExhMesh Box; const FVector Ctr(0, 0, 30); const double H = 20;
	for (int32 Ax = 0; Ax < 3; Ax++) for (int32 Sg = -1; Sg <= 1; Sg += 2)
	{
		const FVector N = FVector(Ax == 0, Ax == 1, Ax == 2) * Sg, U = FVector(Ax == 1, Ax == 2, Ax == 0), V = FVector::CrossProduct(N, U);
		const int32 Steps = 20, B0 = Box.Pos.Num();
		for (int32 j = 0; j <= Steps; j++) for (int32 i = 0; i <= Steps; i++)
		{
			Box.Pos.Add(Ctr + N * H + U * (-H + 2 * H * i / Steps) + V * (-H + 2 * H * j / Steps)); Box.Nrm.Add(N); Box.Col.Add(FColor(128, 128, 128));
		}
		for (int32 j = 0; j < Steps; j++) for (int32 i = 0; i < Steps; i++) { const int32 A = B0 + j * (Steps + 1) + i; Box.Tri.Append({ A, A + Steps + 1, A + 1, A + 1, A + Steps + 1, A + Steps + 2 }); }
	}
	// the scan saw only the top, red, and .8 cm higher than the shape; one point stands 6 cm above it
	TArray<FVector> Scan;
	for (double a = -H; a <= H; a += 1.2) for (double b = -H; b <= H; b += 1.2) Scan.Add(Ctr + FVector(a, b, H + .8));
	Scan.Add(Ctr + FVector(0, 0, H + 6));
	FPointHash Hash; Hash.Build(Scan, 5);
	FColorGrid Own; Own.Reset(2.5); for (const FVector& P : Scan) Own.Add(P, FColor(220, 20, 20));

	// dense: the whole shape, also where the scan saw it, evenly and closed
	FExhFillParams FP; FP.FloorZ = 0; FP.bDense = true; FP.Jitter = .05; FP.Spacing = .35; FP.MinDist = .5;
	TArray<FVector> Pos, Nrm; TArray<FColor> Col;
	FillMeshHoles(Box, Hash, &Own, nullptr, FColor(90, 90, 90), FP, 5, Pos, Col, &Nrm);
	TestTrue(TEXT("a normal for every point"), Nrm.Num() == Pos.Num() && Col.Num() == Pos.Num());
	ExhEven(Pos, Nrm, Col, .45);
	double Closest = 1e9; int32 Red = 0, Top = 0;
	TMap<FIntVector, TArray<int32>> G; auto Key = [](const FVector& P) { return FIntVector(FMath::FloorToInt(P.X), FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z)); };
	for (int32 i = 0; i < Pos.Num(); i++) G.FindOrAdd(Key(Pos[i])).Add(i);
	auto Nearest = [&](const FVector& P, int32 Not) { double D = 1e9; for (int32 z = -1; z <= 1; z++) for (int32 y = -1; y <= 1; y++) for (int32 x = -1; x <= 1; x++) if (const TArray<int32>* C = G.Find(Key(P) + FIntVector(x, y, z))) for (int32 j : *C) if (j != Not) D = FMath::Min(D, FVector::Dist(Pos[j], P)); return D; };
	for (int32 i = 0; i < Pos.Num(); i++)
	{
		Closest = FMath::Min(Closest, Nearest(Pos[i], i));
		if (Nrm[i].Z > .9) { Top++; if (Col[i].R > 150 && Col[i].B < 80) Red++; }
	}
	TestTrue(*FString::Printf(TEXT("evenly spaced (closest %.3f cm)"), Closest), Closest >= .449);
	TestTrue(*FString::Printf(TEXT("the seen top is drawn too, in its colour (%d of %d)"), Red, Top), Top > 3000 && Red > Top * .98);
	FRandomStream R(3); int32 Open = 0;
	for (int32 k = 0; k < 2000; k++)
	{
		const double a = R.FRandRange(-19, 19), b = R.FRandRange(-19, 19);
		if (Nearest(Ctr + (k & 1 ? FVector(a, b, H) : FVector(H, a, b)), -1) > .6) Open++;
	}
	TestTrue(*FString::Printf(TEXT("no gaps wider than a point (%d of 2000 spots)"), Open), Open < 20);

	// edges: along the box's edges, nowhere on its faces
	TArray<float> Edge; ExhEdges(Pos, Nrm, 2.0, Edge);
	int32 Line = 0, LineOn = 0, Flat = 0, FlatOn = 0;
	for (int32 i = 0; i < Pos.Num(); i++)
	{
		const FVector D = (Pos[i] - Ctr).GetAbs(); double M[3] = { D.X, D.Y, D.Z }; Algo::Sort(M);
		if (D.Z > H - 5 && Pos[i].Z < Ctr.Z) continue;   // the underside is not drawn, so its edges are open
		if (M[1] > H - .3 && M[0] < H - 4) { Line++; if (Edge[i] > .5f) LineOn++; }
		else if (M[1] < H - 4) { Flat++; if (Edge[i] > .05f) FlatOn++; }
	}
	TestTrue(*FString::Printf(TEXT("edges are found (%d of %d)"), LineOn, Line), Line > 100 && LineOn > Line * .95);
	TestTrue(*FString::Printf(TEXT("faces have none (%d of %d)"), FlatOn, Flat), Flat > 5000 && FlatOn == 0);

	// shape and scan are laid on each other; what stands off the shape stays where it is
	TArray<int32> On; TArray<FVector> Pts = Scan; const TArray<FVector> Before = Pos;
	ExhConform(Pos, Nrm, Pts, On, 1.0);
	double Lift = 0, Side = 0; int32 Nt = 0;
	for (int32 i = 0; i < Pos.Num(); i++)
	{
		const FVector D = Pos[i] - Before[i];
		if (Nrm[i].Z > .9 && FMath::Abs(Before[i].X) < 17 && FMath::Abs(Before[i].Y) < 17) { Lift += D.Z; Nt++; }
		if (FMath::Abs(Nrm[i].Z) < .1 && Before[i].Z < 40) Side = FMath::Max(Side, D.Size());
	}
	Lift /= FMath::Max(1, Nt);
	TestTrue(*FString::Printf(TEXT("the shape follows the scan (%.2f of .8 cm), the unseen sides do not move (%.3f)"), Lift, Side), Lift > .6 && Lift < .9 && Side < .01);
	TestTrue(TEXT("a point on the surface knows its sample, one that stands off does not"), On[Scan.Num() / 2] >= 0 && On.Last() == -1 && Pts.Last().Equals(Scan.Last()));

	// shade and edge as a class, and back out of the vertex alpha as the material reads it
	TestTrue(TEXT("a top is lighter than the sides"), ExhShade(FVector::UpVector) > ExhShade(FVector::ForwardVector) + .15 && ExhShade(FVector::UpVector) > ExhShade(FVector::RightVector) + .15);
	TestTrue(TEXT("the two sides of a corner differ"), FMath::Abs(ExhShade(FVector::ForwardVector) - ExhShade(FVector::RightVector)) > .03);
	TestTrue(TEXT("classes"), ExhFormClass(0, 0) == 1 && ExhFormClass(1, 0) == 23 && ExhFormClass(.5, 1) == 31 && ExhFormClass(.5, .3) >= 24 && ExhFormClass(.5, .2) <= 23);
	bool bBack = true; for (int32 c = 0; c < 32; c++) bBack &= FMath::FloorToInt(ExhFormAlpha(c) * 40.f + .5f) - 1 == c;
	TestTrue(TEXT("the class survives the vertex alpha"), bBack);

	// a chest of drawers: the seams between its drawers are drawn as lines on its front
	{
		FExhFitIn In; In.FloorZ = 0; In.RoomCentre = FVector(300, 0, 100); In.CellSize = 4;
		for (double y = -50; y <= 50; y += 1.5)
		{
			for (double z = 1; z <= 48; z += 1.5) In.Points.Add(FVector(20, y, z));
			for (double x = -20; x <= 20; x += 1.5) In.Points.Add(FVector(x, y, 48));
		}
		for (double x = -18; x <= 18; x += 4) for (double y = -48; y <= 48; y += 4) for (double z = 2; z <= 46; z += 4) In.Cells.Add(FVector(x, y, z));
		FExhMesh M; FString Info;
		TestTrue(TEXT("dresser fitted"), BuildFittedMesh(EExhShape::Box, TEXT("dresser"), In, nullptr, M, Info));
		bool bFront = M.Lines.Num() >= 2;
		for (const FExhLineFeature& L : M.Lines) bFront &= FVector::Dist(L.A, L.B) > 20 && FMath::Abs(L.A.X - 20) < 3 && L.N.X > .9;
		TestTrue(*FString::Printf(TEXT("seams on the front (%d lines, %s)"), M.Lines.Num(), *Info), bFront);
	}

	// the dust comes off one object only
	{
		FRevealVolume V; TestTrue(TEXT("volume"), V.Init(FBox(FVector(0), FVector(100))));
		TArray<int32> Mine; for (double x = 42; x < 60; x += 2) Mine.AddUnique(V.VoxelAt(FVector(x, 50, 50)));
		for (int32 k = 0; k < 30; k++) V.SweepOf(Mine, FVector(50, 50, 50), 60, .05, 5, k * .05);
		bool bAll = true; for (int32 I : Mine) bAll &= V.NowAt(I) > .95f;
		TestTrue(TEXT("the object is uncovered"), bAll);
		TestEqual(TEXT("next to it the dust stays"), V.NowAt(V.VoxelAt(FVector(50, 70, 50))), 0.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinExhibitionTest, "PhoneTwin.Exhibition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinExhibitionTest::RunTest(const FString&)
{
	using namespace PhoneTwin;
	auto Cheb = [](const FVector& P) { return FMath::Max3(FMath::Abs(P.X), FMath::Abs(P.Y), FMath::Abs(P.Z)); };
	// a solid 20 cm cube of 2 cm cells around the origin, coloured red by "scan points"
	TArray<FVector> Cube; FColorGrid Col; Col.Reset(2.5);
	for (int32 z = -5; z < 5; z++) for (int32 y = -5; y < 5; y++) for (int32 x = -5; x < 5; x++)
	{
		const FVector C((x + .5) * 2, (y + .5) * 2, (z + .5) * 2);
		Cube.Add(C);
		if (x == -5 || x == 4 || y == -5 || y == 4 || z == -5 || z == 4) Col.Add(C * 1.05, FColor(200, 30, 20));   // "scan points" on the skin
	}
	FExhMesh M;
	TestTrue(TEXT("cube mesh"), BuildShapeMesh(Cube, 2.0, &Col, 3, M));
	TestTrue(TEXT("cube has vertices"), M.Pos.Num() > 100 && M.Tri.Num() > 300);
	int32 OnSurface = 0, Outward = 0, Wound = 0, Red = 0;
	for (int32 v = 0; v < M.Pos.Num(); v++)
	{
		if (Cheb(M.Pos[v]) > 8 && Cheb(M.Pos[v]) < 15.5) OnSurface++;   // the skin at 10 cm, grown by one sample
		if (FVector::DotProduct(M.Nrm[v], M.Pos[v]) > 0) Outward++;
		if (M.Col[v].R > 150 && M.Col[v].G < 80) Red++;
	}
	for (int32 t = 0; t + 2 < M.Tri.Num(); t += 3)
	{
		const FVector A = M.Pos[M.Tri[t]], B = M.Pos[M.Tri[t + 1]], C = M.Pos[M.Tri[t + 2]];
		if (FVector::DotProduct(FVector::CrossProduct(B - A, C - A), (A + B + C) / 3) < 0) Wound++;   // Unreal front face: clockwise seen from outside
	}
	const int32 NV = FMath::Max(1, M.Pos.Num()), NT = FMath::Max(1, M.Tri.Num() / 3);
	TestTrue(*FString::Printf(TEXT("vertices on the cube's surface (%d / %d)"), OnSurface, NV), OnSurface >= NV * 95 / 100);
	TestTrue(*FString::Printf(TEXT("normals point out (%d / %d)"), Outward, NV), Outward >= NV * 98 / 100);
	TestTrue(*FString::Printf(TEXT("triangles wound for Unreal (%d / %d)"), Wound, NT), Wound >= NT * 98 / 100);
	TestTrue(*FString::Printf(TEXT("colours from the scan (%d / %d)"), Red, NV), Red >= NV * 9 / 10);

	// a hollow box (only its skin, as large shapes are stored) becomes solid: no surface inside
	TArray<FVector> Shell;
	for (int32 z = -7; z <= 7; z++) for (int32 y = -7; y <= 7; y++) for (int32 x = -7; x <= 7; x++)
		if (FMath::Abs(x) == 7 || FMath::Abs(y) == 7 || FMath::Abs(z) == 7) Shell.Add(FVector(x, y, z) * 2.0);
	FExhMesh S;
	TestTrue(TEXT("shell mesh"), BuildShapeMesh(Shell, 2.0, nullptr, 2, S));
	double Inner = 1e9; for (const FVector& P : S.Pos) Inner = FMath::Min(Inner, Cheb(P));
	TestTrue(*FString::Printf(TEXT("no inner surface (closest %.1f cm from the centre, the skin starts at 13)"), Inner), Inner > 12.0);

	// a plate one cell thick still makes a surface
	TArray<FVector> Plate;
	for (int32 y = -10; y < 10; y++) for (int32 x = -10; x < 10; x++) Plate.Add(FVector(x * 2.0, y * 2.0, 0));
	FExhMesh Pl;
	TestTrue(TEXT("plate mesh"), BuildShapeMesh(Plate, 2.0, nullptr, 2, Pl) && Pl.Pos.Num() > 50);
	TestTrue(*FString::Printf(TEXT("plate stays thin (%.1f cm)"), Pl.Box.GetSize().Z), Pl.Box.GetSize().Z < 8.0);
	{
		// and has no holes: every quad of the plate's top is covered (vertices spread over the whole 40 x 40 cm)
		int32 Top = 0; for (const FVector& V : Pl.Pos) if (V.Z > 0 && FMath::Abs(V.X) < 16 && FMath::Abs(V.Y) < 16) Top++;
		TestTrue(*FString::Printf(TEXT("plate top is whole (%d vertices)"), Top), Top > 200);
	}

	// dust: swept off near the hand, nothing far away, settles back, the record stays
	FRevealField F; const TArray<FVector> P = { FVector(0, 0, 0), FVector(10, 0, 0), FVector(25, 0, 0), FVector(100, 0, 0) };
	F.Init(P.Num());
	TestTrue(TEXT("sweep changes"), F.Sweep(P, FVector::ZeroVector, 30.0, 1.0, 5.0));
	TestTrue(TEXT("bare at the hand"), F.Now[0] > .95f && F.Now[1] > .95f);
	TestTrue(*FString::Printf(TEXT("partly at the edge (%.2f)"), F.Now[2]), F.Now[2] > .02f && F.Now[2] < .9f);
	TestEqual(TEXT("untouched far away"), F.Now[3], 0.f);
	TestTrue(TEXT("something bare"), F.bAny);
	TestFalse(TEXT("sweeping again from farther does not cover"), F.Sweep(P, FVector(-200, 0, 0), 30.0, 1.0, 5.0));
	for (int32 i = 0; i < 8; i++) F.Settle(1.0, 7.0);
	TestEqual(TEXT("dust settled back"), F.Now[0], 0.f);
	TestFalse(TEXT("nothing bare now"), F.bAny);
	TestTrue(TEXT("the record stays"), F.Ever[0] > .95f && F.Ever[3] == 0.f);
	TestEqual(TEXT("share ever uncovered"), F.EverShare(), .5f);
	F.Clear();
	TestEqual(TEXT("new visitor: no record"), F.EverShare(), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTwinExhShapesTest, "PhoneTwin.ExhShapes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPhoneTwinExhShapesTest::RunTest(const FString&)
{
	using namespace PhoneTwin;
	// names (the collision editor's Korean names first, then the AI label)
	struct FCase { const TCHAR* Name; const TCHAR* Label; EExhShape Kind; const TCHAR* Style; };
	const FCase Cases[] = {
		{ TEXT("침대"), TEXT("bed"), EExhShape::Box, TEXT("bed") }, { TEXT("화장대"), TEXT("bed"), EExhShape::Box, TEXT("dresser") },
		{ TEXT("화장품"), TEXT("bottle"), EExhShape::Cylinder, TEXT("bottle") }, { TEXT("책상"), TEXT(""), EExhShape::Box, TEXT("table") },
		{ TEXT("성경책"), TEXT("book"), EExhShape::Box, TEXT("book") }, { TEXT("표창장"), TEXT("상자"), EExhShape::Panel, TEXT("frame") },
		{ TEXT("할머니 사진"), TEXT("상자"), EExhShape::Panel, TEXT("frame") }, { TEXT("문"), TEXT("상자"), EExhShape::Panel, TEXT("door") },
		{ TEXT("문_2"), TEXT(""), EExhShape::Panel, TEXT("door") }, { TEXT("달력"), TEXT("새 사물"), EExhShape::Panel, TEXT("calendar") },
		{ TEXT("거울"), TEXT("새 사물"), EExhShape::Panel, TEXT("mirror") }, { TEXT("휴지통"), TEXT("새 사물"), EExhShape::Cylinder, TEXT("bin") },
		{ TEXT("휴지"), TEXT("새 사물"), EExhShape::Cylinder, TEXT("roll") }, { TEXT("장롱"), TEXT("상자"), EExhShape::Box, TEXT("wardrobe") },
		{ TEXT("숯"), TEXT("새 사물"), EExhShape::Surface, TEXT("") }, { TEXT("옷"), TEXT("새 사물"), EExhShape::Surface, TEXT("") },
		{ TEXT("병풍"), TEXT(""), EExhShape::Surface, TEXT("") }, { TEXT("키보드"), TEXT(""), EExhShape::Box, TEXT("box") },
		{ TEXT("문서함"), TEXT(""), EExhShape::Surface, TEXT("") }, { TEXT("새 사물"), TEXT("chair"), EExhShape::Box, TEXT("chair") },
	};
	for (const FCase& C : Cases)
	{
		FString Style; const EExhShape K = ExhShapeFor(C.Name, C.Label, Style);
		TestTrue(*FString::Printf(TEXT("%s -> %s (got %s)"), C.Name, *ExhShapeWord(C.Kind, C.Style), *ExhShapeWord(K, Style)), K == C.Kind && Style == C.Style);
	}

	// every triangle wound the Unreal way for its normals (front face clockwise from outside)
	auto Wound = [](const FExhMesh& M)
	{
		int32 Ok = 0, N = 0;
		for (int32 t = 0; t + 2 < M.Tri.Num(); t += 3, N++)
		{
			const FVector A = M.Pos[M.Tri[t]], B = M.Pos[M.Tri[t + 1]], C = M.Pos[M.Tri[t + 2]];
			if (FVector::DotProduct(-FVector::CrossProduct(B - A, C - A), M.Nrm[M.Tri[t]] + M.Nrm[M.Tri[t + 1]] + M.Nrm[M.Tri[t + 2]]) > 0) Ok++;
		}
		return N ? (double)Ok / N : 0.0;
	};

	// a box 80 x 40 x 60 cm on the floor, turned 30°, scanned from one corner (top and two sides)
	{
		const double T = FMath::DegreesToRadians(30.0);
		const FVector AX(FMath::Cos(T), FMath::Sin(T), 0), AY(-FMath::Sin(T), FMath::Cos(T), 0), O(50, 20, 0);
		FExhFitIn In; In.FloorZ = 0; In.RoomCentre = O + AX * 300 + AY * 200 + FVector(0, 0, 100);
		for (double x = -40; x <= 40; x += 2) for (double y = -20; y <= 20; y += 2) In.Points.Add(O + AX * x + AY * y + FVector(0, 0, 60));
		for (double x = -40; x <= 40; x += 2) for (double z = 2; z <= 60; z += 2) In.Points.Add(O + AX * x + AY * 20 + FVector(0, 0, z));
		for (double y = -20; y <= 20; y += 2) for (double z = 2; z <= 60; z += 2) In.Points.Add(O + AX * 40 + AY * y + FVector(0, 0, z));
		FExhMesh M; FString Info;
		TestTrue(TEXT("box fitted"), BuildFittedMesh(EExhShape::Box, TEXT("box"), In, nullptr, M, Info));
		FBox L(ForceInit); for (const FVector& P : M.Pos) { const FVector D = P - O; L += FVector(FMath::Abs(FVector::DotProduct(D, AX)), FMath::Abs(FVector::DotProduct(D, AY)), D.Z); }
		TestTrue(*FString::Printf(TEXT("box size along its own axes (%s)"), *L.ToString()), FMath::Abs(L.Max.X - 40) < 3 && FMath::Abs(L.Max.Y - 20) < 3 && FMath::Abs(L.Max.Z - 60) < 2.5 && L.Min.Z > -1);
		int32 Outward = 0; for (int32 v = 0; v < M.Pos.Num(); v++) if (FVector::DotProduct(M.Nrm[v], M.Pos[v] - (O + FVector(0, 0, 30))) > 0) Outward++;
		TestTrue(*FString::Printf(TEXT("box normals out (%d / %d)"), Outward, M.Pos.Num()), Outward >= M.Pos.Num() * 98 / 100);
		TestTrue(*FString::Printf(TEXT("box winding (%.3f)"), Wound(M)), Wound(M) > .98);
	}

	// a bed: mattress top at 50 cm, a headboard up to 100 cm at one end
	{
		FExhFitIn In; In.FloorZ = 0; In.RoomCentre = FVector(0, 300, 100);
		for (double x = -100; x <= 92; x += 3) for (double y = -50; y <= 50; y += 3) In.Points.Add(FVector(x, y, 50));
		for (double y = -50; y <= 50; y += 3) for (double z = 50; z <= 100; z += 3) In.Points.Add(FVector(93, y, z));
		for (double y = -50; y <= 50; y += 3) for (double x = 93; x <= 100; x += 3) In.Points.Add(FVector(x, y, 100));
		for (double x = -100; x <= 100; x += 3) for (double z = 2; z <= 50; z += 3) In.Points.Add(FVector(x, 50, z));
		FExhMesh M; FString Info;
		TestTrue(TEXT("bed fitted"), BuildFittedMesh(EExhShape::Box, TEXT("bed"), In, nullptr, M, Info));
		TestTrue(*FString::Printf(TEXT("bed has a headboard (%s)"), *Info), Info.Contains(TEXT("머리판")) && M.Box.Max.Z > 90 && M.Box.Max.Z < 106);
		double MidTop = 0; for (const FVector& P : M.Pos) if (FMath::Abs(P.X) < 20 && FMath::Abs(P.Y) < 20) MidTop = FMath::Max(MidTop, P.Z);
		TestTrue(*FString::Printf(TEXT("mattress top in the middle (%.1f)"), MidTop), MidTop > 40 && MidTop < 58);
		TestTrue(*FString::Printf(TEXT("bed winding (%.3f)"), Wound(M)), Wound(M) > .98);
	}

	// a framed picture 40 x 30 standing 15 cm in front of a wall: the panel goes on the picture, not on the wall
	{
		FExhFitIn In; In.FloorZ = 0; In.RoomCentre = FVector(300, 0, 100);
		for (double y = -20; y <= 20; y += 2) for (double z = 50; z <= 80; z += 2) In.Points.Add(FVector(0, y, z));
		for (double y = -30; y <= 30; y += 2) for (double z = 40; z <= 90; z += 2) In.Points.Add(FVector(-15, y, z));
		FExhMesh M; FString Info;
		TestTrue(TEXT("panel fitted"), BuildFittedMesh(EExhShape::Panel, TEXT("frame"), In, nullptr, M, Info));
		TestTrue(*FString::Printf(TEXT("panel on the picture (x %.1f .. %.1f)"), M.Box.Min.X, M.Box.Max.X), M.Box.Min.X > -4 && M.Box.Max.X < 3.5 && M.Box.Max.X > 0);
		TestTrue(*FString::Printf(TEXT("panel size (%s)"), *M.Box.GetSize().ToString()), FMath::Abs(M.Box.GetSize().Y - 40) < 3.5 && FMath::Abs(M.Box.GetSize().Z - 30) < 3.5);
		// the frame stands proud of the picture: the front is higher at the edge than in the middle
		double Edge = -1e9, Mid = -1e9;
		for (const FVector& P : M.Pos) { if (FMath::Abs(P.Y) < 3 && FMath::Abs(P.Z - 65) < 3) Mid = FMath::Max(Mid, P.X); if (FMath::Abs(P.Y - 19) < 1.2 && FMath::Abs(P.Z - 65) < 5) Edge = FMath::Max(Edge, P.X); }
		TestTrue(*FString::Printf(TEXT("frame raised (edge %.1f, middle %.1f)"), Edge, Mid), Edge > Mid + .6);
		TestTrue(*FString::Printf(TEXT("panel winding (%.3f)"), Wound(M)), Wound(M) > .98);
	}

	// a waste bin (r 15, 35 high) seen from one side, inside the editor's box: a turned shape with an open top
	{
		FExhFitIn In; In.FloorZ = 0; In.RoomCentre = FVector(400, 50, 100); In.CellSize = 4;
		const FVector2D C(100, 50);
		for (double a = -90; a <= 90; a += 6) for (double z = 2; z <= 35; z += 2)
			In.Points.Add(FVector(C.X + 15 * FMath::Cos(FMath::DegreesToRadians(a)), C.Y + 15 * FMath::Sin(FMath::DegreesToRadians(a)), z));
		for (double x = 86; x <= 114; x += 4) for (double y = 36; y <= 64; y += 4) for (double z = 2; z <= 34; z += 4) In.Cells.Add(FVector(x, y, z));
		FExhMesh M; FString Info;
		TestTrue(TEXT("bin fitted"), BuildFittedMesh(EExhShape::Cylinder, TEXT("bin"), In, nullptr, M, Info));
		double RMax = 0; bool bInner = false;
		for (const FVector& P : M.Pos)
		{
			const double r = FVector2D::Distance(FVector2D(P.X, P.Y), C);
			RMax = FMath::Max(RMax, r);
			if (r > 1 && r < 14.7 && P.Z > 30)   // the inside of the wall near the rim faces the axis
			{
				const int32 v = &P - M.Pos.GetData();
				if (FVector2D::DotProduct(FVector2D(M.Nrm[v].X, M.Nrm[v].Y), (FVector2D(P.X, P.Y) - C) / r) < -.5) bInner = true;
			}
		}
		TestTrue(*FString::Printf(TEXT("bin radius (%.1f, %s)"), RMax, *Info), FMath::Abs(RMax - 15) < 1.6);
		TestTrue(TEXT("bin is open at the top (an inner wall)"), bInner);
		TestTrue(*FString::Printf(TEXT("bin height (%.1f)"), M.Box.Max.Z), FMath::Abs(M.Box.Max.Z - 35) < 2 && M.Box.Min.Z > -1 && M.Box.Min.Z < 1);
		TestTrue(*FString::Printf(TEXT("bin winding (%.3f)"), Wound(M)), Wound(M) > .98);
	}
	return true;
}
