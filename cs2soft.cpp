// cs2soft.cpp — CS2 external, compact
#include <windows.h>
#include <tlhelp32.h>
#include <thread>
#include <atomic>
#include <vector>
#include <cmath>
#include <cstdio>

namespace off {
constexpr uintptr_t dwEntityList=0x1A2B3C4, dwLocalPlayerPawn=0x17F0D80, dwViewMatrix=0x1A5F0A0;
constexpr uintptr_t m_iHealth=0x344, m_iTeamNum=0x3E3, m_vecOrigin=0x1340, m_bDormant=0xED;
constexpr uintptr_t EL_OFF=0x10, EL_STRIDE=0x78;
}

struct Vec3{float x,y,z;};
struct Vec2{float x,y;};
struct Mat4{float m[4][4];};

struct Config {
    std::atomic<bool> esp{true}, aimbot{false}, teamCheck{true};
    float fov=120.f, smooth=0.35f;
} cfg;

struct Player { int hp{}, team{}; Vec3 origin{}; };
struct Shared {
    std::atomic<bool> run{true};
    std::atomic<int> sw{1920}, sh{1080};
    CRITICAL_SECTION lock{};
    std::vector<Player> pl;
    Mat4 view{};
    Vec3 local{};
    int lteam{};
} g;

static bool W2S(const Mat4& vm, const Vec3& p, int w, int h, Vec2& o){
    float x=p.x*vm.m[0][0]+p.y*vm.m[1][0]+p.z*vm.m[2][0]+vm.m[3][0];
    float y=p.x*vm.m[0][1]+p.y*vm.m[1][1]+p.z*vm.m[2][1]+vm.m[3][1];
    float z=p.x*vm.m[0][3]+p.y*vm.m[1][3]+p.z*vm.m[2][3]+vm.m[3][3];
    if(z<0.01f) return false;
    float inv=1.f/z;
    o.x=(w*0.5f)*(1.f+x*inv);
    o.y=(h*0.5f)*(1.f-y*inv);
    return true;
}

class Mem {
public:
    HANDLE h{}; DWORD pid{}; uintptr_t base{};
    bool Attach(const wchar_t* name){
        HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
        PROCESSENTRY32W pe{sizeof(pe)};
        if(Process32FirstW(s,&pe)) do { if(!_wcsicmp(pe.szExeFile,name)){pid=pe.th32ProcessID;break;} } while(Process32NextW(s,&pe));
        CloseHandle(s);
        if(!pid) return false;
        h=OpenProcess(PROCESS_VM_READ|PROCESS_QUERY_INFORMATION,FALSE,pid);
        if(!h) return false;
        HANDLE sm=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
        MODULEENTRY32W me{sizeof(me)};
        if(Module32FirstW(sm,&me)) do { if(!_wcsicmp(me.szModule,L"client.dll")){base=(uintptr_t)me.modBaseAddr;break;} } while(Module32NextW(sm,&me));
        CloseHandle(sm);
        return base!=0;
    }
    template<typename T> T R(uintptr_t a) const { T v{}; if(a<0x10000) return v; ReadProcessMemory(h,(LPCVOID)a,&v,sizeof(T),nullptr); return v; }
};

static void DataThread(Mem* m){
    while(g.run){
        uintptr_t lp=m->R<uintptr_t>(m->base+off::dwLocalPlayerPawn);
        if(!lp){Sleep(50);continue;}
        int lteam=m->R<int>(lp+off::m_iTeamNum);
        Vec3 lpos=m->R<Vec3>(lp+off::m_vecOrigin);
        Mat4 view=m->R<Mat4>(m->base+off::dwViewMatrix);
        std::vector<Player> fresh;
        uintptr_t list=m->R<uintptr_t>(m->base+off::dwEntityList);
        if(list){
            for(int i=0;i<64;i++){
                uintptr_t e=m->R<uintptr_t>(list+off::EL_OFF+(uintptr_t)i*off::EL_STRIDE);
                if(!e) continue;
                uintptr_t pawn=m->R<uintptr_t>(e);
                if(!pawn||pawn==lp) continue;
                if(m->R<uint8_t>(pawn+off::m_bDormant)) continue;
                int hp=m->R<int>(pawn+off::m_iHealth);
                if(hp<=0||hp>100) continue;
                Player p{}; p.hp=hp; p.team=m->R<int>(pawn+off::m_iTeamNum); p.origin=m->R<Vec3>(pawn+off::m_vecOrigin);
                fresh.push_back(p);
            }
        }
        EnterCriticalSection(&g.lock);
        g.lteam=lteam; g.local=lpos; g.view=view; g.pl.swap(fresh);
        LeaveCriticalSection(&g.lock);
        Sleep(6);
    }
}

static void AimThread(){
    while(g.run){
        if(!cfg.aimbot||!(GetAsyncKeyState(VK_RBUTTON)&0x8000)){Sleep(4);continue;}
        int sw=g.sw, sh=g.sh; float cx=sw*0.5f, cy=sh*0.5f;
        Vec2 best{}; float bd=cfg.fov*cfg.fov; bool found=false;
        EnterCriticalSection(&g.lock);
        for(const auto&p:g.pl){
            if(cfg.teamCheck&&p.team==g.lteam) continue;
            Vec2 s{}; Vec3 head={p.origin.x,p.origin.y,p.origin.z+64.f};
            if(!W2S(g.view,head,sw,sh,s)) continue;
            float dx=s.x-cx,dy=s.y-cy,d=dx*dx+dy*dy;
            if(d<bd){bd=d;best=s;found=true;}
        }
        LeaveCriticalSection(&g.lock);
        if(found) mouse_event(MOUSEEVENTF_MOVE,(LONG)((best.x-cx)*cfg.smooth),(LONG)((best.y-cy)*cfg.smooth),0,0);
        Sleep(6);
    }
}

