#include <mod/amlmod.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

MYMOD(net.gw.sansmoke, SanSmoke, 0.2, gw)

struct CVector { float x, y, z; };
struct CRect { float left, top, right, bottom; };
struct CRGBA { uint8_t r, g, b, a; };
struct RsGlobalT { const char* name; int w, h; };

static void (*DrawRect)(const CRect&, const CRGBA&);
static void* (*FindPlayerPed)(int);
static int (*GetPedRef)(void*);
static void (*ScriptInit)(void*);
static char (*ProcessOne)(void*);
static RsGlobalT* rs;

static const int CIG_MODEL = 1485;

static bool wantToggle = false, smoking = false;
static CVector startPos;

static bool throwing = false, inHand = false, onGround = false;
static double stopAt = 0, nextPuff = 0;
static CVector fallFrom, fallTo;

static double Now() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

// script tiruan buat jalanin opcode (layout 32-bit)
alignas(8) static uint8_t script[512];
static uint8_t code[128];
static int len = 0;

static void Log(const char* text, const char* mode) {
    FILE* f = fopen("/sdcard/Android/data/com.rockstargames.gtasa/files/sansmoke.txt", mode);
    if (f) { fprintf(f, "%s\n", text); fclose(f); }
}

static void Put(const void* d, int n) { memcpy(code + len, d, n); len += n; }
static void Op(uint16_t op) { len = 0; Put(&op, 2); }
static void I(int32_t v) { code[len++] = 0x01; Put(&v, 4); }
static void F(float v) { code[len++] = 0x06; Put(&v, 4); }
static void S(const char* s) {
    uint8_t n = (uint8_t)strlen(s);
    code[len++] = 0x0E; code[len++] = n; Put(s, n);
}
static void Var(uint16_t i) { code[len++] = 0x03; Put(&i, 2); }
static void Run() {
    *(uint8_t**)(script + 0x10) = code;
    *(uint8_t**)(script + 0x14) = code;
    ProcessOne(script);
}

static CVector Position(const void* e) {
    const uint8_t* base = (const uint8_t*)e;
    const uint8_t* matrix = *(const uint8_t* const*)(base + 0x14);
    return matrix ? *(const CVector*)(matrix + 0x30) : *(const CVector*)(base + 0x04);
}

// var: 0 = rokok, 1 = asap rokok, 2 & 4 = hembusan, 3 = puntung
static void KillFx(uint16_t v) { Op(0x0650); Var(v); Run(); }

static void Puff(int ped, uint16_t v, float x) {
    Op(0x0669); S("exhale"); I(ped); F(x); F(0.18f); F(0.65f); I(1); Var(v); Run();
    Op(0x064C); Var(v); Run();
}

static void RemoveButt() {
    if (!onGround) return;
    Op(0x0108); Var(3); Run();
    onGround = false;
}

static void Start(void* me) {
    int ped = GetPedRef(me);
    startPos = Position(me);
    RemoveButt();

    Op(0x0247); I(CIG_MODEL); Run();          // minta model rokok
    Op(0x04ED); S("SMOKING"); Run();          // minta animasi
    Op(0x038B); Run();                        // load sekarang

    Op(0x0107); I(CIG_MODEL); F(startPos.x); F(startPos.y); F(startPos.z); Var(0); Run();
    Op(0x070A); I(ped); Var(0); F(0); F(0); F(0); I(6); I(16);
    S("NULL"); S("NULL"); I(-1); Run();       // tempel ke tangan kanan
    Op(0x0605); I(ped); S("M_SMK_DRAG"); S("SMOKING");
    F(4.0f); I(1); I(0); I(0); I(0); I(-1); Run();

    // asap terus-menerus di ujung rokok
    Op(0x066D); S("cigarette_smoke"); Var(0); F(0); F(0); F(0); I(1); Var(1); Run();
    Op(0x064C); Var(1); Run();

    nextPuff = Now() + 1.5;
    inHand = true;
    smoking = true;
}

static void RemoveHeld() {
    if (!inHand) return;
    KillFx(1);
    Op(0x0108); Var(0); Run();
    inHand = false;
}

static void Finish(void* me) {
    Op(0x0687); I(GetPedRef(me)); Run();
    RemoveHeld();
    smoking = false;
    throwing = false;
}

// mulai animasi buang rokok
static void Throw(void* me) {
    Op(0x0605); I(GetPedRef(me)); S("M_SMK_OUT"); S("SMOKING");
    F(4.0f); I(0); I(0); I(0); I(0); I(-1); Run();
    throwing = true;
    stopAt = Now();
}

