#include <mod/amlmod.h>
#include <stdint.h>
#include <math.h>

MYMOD(com.pengguna.gta5anim, GTA5Anim, 0.5, Pengguna)

#define ANIM_JALAN 0
#define ANIM_LARI 1
#define ANIM_SPRINT 2
#define ANIM_DIAM 3

// Kecepatan transisi (makin kecil = makin halus). 2.0 = sekitar 0,5 detik
static const float BLEND_JALAN = 1.6f;
static const float BLEND_LARI = 1.8f;
static const float BLEND_SPRINT = 2.0f;
static const float BLEND_BERHENTI = 1.5f;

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

// ---- Gaya gerak berbobot (sudut dalam derajat) ----
static const float CONDONG_MAKS = 11.0f;   // condong depan saat sprint
static const float CONDONG_GAS = 1.4f;     // ayunan saat mulai lari / ngerem
static const float MIRING_BELOK = 3.5f;    // miring saat belok
static const float LIHAT_BELOK = 7.0f;     // kepala & dada melirik arah belok
static const float ARAH_MIRING = 1.0f;     // ganti -1.0f kalau miringnya kebalik
static const float ARAH_LIHAT = 1.0f;      // ganti -1.0f kalau liriknya kebalik
static const float WAKTU_BADAN = 0.35f;    // makin besar makin halus & berat
static const float WAKTU_KEPALA = 0.16f;   // kepala bergerak lebih dulu

void* (*FindPlayerVehicle)(int, bool);
void* (*CariTulang)(void*, unsigned int);

struct Quat { float x, y, z, w; };

struct Pegas // pegas tanpa pantulan: mulai dan berhentinya sama-sama halus
{
    float nilai = 0, v = 0;
    float Update(float target, float waktu, float dt)
    {
        float w = 2.0f / waktu, k = w * dt;
        float e = 1.0f / (1.0f + k + 0.48f * k * k + 0.235f * k * k * k);
        float beda = nilai - target, t = (v + w * beda) * dt;
        v = (v - w * t) * e;
        return nilai = target + (beda + t) * e;
    }
};

static float Batas(float n, float m) { return n > m ? m : (n < -m ? -m : n); }

static float Lembut(float a, float b, float n) // 0..1 tanpa patahan
{
    float t = (n - a) / (b - a);
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    return t * t * (3 - 2 * t);
}

static Quat Kali(Quat a, Quat b)
{
    return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
             a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
             a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
             a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}

// x = puntir, y = miring samping, z = condong depan
static void Putar(void* clump, int idTulang, float puntir, float miring, float depan)
{
    void* data = CariTulang(clump, idTulang);
    if (!data) return;
    uintptr_t frame = *(uintptr_t*)((uintptr_t)data + 0x10);
    if (!frame) return;
    Quat* q = (Quat*)(frame + 8);

    const float S = 0.00872665f;
    Quat hasil = Kali(*q, { sinf(puntir * S), 0, 0, cosf(puntir * S) });
    hasil = Kali(hasil, { 0, sinf(miring * S), 0, cosf(miring * S) });
    *q = Kali(hasil, { 0, 0, sinf(depan * S), cosf(depan * S) });
}

static const float TEMPO_LARI = 0.82f;     // kecepatan lari (1.0 = asli, makin kecil makin lambat)
static float lajuHalusLari = 0.0f;

DECL_HOOKv(UpdateAnim, void* clump, float dt, bool onScreen)
{
    void* pemain = FindPlayerPed(-1);
    float tempo = 1.0f;
    if (pemain && clump == ClumpDari(pemain) && !FindPlayerVehicle(-1, false))
        tempo = 1.0f - (1.0f - TEMPO_LARI) * Lembut(2.0f, 4.0f, lajuHalusLari); // jalan tidak ikut melambat
    UpdateAnim(clump, dt * tempo, onScreen);

    void* ped = FindPlayerPed(-1);
    if (!ped || clump != ClumpDari(ped) || dt <= 0.0f) return;
    uintptr_t m = *(uintptr_t*)((uintptr_t)ped + 0x14);
    if (!m) return;
    float* maju = (float*)(m + 0x10);
    float* pos = (float*)(m + 0x30);

    static float x, y, arah, laju, lajuLambat, belok;
    static Pegas condong, miring, lihat;

    float lajuMentah = hypotf(pos[0] - x, pos[1] - y) / dt;
    float arahBaru = atan2f(-maju[0], maju[1]);
    float belokMentah = atan2f(sinf(arahBaru - arah), cosf(arahBaru - arah)) / dt;
    x = pos[0];
    y = pos[1];
    arah = arahBaru;

    if (lajuMentah > 20.0f || FindPlayerVehicle(-1, false))
    {
        laju = lajuLambat = belok = lajuHalusLari = 0;
        condong = miring = lihat = Pegas();
        return;
    }

    // saring dulu biar tidak bergetar
    laju += (lajuMentah - laju) * (1.0f - exp2f(-dt / 0.08f));
    lajuLambat += (laju - lajuLambat) * (1.0f - exp2f(-dt / 0.25f));
    belok += (Batas(belokMentah, 6.0f) - belok) * (1.0f - exp2f(-dt / 0.08f));

    lajuHalusLari += (laju - lajuHalusLari) * (1.0f - exp2f(-dt / 0.3f));

    float gerak = Lembut(0.5f, 3.0f, laju);
    float targetCondong = CONDONG_MAKS * Lembut(1.5f, 6.0f, laju)
                        + Batas((laju - lajuLambat) * CONDONG_GAS * 2.0f, 6.0f);

    float c = condong.Update(targetCondong, WAKTU_BADAN, dt);
    float r = miring.Update(Batas(belok * MIRING_BELOK, 9.0f) * gerak * ARAH_MIRING, WAKTU_BADAN, dt);
    float l = lihat.Update(Batas(belok * LIHAT_BELOK, 20.0f) * ARAH_LIHAT, WAKTU_KEPALA, dt);

    Putar(clump, 2, l * 0.10f, r * 0.55f, c * 0.55f);   // Spine
    Putar(clump, 3, l * 0.20f, r * 0.45f, c * 0.45f);   // Spine1
    Putar(clump, 4, l * 0.35f, -r * 0.25f, -c * 0.25f); // Neck
    Putar(clump, 5, l * 0.35f, -r * 0.25f, -c * 0.25f); // Head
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
