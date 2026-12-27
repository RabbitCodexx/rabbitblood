#define UNICODE
#define _UNICODE
#include <windows.h>
#include <commctrl.h>
#pragma comment(lib,"comctl32.lib")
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
    if(msg==WM_COMMAND && lp && LOWORD(wp)>=200 &&
       GetDlgItem(w,LOWORD(wp))==(HWND)lp &&
       (HIWORD(wp)==BN_CLICKED || HIWORD(wp)==CBN_SELCHANGE)) {
        clicked=LOWORD(wp);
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
        if(IsDialogMessageW(main_window,&m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if(!main_window) return 0;
    int result=clicked;
    clicked=0;
    return result;
}
int rb_click(void) {
    return button && PostMessageW(button,BM_CLICK,0,0);
}
void rb_close(void) {
    if(main_window) DestroyWindow(main_window);
}

// Controls live until the parent window closes. IDs 200..65534 are user events.
int rb_panel(const char *title,int hidden) {
    INITCOMMONCONTROLSEX controls={sizeof controls,ICC_PROGRESS_CLASS};
    if(!InitCommonControlsEx(&controls) || !rb_open(title,1)) return 0;
    DestroyWindow(button);
    DestroyWindow(label);
    button=label=NULL;
    RECT box={0,0,480,322};
    AdjustWindowRect(&box,(DWORD)GetWindowLongPtrW(main_window,GWL_STYLE),FALSE);
    SetWindowPos(main_window,NULL,0,0,box.right-box.left,box.bottom-box.top,SWP_NOMOVE|SWP_NOZORDER);
    if(!hidden) ShowWindow(main_window,SW_SHOW);
    return 1;
}
static HWND item(int id) {
    if(!main_window || id<200 || id>65534) return NULL;
    return GetDlgItem(main_window,id);
}
int rb_widget(int kind,int id,int x,int y,int width,int height,const char *caption) {
    WCHAR value[256];
    if(!main_window || id<200 || id>65534 || item(id) || width<=0 || height<=0 ||
       !text(caption,value,256)) return 0;
    DWORD style=WS_CHILD|WS_VISIBLE,ex=0;
    const WCHAR *klass;
    switch(kind) {
        case 1: klass=L"STATIC";style|=SS_LEFT|SS_NOPREFIX;break;
        case 2: klass=L"BUTTON";style|=WS_TABSTOP|BS_PUSHBUTTON;break;
        case 3: klass=L"BUTTON";style|=WS_TABSTOP|BS_AUTOCHECKBOX;break;
        case 4: klass=L"EDIT";style|=WS_TABSTOP|ES_NUMBER|ES_AUTOHSCROLL;ex=WS_EX_CLIENTEDGE;break;
        case 5: klass=L"COMBOBOX";style|=WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL;break;
        case 6: klass=PROGRESS_CLASSW;style|=PBS_SMOOTH;break;
        default: return 0;
    }
    HWND h=CreateWindowExW(ex,klass,value,style,x,y,width,height,main_window,
        (HMENU)(INT_PTR)id,GetModuleHandleW(NULL),NULL);
    if(!h) return 0;
    SendMessageW(h,WM_SETFONT,(WPARAM)GetStockObject(DEFAULT_GUI_FONT),TRUE);
    if(kind==4) SendMessageW(h,EM_SETLIMITTEXT,6,0);
    return 1;
}
int rb_option(int id,const char *caption) {
    WCHAR value[256];
    HWND h=item(id);
    if(!h || !text(caption,value,256)) return 0;
    LRESULT idx=SendMessageW(h,CB_ADDSTRING,0,(LPARAM)value);
    if(idx==0) SendMessageW(h,CB_SETCURSEL,0,0);
    return idx>=0;
}
int rb_text(int id,const char *caption) {
    WCHAR value[512],check[512]={0};
    HWND h=item(id);
    if(!h || !text(caption,value,512) || !SetWindowTextW(h,value)) return 0;
    GetWindowTextW(h,check,512);
    return !lstrcmpW(value,check);
}
int rb_value(int id) {
    HWND h=item(id);
    if(!h) return -1;
    WCHAR klass[64];
    if(!GetClassNameW(h,klass,64)) return -1;
    if(!lstrcmpiW(klass,L"BUTTON")) return (int)SendMessageW(h,BM_GETCHECK,0,0);
    if(!lstrcmpiW(klass,L"COMBOBOX")) return (int)SendMessageW(h,CB_GETCURSEL,0,0);
    if(!lstrcmpiW(klass,PROGRESS_CLASSW)) return (int)SendMessageW(h,PBM_GETPOS,0,0);
    if(!lstrcmpiW(klass,L"EDIT")) {
        BOOL valid=FALSE;
        UINT number=GetDlgItemInt(main_window,id,&valid,FALSE);
        return valid && number<=999999 ? (int)number : -1;
    }
    return -1;
}
int rb_progress(int id,int percent) {
    HWND h=item(id);
    if(!h || percent<0 || percent>100) return 0;
    SendMessageW(h,PBM_SETPOS,percent,0);
    return rb_value(id)==percent;
}
int rb_press(int id) {
    HWND h=item(id);
    return h && PostMessageW(h,BM_CLICK,0,0);
}
