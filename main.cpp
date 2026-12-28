#include <mod/amlmod.h>
#include <stdint.h>

MYMOD(com.pengguna.gta5anim, GTA5Anim, 0.1, Pengguna)

#define ANIM_JALAN 0
#define ANIM_LARI 1
#define ANIM_SPRINT 2
#define ANIM_IDLE 3
#define ANIM_GARUK 13 // variasi idle: garuk kepala

// Atur rasa gerakannya di sini (makin kecil = transisi makin halus/berat)
static const float BLEND_GERAK = 3.0f;
static const float BLEND_IDLE = 2.5f;
static const uint32_t JEDA_IDLE_MS = 8000;

void* (*FindPlayerPed)(int);
void* (*FindPlayerVehicle)(int, bool);
uint32_t* waktuGame;

static void* ClumpDari(void* ped) { return *(void**)((uintptr_t)ped + 0x18); }

static float* PosisiDari(void* ped)
{
    uintptr_t matrix = *(uintptr_t*)((uintptr_t)ped + 0x14);
    return matrix ? (float*)(matrix + 0x30) : nullptr;
}

DECL_HOOK(void*, BlendAnimation, void* clump, int grup, int id, float delta)
{
    void* ped = FindPlayerPed(-1);
    if (ped && clump == ClumpDari(ped))
    {
        if (id >= ANIM_JALAN && id <= ANIM_SPRINT && delta > BLEND_GERAK) delta = BLEND_GERAK;
        else if (id == ANIM_IDLE && delta > BLEND_IDLE) delta = BLEND_IDLE;
    }
    return BlendAnimation(clump, grup, id, delta);
}

DECL_HOOKv(PlayerControl, void* self)
{
    PlayerControl(self);
    if (self != FindPlayerPed(-1)) return;

    static float x = 0, y = 0;
    static uint32_t mulaiDiam = 0;

    float* pos = PosisiDari(self);
    void* clump = ClumpDari(self);
    if (!pos || !clump) return;

    float dx = pos[0] - x, dy = pos[1] - y;
    x = pos[0];
    y = pos[1];

    if (FindPlayerVehicle(-1, false) || dx * dx + dy * dy > 0.0001f)
    {
        mulaiDiam = *waktuGame;
        return;
    }
    if (*waktuGame - mulaiDiam > JEDA_IDLE_MS)
    {
        BlendAnimation(clump, 0, ANIM_GARUK, 4.0f);
        mulaiDiam = *waktuGame;
    }
}

ON_MOD_LOAD()
{
    void* game = aml->GetLibHandle("libGTASA.so");
    if (!game) return;

    FindPlayerPed = (void* (*)(int))aml->GetSym(game, "_Z13FindPlayerPedi");
    FindPlayerVehicle = (void* (*)(int, bool))aml->GetSym(game, "_Z17FindPlayerVehicleib");
    waktuGame = (uint32_t*)aml->GetSym(game, "_ZN6CTimer22m_snTimeInMillisecondsE");
    void* blend = (void*)aml->GetSym(game, "_ZN12CAnimManager14BlendAnimationEP7RpClump12AssocGroupId11AnimationIdf");
    void* control = (void*)aml->GetSym(game, "_ZN10CPlayerPed14ProcessControlEv");
    if (!FindPlayerPed || !FindPlayerVehicle || !waktuGame || !blend || !control) return;

    HOOK(BlendAnimation, blend);
    HOOK(PlayerControl, control);
}
