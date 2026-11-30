#include "mag/animation.hpp"
#include <windows.h>
#include <commdlg.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
constexpr int chooseId=100, exportId=101, widthId=102, heightId=103, fpsId=104,
              countId=105, loopId=106, statusId=107;
std::filesystem::path source;
mag::Atlas atlas;
bool loaded=false;
HWND control(HWND parent,int id,const wchar_t* cls,const wchar_t* title,DWORD style,
             int x,int y,int w,int h) {
    HWND c=CreateWindowExW(cls==std::wstring(L"EDIT") ? WS_EX_CLIENTEDGE : 0,
                          cls,title,WS_CHILD|WS_VISIBLE|style,x,y,w,h,parent,
                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                          GetModuleHandleW(nullptr),nullptr);
    SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
    return c;
}
void label(HWND w,const wchar_t* text,int y) {
    control(w,0,L"STATIC",text,0,24,y,175,24);
}
void field(HWND w,int id,const wchar_t* value,int y) {
    control(w,id,L"EDIT",value,WS_TABSTOP|ES_NUMBER|ES_AUTOHSCROLL,205,y,125,24);
}
std::uint32_t number(HWND w,int id,bool zeroAllowed=false) {
    BOOL ok=FALSE;
    UINT n=GetDlgItemInt(w,id,&ok,FALSE);
    if (!ok || (!zeroAllowed && n==0)) throw std::invalid_argument("Enter valid numeric options.");
    return n;
}
bool pick(HWND owner,wchar_t (&path)[32768],bool save) {
    OPENFILENAMEW ofn{};
    ofn.lStructSize=sizeof(ofn); ofn.hwndOwner=owner; ofn.lpstrFile=path;
    ofn.nMaxFile=32768; ofn.lpstrFilter=save ? L"MonsterAnimatorG animation (*.bin)\0*.bin\0\0" :
        L"PNG sprite sheet (*.png)\0*.png\0\0";
    ofn.lpstrDefExt=save ? L"bin" : L"png";
    ofn.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|
              (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return (save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn))!=FALSE;
}
void selectSheet(HWND w) {
    wchar_t path[32768]{};
    if (!pick(w,path,false)) return;
    std::filesystem::path selected(path);
    std::ifstream file(selected,std::ios::binary|std::ios::ate);
    const auto len=file.tellg();
    if (!file || len<=0 || len>mag::maxPayload) throw std::runtime_error("PNG cannot be read or is too large.");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(len));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("PNG read failed.");
    auto next=mag::pngAtlas("atlas",std::move(bytes));
    atlas=std::move(next); source=std::move(selected); loaded=true;
    SetDlgItemInt(w,widthId,atlas.width,FALSE); SetDlgItemInt(w,heightId,atlas.height,FALSE);
    const auto text=source.filename().wstring()+L" ("+std::to_wstring(atlas.width)+L" x "+
        std::to_wstring(atlas.height)+L")";
    SetDlgItemTextW(w,statusId,text.c_str());
    EnableWindow(GetDlgItem(w,exportId),TRUE);
}
void exportSheet(HWND w) {
    if (!loaded) return;
    auto a=mag::spriteSheet(atlas,number(w,widthId),number(w,heightId),number(w,fpsId),
                            number(w,countId,true),IsDlgButtonChecked(w,loopId)==BST_CHECKED);
    wchar_t path[32768]{};
    if (!pick(w,path,true)) return;
    mag::exportBin(path,a);
    const auto text=L"Exported "+std::to_wstring(a.frames.size())+L" frames to compressed MAG2.";
    SetDlgItemTextW(w,statusId,text.c_str());
}
LRESULT CALLBACK windowProc(HWND w,UINT message,WPARAM wp,LPARAM lp) {
    switch (message) {
    case WM_CREATE:
        control(w,0,L"STATIC",L"Sprite sheet export",0,24,20,400,28);
        control(w,chooseId,L"BUTTON",L"Open PNG...",WS_TABSTOP,24,58,150,32);
        control(w,statusId,L"STATIC",L"No sprite sheet selected",0,24,102,520,42);
        label(w,L"Cell width (pixels)",152); field(w,widthId,L"1",152);
        label(w,L"Cell height (pixels)",190); field(w,heightId,L"1",190);
        label(w,L"Frames per second",228); field(w,fpsId,L"30",228);
        label(w,L"Frame count (0 = all)",266); field(w,countId,L"0",266);
        control(w,loopId,L"BUTTON",L"Loop animation",BS_AUTOCHECKBOX|WS_TABSTOP,24,306,180,26);
        CheckDlgButton(w,loopId,BST_CHECKED);
        control(w,exportId,L"BUTTON",L"Export compressed .bin",WS_TABSTOP|WS_DISABLED,24,350,240,38);
        control(w,0,L"STATIC",L"Frames are read left to right, then top to bottom.",0,24,408,500,26);
        return 0;
    case WM_COMMAND:
        try {
            if (LOWORD(wp)==chooseId && HIWORD(wp)==BN_CLICKED) selectSheet(w);
            if (LOWORD(wp)==exportId && HIWORD(wp)==BN_CLICKED) exportSheet(w);
        } catch (const std::exception& e) {
            MessageBoxA(w,e.what(),"MonsterAnimatorG",MB_OK|MB_ICONERROR);
        }
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w,message,wp,lp);
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    SetProcessDPIAware();
    constexpr wchar_t className[]=L"MonsterAnimatorGWindow";
    WNDCLASSW wc{}; wc.lpfnWndProc=windowProc; wc.hInstance=instance;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.lpszClassName=className;
    wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    if (!RegisterClassW(&wc)) return 1;
    HWND w=CreateWindowExW(0,className,L"MonsterAnimatorG",WS_OVERLAPPEDWINDOW,
                          CW_USEDEFAULT,CW_USEDEFAULT,620,520,nullptr,nullptr,instance,nullptr);
    if (!w) return 1;
    ShowWindow(w,show); UpdateWindow(w);
    MSG msg{}; BOOL result;
    while ((result=GetMessageW(&msg,nullptr,0,0))>0) {
        if (!IsDialogMessageW(w,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    return result<0 ? 1 : static_cast<int>(msg.wParam);
}
