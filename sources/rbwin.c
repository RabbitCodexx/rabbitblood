#define UNICODE
#define _UNICODE
#include <windows.h>
#pragma comment(linker, "/SUBSYSTEM:WINDOWS")
#pragma comment(linker, "/ENTRY:mainCRTStartup")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")

// Window state belongs to the thread that calls the message loop.
static HWND main_window, label, button;
static int clicked;
static LRESULT CALLBACK handle(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COMMAND && (HWND)lp == button && LOWORD(wp)==101 &&
            HIWORD(wp)==BN_CLICKED) {
        clicked=1;
        return 0;
    }
    if (msg==WM_DESTROY) {
        main_window=label=button=NULL;
        return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
static int text(const char *s,WCHAR *out,int cap) {
    return s && MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,-1,out,cap)>0;
}
int rb_open(const char *title,int hidden) {
    WCHAR caption[256];
    if (main_window || !text(title,caption,256)) return 0;
    HINSTANCE instance=GetModuleHandleW(NULL);
    WNDCLASSW wc={0};
    wc.hInstance=instance;
    wc.lpfnWndProc=handle;
    wc.lpszClassName=L"RabbitBlood.Counter.1";
    wc.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);
    wc.hCursor=LoadCursorW(NULL,IDC_ARROW);
    if(!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return 0;
    main_window=CreateWindowExW(0,wc.lpszClassName,caption,
        WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,
        CW_USEDEFAULT,CW_USEDEFAULT,440,220,NULL,NULL,instance,NULL);
    if(!main_window) return 0;
    label=CreateWindowW(L"STATIC",L"RabbitBlood",WS_CHILD|WS_VISIBLE|SS_CENTER,
        12,34,400,38,main_window,NULL,instance,NULL);
    button=CreateWindowW(L"BUTTON",L"Add one",WS_CHILD|WS_VISIBLE|BS_DEFPUSHBUTTON,
        130,94,164,44,main_window,(HMENU)(INT_PTR)101,instance,NULL);
    if(!label || !button) { DestroyWindow(main_window); return 0; }
    clicked=0;
    if(!hidden) { ShowWindow(main_window,SW_SHOW); UpdateWindow(main_window); SetFocus(button); }
    return 1;
}
int rb_label(const char *s) {
    WCHAR value[512], check[512];
    if(!label || !text(s,value,512) || !SetWindowTextW(label,value)) return 0;
    GetWindowTextW(label,check,512);
    return lstrcmpW(check,value)==0;
}
int rb_next(void) {
    MSG m;
    while(main_window && !clicked) {
        int result=GetMessageW(&m,NULL,0,0);
        if(result<=0) return result;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if(!main_window) return 0;
    clicked=0;
    return 1;
}
int rb_click(void) {
    return button && PostMessageW(button,BM_CLICK,0,0);
}
void rb_close(void) {
    if(main_window) DestroyWindow(main_window);
}
