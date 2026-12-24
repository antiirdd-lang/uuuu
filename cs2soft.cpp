// ═══════════════════════════════════════════════════════════════════════
//  cs2soft.cpp — ПОЛНЫЙ external-софт под CS2 + HUD (Win11 x64)
//  Сборка: cl /std:c++20 /EHsc cs2soft.cpp /link user32.lib gdi32.lib
//  Запуск от администратора. Игра должна быть запущена.
// ═══════════════════════════════════════════════════════════════════════

#include <windows.h>
#include <tlhelp32.h>
#include <thread>
#include <atomic>
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstring>

// ═══════════════════════════════════════════════════════════════════════
//  ОФФСЕТЫ — правь ТОЛЬКО этот блок после патча игры
// ═══════════════════════════════════════════════════════════════════════
namespace off {
    constexpr uintptr_t dwEntityList      = 0x1A2B3C4; // client.dll
    constexpr uintptr_t dwLocalPlayerPawn = 0x17F0D80;
    constexpr uintptr_t dwViewMatrix      = 0x1A5F0A0;

    constexpr uintptr_t m_iHealth         = 0x344;
    constexpr uintptr_t m_iTeamNum        = 0x3E3;
    constexpr uintptr_t m_pGameSceneNode  = 0x328;
    constexpr uintptr_t m_modelState      = 0x190;
    constexpr uintptr_t m_bDormant        = 0xED;
    constexpr uintptr_t m_vecOrigin       = 0x1340;
    constexpr uintptr_t m_szName          = 0x7C0;

    constexpr uintptr_t ENTITY_LIST_OFFSET = 0x10;
    constexpr uintptr_t ENTITY_STRIDE      = 0x78;
    constexpr uintptr_t BONE_ARRAY_OFFSET  = 0x80;

    constexpr int MAX_PLAYERS = 64;
}

namespace bone {
    constexpr int PELVIS     = 0;
    constexpr int SPINE0     = 1;
    constexpr int SPINE1     = 2;
    constexpr int SPINE2     = 3;
    constexpr int CHEST      = 4;
    constexpr int NECK       = 5;
    constexpr int HEAD       = 6;
    constexpr int R_CLAV     = 7;
    constexpr int L_CLAV     = 8;
    constexpr int R_UPPERARM = 9;
    constexpr int L_UPPERARM = 10;
    constexpr int R_FOREARM  = 11;
    constexpr int L_FOREARM  = 12;
    constexpr int R_HAND     = 13;
    constexpr int L_HAND     = 14;
    constexpr int R_THIGH    = 15;
    constexpr int L_THIGH    = 16;
    constexpr int R_CALF     = 17;
    constexpr int L_CALF     = 18;
    constexpr int R_FOOT     = 19;
    constexpr int L_FOOT     = 20;
}

struct Config {
    std::atomic<bool> esp{ true };
    std::atomic<bool> espBox{ true };
    std::atomic<bool> espHealth{ true };
    std::atomic<bool> espSkeleton{ true };
    std::atomic<bool> espName{ true };
    std::atomic<bool> espDistance{ true };
    std::atomic<bool> espLine{ false };
    std::atomic<bool> hud{ true };

    std::atomic<bool> aimbot{ false };
    std::atomic<bool> triggerbot{ false };

    float aimFov     = 120.0f;
    float aimSmooth  = 0.35f;
    int   aimKey     = VK_RBUTTON;
    int   triggerKey = VK_MENU;

    bool teamCheck = true;
    bool drawFov   = true;
} cfg;

struct Vec2 { float x, y; };
struct Vec3 { float x, y, z; };
struct Mat4 { float m[4][4]; };

static bool WorldToScreen(const Mat4& vm, const Vec3& p, int w, int h, Vec2& out) {
    float cx = p.x * vm.m[0][0] + p.y * vm.m[1][0] + p.z * vm.m[2][0] + vm.m[3][0];
    float cy = p.x * vm.m[0][1] + p.y * vm.m[1][1] + p.z * vm.m[2][1] + vm.m[3][1];
    float cw = p.x * vm.m[0][3] + p.y * vm.m[1][3] + p.z * vm.m[2][3] + vm.m[3][3];

    if (cw < 0.01f) return false;

    float inv = 1.0f / cw;
    out.x = (w * 0.5f) * (1.0f + cx * inv);
    out.y = (h * 0.5f) * (1.0f - cy * inv);
    return true;
}

