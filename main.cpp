#include <mod/amlmod.h>
#include <stdint.h>
#include <math.h>

MYMOD(com.pengguna.gta5anim, GTA5Anim, 0.3, Pengguna)

#define ANIM_JALAN 0
#define ANIM_LARI 1
#define ANIM_SPRINT 2
#define ANIM_DIAM 3

// Kecepatan transisi (makin kecil = makin halus). 2.0 = sekitar 0,5 detik
static const float BLEND_JALAN = 2.0f;
static const float BLEND_LARI = 2.2f;
static const float BLEND_SPRINT = 2.5f;
static const float BLEND_BERHENTI = 1.8f;

void* (*FindPlayerPed)(int);

static void* ClumpDari(void* ped) { return *(void**)((uintptr_t)ped + 0x18); }

DECL_HOOK(void*, BlendAnimation, void* clump, int grup, int id, float delta)
{
    void* ped = FindPlayerPed(-1);
    if (ped && clump == ClumpDari(ped))
    {
        float batas = delta;
        if (id == ANIM_JALAN) batas = BLEND_JALAN;
        else if (id == ANIM_LARI) batas = BLEND_LARI;
        else if (id == ANIM_SPRINT) batas = BLEND_SPRINT;
        else if (id == ANIM_DIAM) batas = BLEND_BERHENTI;
        if (delta > batas) delta = batas;
    }
    return BlendAnimation(clump, grup, id, delta);
}

// ---- Badan condong (angka dalam derajat, silakan diubah) ----
static const float CONDONG_LARI = 7.0f;     // condong depan saat lari
static const float CONDONG_SPRINT = 12.0f;  // condong depan saat sprint
static const float CONDONG_GAS = 1.2f;      // tambahan saat mulai lari / ngerem
static const float MIRING_BELOK = 4.0f;     // miring saat belok
static const float ARAH_MIRING = 1.0f;      // ganti -1.0f kalau miringnya kebalik
static const float WAKTU_HALUS = 0.15f;     // detik, makin besar makin halus

void* (*FindPlayerVehicle)(int, bool);
void* (*CariTulang)(void*, unsigned int);

struct Quat { float x, y, z, w; };

static float Batas(float v, float m) { return v > m ? m : (v < -m ? -m : v); }

// putar tulang pada sumbu lokalnya
static void Putar(void* clump, int idTulang, float derajatSamping, float derajatDepan)
{
    void* data = CariTulang(clump, idTulang);
    if (!data) return;
    uintptr_t frame = *(uintptr_t*)((uintptr_t)data + 0x10);
    if (!frame) return;
    Quat* q = (Quat*)(frame + 8);

    float hy = derajatSamping * 0.00872665f, hz = derajatDepan * 0.00872665f;
    Quat a = *q;
    float sz = sinf(hz), cz = cosf(hz);
    Quat b = { a.x * cz + a.y * sz, a.y * cz - a.x * sz, a.z * cz + a.w * sz, a.w * cz - a.z * sz };
    float sy = sinf(hy), cy = cosf(hy);
    q->x = b.x * cy - b.z * sy;
    q->y = b.y * cy + b.w * sy;
    q->z = b.z * cy + b.x * sy;
    q->w = b.w * cy - b.y * sy;
}

DECL_HOOKv(UpdateAnim, void* clump, float dt, bool onScreen)
{
    UpdateAnim(clump, dt, onScreen);

    void* ped = FindPlayerPed(-1);
    if (!ped || clump != ClumpDari(ped) || dt <= 0.0f) return;

    static float x, y, arah, laju, condong, miring;
    uintptr_t m = *(uintptr_t*)((uintptr_t)ped + 0x14);
    if (!m) return;
    float* maju = (float*)(m + 0x10);
    float* pos = (float*)(m + 0x30);

    float lajuBaru = hypotf(pos[0] - x, pos[1] - y) / dt;
    float arahBaru = atan2f(-maju[0], maju[1]);
    float belok = atan2f(sinf(arahBaru - arah), cosf(arahBaru - arah)) / dt; // radian/detik
    x = pos[0];
    y = pos[1];
    arah = arahBaru;

    if (lajuBaru > 20.0f || FindPlayerVehicle(-1, false)) // teleport atau naik kendaraan
    {
        laju = condong = miring = 0.0f;
        return;
    }

    float halus = 1.0f - exp2f(-dt / WAKTU_HALUS);
    float lajuLama = laju;
    laju += (lajuBaru - laju) * halus;
    float gas = (laju - lajuLama) / dt;

    float target = 0.0f;
    if (laju > 6.0f) target = CONDONG_SPRINT;
    else if (laju > 3.0f) target = CONDONG_LARI;
    target += Batas(gas * CONDONG_GAS, 6.0f);

    float targetMiring = laju > 1.0f ? Batas(belok * MIRING_BELOK, 10.0f) * ARAH_MIRING : 0.0f;

    condong += (target - condong) * halus;
    miring += (targetMiring - miring) * halus;

    Putar(clump, 2, miring * 0.6f, condong * 0.6f); // Spine
    Putar(clump, 3, miring * 0.4f, condong * 0.4f); // Spine1
    Putar(clump, 4, 0.0f, -condong * 0.5f);         // Neck, biar pandangan tetap lurus
}

ON_MOD_LOAD()
{
    void* game = aml->GetLibHandle("libGTASA.so");
    if (!game) return;

    FindPlayerPed = (void* (*)(int))aml->GetSym(game, "_Z13FindPlayerPedi");
    void* blend = (void*)aml->GetSym(game, "_ZN12CAnimManager14BlendAnimationEP7RpClump12AssocGroupId11AnimationIdf");
    if (!FindPlayerPed || !blend) return;

    HOOK(BlendAnimation, blend);

    FindPlayerVehicle = (void* (*)(int, bool))aml->GetSym(game, "_Z17FindPlayerVehicleib");
    CariTulang = (void* (*)(void*, unsigned int))aml->GetSym(game, "_Z25RpAnimBlendClumpFindBoneP7RpClumpj");
    void* update = (void*)aml->GetSym(game, "_Z32RpAnimBlendClumpUpdateAnimationsP7RpClumpfb");
    if (FindPlayerVehicle && CariTulang && update)
    {
        HOOK(UpdateAnim, update);
    }
}