static void RenderLoop(){
    int sw=g.sw, sh=g.sh;
    HDC sdc=GetDC(nullptr), mdc=CreateCompatibleDC(sdc);
    HBITMAP bmp=CreateCompatibleBitmap(sdc,sw,sh); SelectObject(mdc,bmp);
    HPEN pBox=CreatePen(PS_SOLID,2,RGB(0,255,130)), pFov=CreatePen(PS_SOLID,1,RGB(120,120,120));
    HFONT font=CreateFontW(14,0,0,0,FW_BOLD,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Consolas");
    SelectObject(mdc,font); SetBkMode(mdc,TRANSPARENT);
    while(g.run){
        if(GetAsyncKeyState(VK_END)&0x8000){g.run=false;break;}
        PatBlt(mdc,0,0,sw,sh,BLACKNESS);
        if(cfg.esp){
            EnterCriticalSection(&g.lock);
            std::vector<Player> pl=g.pl; Mat4 view=g.view; Vec3 local=g.local; int lteam=g.lteam;
            LeaveCriticalSection(&g.lock);
            for(const auto&p:pl){
                if(cfg.teamCheck&&p.team==lteam) continue;
                Vec2 hs{},fs{};
                if(!W2S(view,{p.origin.x,p.origin.y,p.origin.z+64.f},sw,sh,hs)) continue;
                if(!W2S(view,{p.origin.x,p.origin.y,p.origin.z-36.f},sw,sh,fs)) continue;
                float h=fs.y-hs.y; if(h<4.f||h>1400.f) continue;
                float w=h*0.42f, x=hs.x-w*0.5f, y=hs.y;
                SelectObject(mdc,pBox); SelectObject(mdc,GetStockObject(NULL_BRUSH));
                Rectangle(mdc,(int)x,(int)y,(int)(x+w),(int)(y+h));
                char buf[64];
                float d=sqrtf(powf(p.origin.x-local.x,2)+powf(p.origin.y-local.y,2)+powf(p.origin.z-local.z,2))/100.f;
                sprintf_s(buf,"%d HP | %.0fm",p.hp,d);
                SetTextColor(mdc,RGB(230,230,230));
                TextOutA(mdc,(int)x,(int)y-16,buf,(int)strlen(buf));
            }
        }
        if(cfg.aimbot){ SelectObject(mdc,pFov); SelectObject(mdc,GetStockObject(NULL_BRUSH)); int r=(int)cfg.fov; Ellipse(mdc,sw/2-r,sh/2-r,sw/2+r,sh/2+r); }
        SetTextColor(mdc,RGB(0,255,130)); TextOutA(mdc,16,14,"ENI CS2",8);
        BitBlt(sdc,0,0,sw,sh,mdc,0,0,SRCCOPY);
        Sleep(8);
    }
    DeleteObject(pBox); DeleteObject(pFov); DeleteObject(font);
    DeleteDC(mdc); DeleteObject(bmp); ReleaseDC(nullptr,sdc);
}

static LRESULT CALLBACK WP(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_DESTROY){PostQuitMessage(0);return 0;}
    if(m==WM_KEYDOWN){ if(w==VK_INSERT) cfg.esp=!cfg.esp; if(w==VK_DELETE) cfg.aimbot=!cfg.aimbot; }
    return DefWindowProcW(h,m,w,l);
}

int WINAPI WinMain(HINSTANCE hi,HINSTANCE,LPSTR,int){
    SetProcessDPIAware();
    int sw=GetSystemMetrics(SM_CXSCREEN), sh=GetSystemMetrics(SM_CYSCREEN);
    g.sw=sw; g.sh=sh;
    WNDCLASSW wc{}; wc.lpfnWndProc=WP; wc.hInstance=hi; wc.lpszClassName=L"ENI";
    RegisterClassW(&wc);
    HWND hw=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOPMOST|WS_EX_TOOLWINDOW,L"ENI",L"cs2",WS_POPUP,0,0,sw,sh,nullptr,nullptr,hi,nullptr);
    SetLayeredWindowAttributes(hw,RGB(0,0,0),0,LWA_COLORKEY);
    ShowWindow(hw,SW_SHOW);
    Mem mem;
    if(!mem.Attach(L"cs2.exe")){ MessageBoxW(nullptr,L"cs2.exe не найден.",L"ENI",MB_ICONERROR); return 1; }
    InitializeCriticalSection(&g.lock);
    std::thread t1(DataThread,&mem), t2(AimThread), t3(RenderLoop);
    MSG msg; while(GetMessageW(&msg,nullptr,0,0)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    g.run=false; t1.join(); t2.join(); t3.join();
    DeleteCriticalSection(&g.lock); UnregisterClassW(L"ENI",hi); return 0;
}
