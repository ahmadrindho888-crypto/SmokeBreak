#include <mod/amlmod.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

MYMOD(net.gw.sansmoke, SanSmoke, 0.1, gw)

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

static void Start(void* me) {
    int ped = GetPedRef(me);
    startPos = Position(me);

    Op(0x0247); I(CIG_MODEL); Run();          // minta model rokok
    Op(0x04ED); S("SMOKING"); Run();          // minta animasi
    Op(0x038B); Run();                        // load sekarang

    Op(0x0107); I(CIG_MODEL); F(startPos.x); F(startPos.y); F(startPos.z); Var(0); Run();
    Op(0x070A); I(ped); Var(0); F(0); F(0); F(0); I(6); I(16);
    S("NULL"); S("NULL"); I(-1); Run();       // tempel ke tangan kanan
    Op(0x0605); I(ped); S("M_SMK_DRAG"); S("SMOKING");
    F(4.0f); I(1); I(0); I(0); I(0); I(-1); Run();
    smoking = true;
}

static void Stop(void* me) {
    Op(0x0687); I(GetPedRef(me)); Run();      // hentikan animasi
    Op(0x0108); Var(0); Run();                // hapus rokok
    Op(0x0249); I(CIG_MODEL); Run();
    Op(0x04EF); S("SMOKING"); Run();
    smoking = false;
}

static CRect Button() {
    float w = (float)rs->w, h = (float)rs->h;
    float s = h * 0.09f;
    CRect r = { w * 0.02f, h * 0.45f, w * 0.02f + s, h * 0.45f + s };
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
    if (!me) { smoking = false; wantToggle = false; return; }

    if (smoking) {
        CVector p = Position(me);
        float dx = p.x - startPos.x, dy = p.y - startPos.y;
        if (dx * dx + dy * dy > 1.0f) Stop(me);   // gerak jauh = batal
    }
    if (wantToggle) {
        wantToggle = false;
        if (smoking) Stop(me); else Start(me);
    }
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
    Log("loaded 0.1", "w");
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