static inline float VecDist(const Vec3& a, const Vec3& b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

class Mem {
public:
    HANDLE    hProc{};
    DWORD     pid{};
    uintptr_t clientBase{};

    bool Attach(const wchar_t* name) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32W pe{ sizeof(pe) };
        if (Process32FirstW(snap, &pe)) {
            do {
                if (!_wcsicmp(pe.szExeFile, name)) { pid = pe.th32ProcessID; break; }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        if (!pid) return false;

        hProc = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid);
        if (!hProc) return false;

        clientBase = ModuleBase(L"client.dll");
        return clientBase != 0;
    }

    uintptr_t ModuleBase(const wchar_t* mod) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        MODULEENTRY32W me{ sizeof(me) };
        uintptr_t base = 0;
        if (Module32FirstW(snap, &me)) {
            do {
                if (!_wcsicmp(me.szModule, mod)) { base = (uintptr_t)me.modBaseAddr; break; }
            } while (Module32NextW(snap, &me));
        }
        CloseHandle(snap);
        return base;
    }

    template<typename T>
    T Read(uintptr_t addr) const {
        T v{};
        if (addr < 0x10000) return v;
        ReadProcessMemory(hProc, (LPCVOID)addr, &v, sizeof(T), nullptr);
        return v;
    }

    bool ReadBuf(uintptr_t addr, void* buf, size_t sz) const {
        if (addr < 0x10000) return false;
        return ReadProcessMemory(hProc, (LPCVOID)addr, buf, sz, nullptr) != 0;
    }
};

struct Player {
    int   health{};
    int   team{};
    char  name[32]{};
    bool  hasName{ false };
    bool  hasBones{ false };
    Vec3  origin{};
    Vec3  head{};
    Vec3  feet{};
    Vec3  bones[128]{};
};

struct Shared {
    std::atomic<bool>   running{ true };
    std::atomic<int>    screenW{ 1920 };
    std::atomic<int>    screenH{ 1080 };
    std::atomic<int>    fps{ 0 };
    std::atomic<int>    entityCount{ 0 };
    std::atomic<bool>   cs2Alive{ true };
    CRITICAL_SECTION    lock{};
    std::vector<Player> players;
    Mat4                view{};
    Vec3                localPos{};
    int                 localTeam{ 0 };
} g;

static void DataThread(Mem* mem) {
    while (g.running) {
        uintptr_t localPawn = mem->Read<uintptr_t>(mem->clientBase + off::dwLocalPlayerPawn);
        if (!localPawn) {
            g.cs2Alive = false;
            Sleep(50);
            continue;
        }
        g.cs2Alive = true;

        int  localTeam = mem->Read<int>(localPawn + off::m_iTeamNum);
        Vec3 localPos  = mem->Read<Vec3>(localPawn + off::m_vecOrigin);
        Mat4 view      = mem->Read<Mat4>(mem->clientBase + off::dwViewMatrix);

        std::vector<Player> fresh;
        fresh.reserve(off::MAX_PLAYERS);

        uintptr_t list = mem->Read<uintptr_t>(mem->clientBase + off::dwEntityList);
        if (list) {
            for (int i = 0; i < off::MAX_PLAYERS; ++i) {
                uintptr_t entry = mem->Read<uintptr_t>(
                    list + off::ENTITY_LIST_OFFSET + (uintptr_t)i * off::ENTITY_STRIDE);
                if (!entry) continue;

                uintptr_t pawn = mem->Read<uintptr_t>(entry);
                if (!pawn || pawn == localPawn) continue;
                if (mem->Read<uint8_t>(pawn + off::m_bDormant)) continue;

                int hp = mem->Read<int>(pawn + off::m_iHealth);
                if (hp <= 0 || hp > 100) continue;

                uintptr_t node = mem->Read<uintptr_t>(pawn + off::m_pGameSceneNode);
                if (!node) continue;

                uintptr_t model  = mem->Read<uintptr_t>(node + off::m_modelState);
                Vec3      origin = mem->Read<Vec3>(pawn + off::m_vecOrigin);

                Player p{};
                p.health = hp;
                p.team   = mem->Read<int>(pawn + off::m_iTeamNum);
                p.origin = origin;

                uintptr_t namePtr = mem->Read<uintptr_t>(pawn + off::m_szName);
                if (namePtr) {
                    char buf[32]{};
                    if (mem->ReadBuf(namePtr, buf, 31)) {
                        buf[31] = 0;
                        if (buf[0] >= 0x20 && buf[0] < 0x7F) {
                            strncpy_s(p.name, buf, _TRUNCATE);
                            p.hasName = true;
                        }
                    }
                }

                uintptr_t bones = mem->Read<uintptr_t>(model + off::BONE_ARRAY_OFFSET);
                if (bones && mem->ReadBuf(bones, p.bones, sizeof(p.bones))) {
                    p.hasBones = true;
                    p.head = p.bones[bone::HEAD];
                    p.feet = p.bones[bone::L_FOOT];
                }
                if (!p.hasBones) {
                    p.head = { origin.x, origin.y, origin.z + 64.0f };
                    p.feet = { origin.x, origin.y, origin.z - 36.0f };
                }

                fresh.push_back(p);
            }
        }

        EnterCriticalSection(&g.lock);
        g.localTeam   = localTeam;
        g.localPos    = localPos;
        g.view        = view;
        g.entityCount = (int)fresh.size();
        g.players.swap(fresh);
        LeaveCriticalSection(&g.lock);

        Sleep(6);
    }
}

