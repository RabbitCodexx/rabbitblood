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
// Columns share the extra client width. Vertical positions are relative
// to the original client height, so returning to minimum size is exact.
typedef struct { HWND child; int column,span,y,height,anchor; } Cell;
static Cell cells[128];
static int count,columns;
static int control_is(HWND child,const WCHAR *name) {
    WCHAR klass[64];
    return child && GetClassNameW(child,klass,64) && !lstrcmpiW(klass,name);
}
static void layout(HWND w) {
    RECT r;
    if(!columns || !GetClientRect(w,&r) || r.right<480 || r.bottom<322) return;
    int available=r.right-56+16;
    for(int i=0;i<count;i++) {
        Cell c=cells[i];
        int left=available*c.column/columns;
        int right=available*(c.column+c.span)/columns;
        MoveWindow(c.child,28+left,c.y+(r.bottom-322)*c.anchor/100,
                   right-left-16,c.height,TRUE);
    }
}
static LRESULT CALLBACK handle(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if(columns && msg==WM_GETMINMAXINFO) {
        RECT box={0,0,480,322};
        AdjustWindowRect(&box,(DWORD)GetWindowLongPtrW(w,GWL_STYLE),FALSE);
        ((MINMAXINFO *)lp)->ptMinTrackSize.x=box.right-box.left;
        ((MINMAXINFO *)lp)->ptMinTrackSize.y=box.bottom-box.top;
        return 0;
    }
    if(msg==WM_SIZE && wp!=SIZE_MINIMIZED) layout(w);
    if(msg==WM_HSCROLL && lp && GetParent((HWND)lp)==w &&
       control_is((HWND)lp,TRACKBAR_CLASSW) && LOWORD(wp)!=TB_ENDTRACK) {
        clicked=GetDlgCtrlID((HWND)lp);
        return 0;
    }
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
        count=columns=0;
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
    INITCOMMONCONTROLSEX controls={sizeof controls,ICC_PROGRESS_CLASS|ICC_BAR_CLASSES};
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
        case 7: klass=TRACKBAR_CLASSW;style|=WS_TABSTOP|TBS_HORZ|TBS_NOTICKS;break;
        case 8: klass=L"LISTBOX";style|=WS_TABSTOP|WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT;ex=WS_EX_CLIENTEDGE;break;
        default: return 0;
    }
    HWND h=CreateWindowExW(ex,klass,value,style,x,y,width,height,main_window,
        (HMENU)(INT_PTR)id,GetModuleHandleW(NULL),NULL);
    if(!h) return 0;
    SendMessageW(h,WM_SETFONT,(WPARAM)GetStockObject(DEFAULT_GUI_FONT),TRUE);
    if(kind==4) SendMessageW(h,EM_SETLIMITTEXT,6,0);
    if(kind==7) SendMessageW(h,TBM_SETRANGE,TRUE,MAKELPARAM(0,100));
    return 1;
}
int rb_grid(int n) {
    if(!main_window || button || columns || n<1 || n>8) return 0;
    LONG_PTR style=GetWindowLongPtrW(main_window,GWL_STYLE)|WS_THICKFRAME|WS_MAXIMIZEBOX;
    RECT box={0,0,480,322};
    if(!AdjustWindowRect(&box,(DWORD)style,FALSE) || !SetWindowLongPtrW(main_window,GWL_STYLE,style)) return 0;
    columns=n;
    return SetWindowPos(main_window,NULL,0,0,box.right-box.left,box.bottom-box.top,
                        SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
}
int rb_cell(int kind,int id,int col,int span,int y,int height,int anchor,const char *caption) {
    if(!columns || count>=128 || col<0 || col>=columns || span<1 || span>columns-col ||
       y<0 || y>=322 || height<=0 || height>322-y || anchor<0 || anchor>100) return 0;
    if(!rb_widget(kind,id,0,0,1,height,caption)) return 0;
    Cell cell={item(id),col,span,y,height,anchor};
    cells[count++]=cell;
    layout(main_window);
    return 1;
}
int rb_resize(int width,int height) {
    if(!columns || width<480 || width>8192 || height<322 || height>8192) return 0;
    RECT box={0,0,width,height};
    if(!AdjustWindowRect(&box,(DWORD)GetWindowLongPtrW(main_window,GWL_STYLE),FALSE)) return 0;
    return SetWindowPos(main_window,NULL,0,0,box.right-box.left,box.bottom-box.top,
                        SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
}
int rb_width(int id) {
    RECT box;
    HWND child=item(id);
    return child && GetWindowRect(child,&box) ? box.right-box.left : -1;
}
int rb_option(int id,const char *caption) {
    WCHAR value[256];
    HWND h=item(id);
    if(!h || !text(caption,value,256)) return 0;
    int list=control_is(h,L"LISTBOX");
    if(!list && !control_is(h,L"COMBOBOX")) return 0;
    LRESULT idx=SendMessageW(h,list ? LB_ADDSTRING : CB_ADDSTRING,0,(LPARAM)value);
    if(idx==0) SendMessageW(h,list ? LB_SETCURSEL : CB_SETCURSEL,0,0);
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
    if(!lstrcmpiW(klass,L"LISTBOX")) return (int)SendMessageW(h,LB_GETCURSEL,0,0);
    if(!lstrcmpiW(klass,TRACKBAR_CLASSW)) return (int)SendMessageW(h,TBM_GETPOS,0,0);
    if(!lstrcmpiW(klass,PROGRESS_CLASSW)) return (int)SendMessageW(h,PBM_GETPOS,0,0);
    if(!lstrcmpiW(klass,L"EDIT")) {
        BOOL valid=FALSE;
        UINT number=GetDlgItemInt(main_window,id,&valid,FALSE);
        return valid && number<=999999 ? (int)number : -1;
    }
    return -1;
}
// Programmatic updates are silent. Only user events enter the message loop.
int rb_set_value(int id,int value) {
    HWND h=item(id);
    if(!h || value<0) return 0;
    if(control_is(h,TRACKBAR_CLASSW)) {
        if(value>100) return 0;
        SendMessageW(h,TBM_SETPOS,TRUE,value);
    } else {
        int list=control_is(h,L"LISTBOX");
        if(!list && !control_is(h,L"COMBOBOX")) return 0;
        if(value>=SendMessageW(h,list ? LB_GETCOUNT : CB_GETCOUNT,0,0)) return 0;
        SendMessageW(h,list ? LB_SETCURSEL : CB_SETCURSEL,value,0);
    }
    return rb_value(id)==value;
}
int rb_enable(int id,int enabled) {
    HWND h=item(id);
    if(!h || (enabled!=0 && enabled!=1)) return 0;
    EnableWindow(h,enabled);
    return !!IsWindowEnabled(h)==enabled;
}
int rb_progress(int id,int percent) {
    HWND h=item(id);
    if(!control_is(h,PROGRESS_CLASSW) || percent<0 || percent>100) return 0;
    SendMessageW(h,PBM_SETPOS,percent,0);
    return rb_value(id)==percent;
}
int rb_press(int id) {
    HWND h=item(id);
    return control_is(h,L"BUTTON") && IsWindowEnabled(h) && PostMessageW(h,BM_CLICK,0,0);
}
