#include <mod/amlmod.h>
#include <stdint.h>
#include <math.h>

MYMOD(com.pengguna.gta5anim, GTA5Anim, 0.7, Pengguna)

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

// ---- Inersialisasi (teknik yang dipakai di motion matching) ----
// Kalau pose tiba-tiba loncat saat ganti animasi, selisihnya disimpan lalu dihilangkan pelan-pelan
static const float BATAS_LONCAT = 22.0f;   // derajat per frame yang dianggap patah
static const float WAKTU_LEBUR = 0.11f;    // makin besar makin lembut peleburannya

static const int TULANG[] = { 1, 2, 3, 4, 5, 22, 23, 32, 33, 41, 42, 51, 52 };
struct Sendi { Quat asli, keluar, selisih; };
static Sendi sendi[13];
static bool adaPose = false;

static float Titik(Quat a, Quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

static void Inersia(void* clump, float dt)
{
    const float cosBatas = cosf(BATAS_LONCAT * 0.00872665f);
    float sisa = exp2f(-dt / WAKTU_LEBUR);

    for (int i = 0; i < 13; i++)
    {
        void* data = CariTulang(clump, TULANG[i]);
        if (!data) continue;
        uintptr_t frame = *(uintptr_t*)((uintptr_t)data + 0x10);
        if (!frame) continue;
        Quat* q = (Quat*)(frame + 8);
        Quat baru = *q;
        Sendi& j = sendi[i];

        if (!adaPose) j.selisih = { 0, 0, 0, 1 };
        else if (fabsf(Titik(baru, j.asli)) < cosBatas)
            j.selisih = Kali({ -baru.x, -baru.y, -baru.z, baru.w }, j.keluar);

        Quat o = j.selisih;
        if (o.w < 0) o = { -o.x, -o.y, -o.z, -o.w };
        o = { o.x * sisa, o.y * sisa, o.z * sisa, 1.0f - (1.0f - o.w) * sisa };
        float n = sqrtf(Titik(o, o));
        j.selisih = { o.x / n, o.y / n, o.z / n, o.w / n };

        j.asli = baru;
        j.keluar = *q = Kali(baru, j.selisih);
    }
    adaPose = true;
}

// ---- Intensitas jalan & lari (1.0 = asli) ----
static const float LENGAN_JALAN = 1.20f, LENGAN_LARI = 1.45f;
static const float KAKI_JALAN = 1.03f,  KAKI_LARI = 1.09f;
static const float BADAN_JALAN = 1.30f, BADAN_LARI = 1.40f;

struct Ayun { int tulang; float jalan, lari; Quat rata; };
static Ayun ayun[] = {
    { 32, LENGAN_JALAN, LENGAN_LARI }, { 22, LENGAN_JALAN, LENGAN_LARI },
    { 33, 1.08f, 1.18f }, { 23, 1.08f, 1.18f },
    { 41, KAKI_JALAN, KAKI_LARI }, { 51, KAKI_JALAN, KAKI_LARI },
    { 42, KAKI_JALAN, KAKI_LARI }, { 52, KAKI_JALAN, KAKI_LARI },
    { 3, BADAN_JALAN, BADAN_LARI },
};
static bool adaRata = false;

// perbesar ayunan tiap tulang dari posisi rata-ratanya
static void Intens(void* clump, float dt, float gerak, float lari)
{
    float ikut = 1.0f - exp2f(-dt / 0.45f);
    for (Ayun& a : ayun)
    {
        void* data = CariTulang(clump, a.tulang);
        if (!data) continue;
        uintptr_t frame = *(uintptr_t*)((uintptr_t)data + 0x10);
        if (!frame) continue;
        Quat* q = (Quat*)(frame + 8);
        Quat p = *q;

        if (!adaRata) a.rata = p;
        if (Titik(p, a.rata) < 0) p = { -p.x, -p.y, -p.z, -p.w };
        Quat r = { a.rata.x + (p.x - a.rata.x) * ikut, a.rata.y + (p.y - a.rata.y) * ikut,
                   a.rata.z + (p.z - a.rata.z) * ikut, a.rata.w + (p.w - a.rata.w) * ikut };
        float n = sqrtf(Titik(r, r));
        a.rata = { r.x / n, r.y / n, r.z / n, r.w / n };

        Quat d = Kali({ -a.rata.x, -a.rata.y, -a.rata.z, a.rata.w }, p);
        if (d.w < 0) d = { -d.x, -d.y, -d.z, -d.w };
        float s = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        if (s < 0.001f) continue;

        float k = 1.0f + (a.jalan + (a.lari - a.jalan) * lari - 1.0f) * gerak;
        float sudut = atan2f(s, d.w) * k;
        float f = sinf(sudut) / s;
        *q = Kali(a.rata, { d.x * f, d.y * f, d.z * f, cosf(sudut) });
    }
    adaRata = true;
}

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
        adaPose = false;
        adaRata = false;
        condong = miring = lihat = Pegas();
        return;
    }

    Inersia(clump, dt);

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

    Intens(clump, dt, gerak, Lembut(2.0f, 4.0f, laju));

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