static void AimThread() {
    while (g.running) {
        if (!cfg.aimbot) { Sleep(4); continue; }
        if (!(GetAsyncKeyState(cfg.aimKey) & 0x8000)) { Sleep(2); continue; }

        const int sw = g.screenW;
        const int sh = g.screenH;
        const float cx = sw * 0.5f;
        const float cy = sh * 0.5f;

        Vec2  best{};
        float bestDist = cfg.aimFov * cfg.aimFov;
        bool  found = false;

        EnterCriticalSection(&g.lock);
        Mat4 view  = g.view;
        int  lteam = g.localTeam;
        for (const auto& p : g.players) {
            if (cfg.teamCheck && p.team == lteam) continue;
            Vec3 target = p.hasBones ? p.bones[bone::HEAD] : p.head;
            Vec2 s{};
            if (!WorldToScreen(view, target, sw, sh, s)) continue;
            float dx = s.x - cx;
            float dy = s.y - cy;
            float d  = dx * dx + dy * dy;
            if (d < bestDist) { bestDist = d; best = s; found = true; }
        }
        LeaveCriticalSection(&g.lock);

        if (found) {
            float dx = (best.x - cx) * cfg.aimSmooth;
            float dy = (best.y - cy) * cfg.aimSmooth;
            mouse_event(MOUSEEVENTF_MOVE, (LONG)dx, (LONG)dy, 0, 0);
        }
        Sleep(6);
    }
}

static void TriggerThread() {
    while (g.running) {
        if (!cfg.triggerbot) { Sleep(6); continue; }
        if (!(GetAsyncKeyState(cfg.triggerKey) & 0x8000)) { Sleep(2); continue; }

        const int sw = g.screenW;
        const int sh = g.screenH;
        const float cx = sw * 0.5f;
        const float cy = sh * 0.5f;

        bool onTarget = false;

        EnterCriticalSection(&g.lock);
        Mat4 view  = g.view;
        int  lteam = g.localTeam;
        for (const auto& p : g.players) {
            if (cfg.teamCheck && p.team == lteam) continue;

            Vec3 head  = p.hasBones ? p.bones[bone::HEAD]  : p.head;
            Vec3 chest = p.hasBones ? p.bones[bone::CHEST] : p.origin;
            Vec2 hs{}, cs{};
            if (!WorldToScreen(view, head, sw, sh, hs)) continue;
            if (!WorldToScreen(view, chest, sw, sh, cs)) continue;

            float dx = hs.x - cx, dy = hs.y - cy;
            if (dx * dx + dy * dy < 18.0f * 18.0f) { onTarget = true; break; }
            dx = cs.x - cx; dy = cs.y - cy;
            if (dx * dx + dy * dy < 22.0f * 22.0f) { onTarget = true; break; }
        }
        LeaveCriticalSection(&g.lock);

        if (onTarget) {
            mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            Sleep(18);
            mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            Sleep(40);
        } else {
            Sleep(6);
        }
    }
}

static inline void DrawLine(HDC dc, int x1, int y1, int x2, int y2) {
    MoveToEx(dc, x1, y1, nullptr);
    LineTo(dc, x2, y2);
}