// puntung lepas dari tangan lalu jatuh ke depan CJ
static void DropButt(void* me) {
    const uint8_t* matrix = *(const uint8_t* const*)((const uint8_t*)me + 0x14);
    CVector fwd = { 0, 1, 0 };
    if (matrix) fwd = *(const CVector*)(matrix + 0x10);
    CVector p = Position(me);
    fallFrom = { p.x + fwd.x * 0.35f, p.y + fwd.y * 0.35f, p.z + 0.2f };
    fallTo = { p.x + fwd.x * 1.1f, p.y + fwd.y * 1.1f, p.z - 0.97f };
    RemoveHeld();
    Op(0x0107); I(CIG_MODEL); F(fallFrom.x); F(fallFrom.y); F(fallFrom.z); Var(3); Run();
    Op(0x0382); Var(3); I(0); Run();          // tanpa collision
    onGround = true;
}

static void Update(void* me) {
    double now = Now();
    if (smoking && !throwing && now >= nextPuff) {
        int ped = GetPedRef(me);
        if (nextPuff > 0) { Puff(ped, 2, -0.03f); Puff(ped, 4, 0.03f); }
        nextPuff = now + 2.5;
    }
    if (throwing && inHand && now - stopAt >= 0.9) DropButt(me);
    if (throwing && now - stopAt >= 2.0) Finish(me);

    if (onGround) {
        float t = (float)((now - stopAt - 0.9) / 0.5);
        if (t > 1.0f) t = 1.0f;
        float x = fallFrom.x + (fallTo.x - fallFrom.x) * t;
        float y = fallFrom.y + (fallTo.y - fallFrom.y) * t;
        float z = fallFrom.z + (fallTo.z - fallFrom.z) * t * t;
        Op(0x01BC); Var(3); F(x); F(y); F(z); Run();
        if (now - stopAt >= 6.0) RemoveButt();
    }
}

static CRect Button() {
    float w = (float)rs->w, h = (float)rs->h;
    float s = h * 0.09f;
    CRect r = { w * 0.98f - s, h * 0.28f, w * 0.98f, h * 0.28f + s };
    return r;
}

DECL_HOOKv(TouchEvent, int type, int finger, int x, int y) {
    if (type == 2) {                          // 2 = jari nempel
        CRect r = Button();
        if (x >= r.left && x <= r.right && y >= r.top && y <= r.bottom) wantToggle = true;
    }
    TouchEvent(type, finger, x, y);
}

DECL_HOOKv(GameProcess) {
    GameProcess();
    void* me = FindPlayerPed(-1);
    if (!me) { smoking = throwing = inHand = onGround = wantToggle = false; return; }

    if (smoking) {
        CVector p = Position(me);
        float dx = p.x - startPos.x, dy = p.y - startPos.y;
        if (dx * dx + dy * dy > 1.0f) Finish(me);   // gerak jauh = batal
    }
    if (wantToggle) {
        wantToggle = false;
        if (!smoking) Start(me);
        else if (!throwing) Throw(me);
    }
    Update(me);
}

DECL_HOOKv(HudDraw) {
    HudDraw();
    CRect r = Button();
    CRGBA bg = { 0, 0, 0, 120 };
    DrawRect(r, bg);
    // gambar rokok sederhana di tombol
    float s = r.right - r.left;
    CRect body = { r.left + s * 0.15f, r.top + s * 0.43f, r.left + s * 0.68f, r.top + s * 0.57f };
    CRect tip = { body.right, body.top, r.left + s * 0.85f, body.bottom };
    CRGBA white = { 255, 255, 255, 255 };
    CRGBA orange = { 230, 130, 40, 255 };
    DrawRect(body, white);
    DrawRect(tip, orange);
}

extern "C" void OnModLoad() {
    Log("loaded 0.2", "w");
    void* lib = aml->GetLibHandle("libGTASA.so");
    if (!lib) { Log("lib tidak ketemu", "a"); return; }

    DrawRect = (void (*)(const CRect&, const CRGBA&))
        aml->GetSym(lib, "_ZN9CSprite2d8DrawRectERK5CRectRK5CRGBA");
    FindPlayerPed = (void* (*)(int))aml->GetSym(lib, "_Z13FindPlayerPedi");
    GetPedRef = (int (*)(void*))aml->GetSym(lib, "_ZN6CPools9GetPedRefEP4CPed");
    ScriptInit = (void (*)(void*))aml->GetSym(lib, "_ZN14CRunningScript4InitEv");
    ProcessOne = (char (*)(void*))aml->GetSym(lib, "_ZN14CRunningScript17ProcessOneCommandEv");
    rs = (RsGlobalT*)aml->GetSym(lib, "RsGlobal");
    void* touch = (void*)aml->GetSym(lib, "_Z14AND_TouchEventiiii");
    void* process = (void*)aml->GetSym(lib, "_ZN5CGame7ProcessEv");
    void* hud = (void*)aml->GetSym(lib, "_ZN4CHud4DrawEv");

    if (!DrawRect || !FindPlayerPed || !GetPedRef || !ScriptInit || !ProcessOne ||
        !rs || !touch || !process || !hud) {
        Log("fungsi tidak ketemu", "a");
        return;
    }
    ScriptInit(script);
    HOOK(TouchEvent, touch);
    HOOK(GameProcess, process);
    HOOK(HudDraw, hud);
    Log("hook terpasang", "a");
}