static void DrawSkeleton(HDC dc, const Mat4& vm, const Player& p, int sw, int sh) {
    if (!p.hasBones) return;

    auto proj = [&](int idx, Vec2& out) -> bool {
        return WorldToScreen(vm, p.bones[idx], sw, sh, out);
    };

    struct Seg { int a, b; };
    static const Seg segs[] = {
        { bone::HEAD,       bone::NECK        },
        { bone::NECK,       bone::CHEST       },
        { bone::CHEST,      bone::SPINE2      },
        { bone::SPINE2,     bone::SPINE1      },
        { bone::SPINE1,     bone::PELVIS      },
        { bone::NECK,       bone::R_CLAV      },
        { bone::NECK,       bone::L_CLAV      },
        { bone::R_CLAV,     bone::R_UPPERARM  },
        { bone::R_UPPERARM, bone::R_FOREARM   },
        { bone::R_FOREARM,  bone::R_HAND      },
        { bone::L_CLAV,     bone::L_UPPERARM  },
        { bone::L_UPPERARM, bone::L_FOREARM   },
        { bone::L_FOREARM,  bone::L_HAND      },
        { bone::PELVIS,     bone::R_THIGH     },
        { bone::PELVIS,     bone::L_THIGH     },
        { bone::R_THIGH,    bone::R_CALF      },
        { bone::R_CALF,     bone::R_FOOT      },
        { bone::L_THIGH,    bone::L_CALF      },
        { bone::L_CALF,     bone::L_FOOT      },
    };

    for (const auto& s : segs) {
        Vec2 a{}, b{};
        if (!proj(s.a, a) || !proj(s.b, b)) continue;
        DrawLine(dc, (int)a.x, (int)a.y, (int)b.x, (int)b.y);
    }
}

static void DrawHud(HDC dc, int sw, int sh, int fps) {
    const int padX = 16;
    const int padY = 14;
    const int lineH = 20;

    struct Row {
        const char* label;
        bool        state;
        const char* key;
    };

    const Row rows[] = {
        { "ESP",        cfg.esp.load(),         "INS" },
        { "Aimbot",     cfg.aimbot.load(),      "DEL" },
        { "Triggerbot", cfg.triggerbot.load(),  "HOM" },
        { "Box",        cfg.espBox.load(),      "F5"  },
        { "Health",     cfg.espHealth.load(),   "F6"  },
        { "Skeleton",   cfg.espSkeleton.load(), "F1"  },
        { "Names",      cfg.espName.load(),     "F2"  },
        { "Distance",   cfg.espDistance.load(), "F3"  },
        { "Line",       cfg.espLine.load(),     "F4"  },
        { "HUD",        cfg.hud.load(),         "F7"  },
    };
    const int rowCount = (int)(sizeof(rows) / sizeof(rows[0]));

    int panelH = padY * 2 + (rowCount + 5) * lineH;

    RECT bg = { padX - 8, padY - 8, padX + 260, padY + panelH };
    HBRUSH brPanel  = CreateSolidBrush(RGB(18, 18, 22));
    HBRUSH brBorder = CreateSolidBrush(RGB(0, 255, 130));
    FrameRect(dc, &bg, brBorder);
    FillRect(dc, &bg, brPanel);
    DeleteObject(brPanel);
    DeleteObject(brBorder);

    int x = padX;
    int y = padY;

    SetTextColor(dc, RGB(0, 255, 130));
    TextOutA(dc, x, y, "ENI CS2 // HUD", 14);
    y += lineH;

    char info[64];
    sprintf_s(info, "FPS: %d   Entities: %d", fps, g.entityCount.load());
    SetTextColor(dc, RGB(180, 180, 180));
    TextOutA(dc, x, y, info, (int)strlen(info));
    y += lineH;

    HPEN penSep = CreatePen(PS_SOLID, 1, RGB(60, 60, 70));
    SelectObject(dc, penSep);
    MoveToEx(dc, x, y + 4, nullptr);
    LineTo(dc, padX + 250, y + 4);
    DeleteObject(penSep);
    y += lineH;

    for (int i = 0; i < rowCount; ++i) {
        char buf[64];
        const char* tag = rows[i].state ? "[ON ]" : "[OFF]";
        sprintf_s(buf, "%s %-11s %s", tag, rows[i].label, rows[i].key);
        SetTextColor(dc, rows[i].state ? RGB(0, 255, 130) : RGB(120, 120, 120));
        TextOutA(dc, x, y, buf, (int)strlen(buf));
        y += lineH;
    }

    y += 4;
    char aimBuf[64];
    sprintf_s(aimBuf, "FOV: %.0f  Smooth: %.2f", cfg.aimFov, cfg.aimSmooth);
    SetTextColor(dc, RGB(200, 200, 100));
    TextOutA(dc, x, y, aimBuf, (int)strlen(aimBuf));
    y += lineH;

    sprintf_s(aimBuf, "TeamCheck: %s", cfg.teamCheck ? "ON" : "OFF");
    SetTextColor(dc, RGB(160, 160, 160));
    TextOutA(dc, x, y, aimBuf, (int)strlen(aimBuf));
}

static void RenderLoop() {
    const int sw = g.screenW;
    const int sh = g.screenH;

    HDC     screenDC = GetDC(nullptr);
    HDC     memDC    = CreateCompatibleDC(screenDC);
    HBITMAP bmp      = CreateCompatibleBitmap(screenDC, sw, sh);
    SelectObject(memDC, bmp);

    HPEN penBox     = CreatePen(PS_SOLID, 2, RGB(0, 255, 130));
    HPEN penSkel    = CreatePen(PS_SOLID, 1, RGB(255, 220, 0));
    HPEN penFov     = CreatePen(PS_SOLID, 1, RGB(120, 120, 120));
    HPEN penLine    = CreatePen(PS_SOLID, 1, RGB(255, 80, 80));
    HBRUSH brHealth = CreateSolidBrush(RGB(60, 220, 90));
    HBRUSH brBack   = CreateSolidBrush(RGB(40, 40, 40));
    HFONT font = CreateFontW(14, 0, 0, 0, FW_BOLD, 0, 0, 0,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH, L"Consolas");
    SelectObject(memDC, font);
    SetBkMode(memDC, TRANSPARENT);

    int fps = 0;
    int frameCount = 0;
    DWORD lastFpsTick = GetTickCount();

    while (g.running) {
        if (GetAsyncKeyState(VK_END) & 0x8000) { g.running = false; break; }

        frameCount++;
        DWORD now = GetTickCount();
        if (now - lastFpsTick >= 500) {
            fps = frameCount * 2;
            frameCount = 0;
            lastFpsTick = now;
            g.fps = fps;
        }

        PatBlt(memDC, 0, 0, sw, sh, BLACKNESS);

        if (cfg.esp) {
            EnterCriticalSection(&g.lock);
            std::vector<Player> players = g.players;
            Mat4 view  = g.view;
            Vec3 local = g.localPos;
            int  lteam = g.localTeam;
            LeaveCriticalSection(&g.lock);

            for (const auto& p : players) {
                if (cfg.teamCheck && p.team == lteam) continue;

                Vec2 hs{}, fs{};
                if (!WorldToScreen(view, p.head, sw, sh, hs)) continue;
                if (!WorldToScreen(view, p.feet, sw, sh, fs)) continue;

                float height = fs.y - hs.y;
                if (height < 4.0f || height > 1400.0f) continue;
                float width = height * 0.42f;
                float x = hs.x - width * 0.5f;
                float y = hs.y;

                if (cfg.espBox) {
                    SelectObject(memDC, penBox);
                    SelectObject(memDC, GetStockObject(NULL_BRUSH));
                    Rectangle(memDC, (int)x, (int)y, (int)(x + width), (int)(y + height));
                }

                if (cfg.espHealth) {
                    RECT bg = { (int)x - 6, (int)y, (int)x - 2, (int)(y + height) };
                    FillRect(memDC, &bg, brBack);
                    int hH = (int)(height * (p.health / 100.0f));
                    RECT hb = { (int)x - 6, (int)(y + height - hH),
                               (int)x - 2, (int)(y + height) };
                    FillRect(memDC, &hb, brHealth);
                }

                if (cfg.espSkeleton) {
                    SelectObject(memDC, penSkel);
                    DrawSkeleton(memDC, view, p, sw, sh);
                }

                if (cfg.espLine) {
                    SelectObject(memDC, penLine);
                    DrawLine(memDC, sw / 2, sh / 2, (int)hs.x, (int)hs.y);
                }

                int textY = (int)y - 16;
                if (cfg.espName && p.hasName) {
                    SetTextColor(memDC, RGB(235, 235, 235));
                    TextOutA(memDC, (int)x, textY, p.name, (int)strlen(p.name));
                    textY -= 16;
                }
                if (cfg.espDistance) {
                    float dist = VecDist(p.origin, local) / 100.0f;
                    char label[32];
                    sprintf_s(label, "%.0fm", dist);
                    SetTextColor(memDC, RGB(180, 180, 180));
                    TextOutA(memDC, (int)x, textY, label, (int)strlen(label));
                }
            }
        }

        if (cfg.aimbot && cfg.drawFov) {
            SelectObject(memDC, penFov);
            SelectObject(memDC, GetStockObject(NULL_BRUSH));
            int r = (int)cfg.aimFov;
            Ellipse(memDC, sw / 2 - r, sh / 2 - r, sw / 2 + r, sh / 2 + r);
        }

        if (cfg.hud) {
            DrawHud(memDC, sw, sh, fps);
        }

        BitBlt(screenDC, 0, 0, sw, sh, memDC, 0, 0, SRCCOPY);
        Sleep(8);
    }

    DeleteObject(penBox);
 
