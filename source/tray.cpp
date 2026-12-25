#include <windows.h>
#include <shellapi.h>
#include <gdiplus.h>
#include <strsafe.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include "common.h"
using namespace battery;
using namespace Gdiplus;

namespace {
constexpr UINT TrayMessage=WM_APP+1;
constexpr UINT Refresh=101,Details=102,Startup=103,Notifications=104,Exit=105,WarnBase=200;
constexpr GUID TrayGuid={0x6c732b30,0xb9a1,0x4397,{0x9d,0xc0,0xea,0xba,0xf2,0xa8,0x58,0x82}};
const wchar_t* WindowClass=L"FlydigiBattery.Tray.v1";
HWND window=nullptr;
HICON icon=nullptr;
NOTIFYICONDATAW tray{};
UINT taskbarCreated=0;
ULONG_PTR graphicsToken=0;
int warningPercent=40,notified=0;
bool notifications=false,preview=false,registered=false;
std::wstring lastTip;
int lastPercent=-999,lastState=-999,lastWarning=-1;
bool lastLight=false;

std::wstring modulePath(){wchar_t path[32768];DWORD n=GetModuleFileNameW(nullptr,path,32768);return std::wstring(path,n);}
DWORD setting(const wchar_t* name,DWORD fallback){DWORD value=0,size=sizeof(value);return RegGetValueW(HKEY_CURRENT_USER,UserSettings,name,RRF_RT_REG_DWORD,nullptr,&value,&size)==ERROR_SUCCESS?value:fallback;}
void saveSetting(const wchar_t* name,DWORD value){HKEY key;if(RegCreateKeyExW(HKEY_CURRENT_USER,UserSettings,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)==ERROR_SUCCESS){RegSetValueExW(key,name,0,REG_DWORD,reinterpret_cast<const BYTE*>(&value),sizeof(value));RegCloseKey(key);}}
bool lightTaskbar(){DWORD value=0,size=sizeof(value);RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"SystemUsesLightTheme",RRF_RT_REG_DWORD,nullptr,&value,&size);return value!=0;}
bool startsWithWindows(){wchar_t value[32768];DWORD bytes=sizeof(value);if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",L"FlydigiBattery",RRF_RT_REG_SZ,nullptr,value,&bytes)!=ERROR_SUCCESS)return false;return std::wstring(value)==L"\""+modulePath()+L"\"";}
void setStartup(bool enabled){HKEY key;if(RegCreateKeyExW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)!=ERROR_SUCCESS)return;if(enabled){auto value=L"\""+modulePath()+L"\"";RegSetValueExW(key,L"FlydigiBattery",0,REG_SZ,reinterpret_cast<const BYTE*>(value.c_str()),DWORD((value.size()+1)*sizeof(wchar_t)));}else RegDeleteValueW(key,L"FlydigiBattery");RegCloseKey(key);}
void rounded(Graphics& graphics,Brush* fill,Pen* outline,REAL x,REAL y,REAL width,REAL height,REAL radius){
    GraphicsPath path;REAL diameter=radius*2;
    path.AddArc(x,y,diameter,diameter,180,90);path.AddArc(x+width-diameter,y,diameter,diameter,270,90);
    path.AddArc(x+width-diameter,y+height-diameter,diameter,diameter,0,90);path.AddArc(x,y+height-diameter,diameter,diameter,90,90);path.CloseFigure();
    if(fill)graphics.FillPath(fill,&path);if(outline)graphics.DrawPath(outline,&path);
}
// ---- icon drawing helpers ----
// Fit `label` by its real ink outline: centred on (cx, cy), scaled uniformly into maxWidth x maxHeight.
void drawFittedText(Graphics& graphics,const std::wstring& label,const wchar_t* family,int style,REAL cx,REAL cy,REAL maxWidth,REAL maxHeight,const Color& color){
    FontFamily fontFamily(family);GraphicsPath glyphs;StringFormat format(StringFormat::GenericTypographic());
    format.SetFormatFlags(StringFormatFlagsNoWrap|StringFormatFlagsNoClip);
    glyphs.AddString(label.c_str(),-1,&fontFamily,style,100.0f,PointF(0,0),&format);
    RectF ink;glyphs.GetBounds(&ink);if(ink.Width<=0||ink.Height<=0)return;
    const REAL scale=std::min(maxWidth/ink.Width,maxHeight/ink.Height);
    const REAL width=ink.Width*scale,height=ink.Height*scale;
    Matrix transform(scale,0,0,scale,cx-width/2-ink.X*scale,cy-height/2-ink.Y*scale);
    glyphs.Transform(&transform);SolidBrush brush(color);graphics.FillPath(&brush,&glyphs);
}
// Same placement, but cuts the glyph shape out of the bitmap (digits knocked out of the badge tile).
void knockOutText(Graphics& graphics,const std::wstring& label,const wchar_t* family,int style,REAL cx,REAL cy,REAL maxWidth,REAL maxHeight){
    FontFamily fontFamily(family);GraphicsPath glyphs;StringFormat format(StringFormat::GenericTypographic());
    format.SetFormatFlags(StringFormatFlagsNoWrap|StringFormatFlagsNoClip);
    glyphs.AddString(label.c_str(),-1,&fontFamily,style,100.0f,PointF(0,0),&format);
    RectF ink;glyphs.GetBounds(&ink);if(ink.Width<=0||ink.Height<=0)return;
    const REAL scale=std::min(maxWidth/ink.Width,maxHeight/ink.Height);
    const REAL width=ink.Width*scale,height=ink.Height*scale;
    Matrix transform(scale,0,0,scale,cx-width/2-ink.X*scale,cy-height/2-ink.Y*scale);
    glyphs.Transform(&transform);SolidBrush cut(Color(0,0,0,0));
    graphics.SetCompositingMode(CompositingModeSourceCopy);graphics.FillPath(&cut,&glyphs);graphics.SetCompositingMode(CompositingModeSourceOver);
}
// Full-charge mark shown at 100%: a round-capped check mark, so the icon never has to squeeze
// the three-digit "100" into a 24 px slot. `knockOut` cuts it out of the badge tile instead of painting it.
void drawCheck(Graphics& graphics,REAL cx,REAL cy,REAL width,REAL height,REAL stroke,const Color& color,bool knockOut){
    const REAL halfWidth=(width-stroke)/2,heightSpan=(height-stroke)/2;
    PointF points[3]={PointF(cx-halfWidth,cy-0.12f*heightSpan),PointF(cx-0.16f*halfWidth,cy+heightSpan),PointF(cx+halfWidth,cy-heightSpan)};
    Pen pen(knockOut?Color(0,0,0,0):color,stroke);pen.SetStartCap(LineCapRound);pen.SetEndCap(LineCapRound);pen.SetLineJoin(LineJoinRound);
    if(knockOut)graphics.SetCompositingMode(CompositingModeSourceCopy);
    graphics.DrawLines(&pen,points,3);
    if(knockOut)graphics.SetCompositingMode(CompositingModeSourceOver);
}
HICON makeIcon(int percent,int state,int warning,bool light,int size){
    Bitmap canvas(size,size,PixelFormat32bppPARGB);Graphics graphics(&canvas);
    graphics.Clear(Color(0,0,0,0));graphics.SetSmoothingMode(SmoothingModeAntiAlias);graphics.SetPixelOffsetMode(PixelOffsetModeHalf);
    const REAL side=(REAL)size,center=side/2;
    const bool online=state==Online,critical=online&&percent<=10,low=online&&percent<=warning,full=online&&percent>=100;
    // Colours follow the taskbar theme: light taskbars use dark glyphs and a deeper amber
    // so the low-battery warning stays readable there.
    const Color neutral=light?Color(255,28,34,41):Color(255,245,248,252);
    const Color muted=light?Color(255,118,124,132):Color(255,148,154,163);
    const Color error=light?Color(255,203,98,0):Color(255,245,165,35);
    const Color lowTone=light?Color(255,216,110,0):Color(255,255,170,40);
    const Color red(255,217,45,48),white(255,255,255,255);
    const Color fg=(state==Offline||state==Stopped||state==Waiting)?muted:(state==ReadError?error:(low?lowTone:neutral));
    const std::wstring label=online?std::to_wstring(percent):(state==Offline?L"\u00d7":state==ReadError?L"?":L"\u2013");
    if(size<20){
        // 100% scaling (16 px): the badge silhouette leaves no room for cut-out digits, so
        // degrade to plain glyphs (and the check mark at 100%) that stay crisp at this size.
        if(critical){SolidBrush fill(red);rounded(graphics,&fill,nullptr,0.5f,0.5f,side-1,side-1,side*.2f);drawFittedText(graphics,label,L"Segoe UI Semibold",FontStyleRegular,center,center,side*.70f,side*.52f,white);}
        else if(full)drawCheck(graphics,center,center,side*.70f,side*.58f,std::max(1.6f,side*.12f),fg,false);
        else drawFittedText(graphics,label,L"Segoe UI Semibold",FontStyleRegular,center,center-side*.007f,side*.86f,side*.66f,fg);
    }else{
        // Rounded-square badge: 90% of the slot, concentric with it. Normal = solid tile with
        // knocked-out digits; <=40% = amber outline + amber digits; <=10% = red tile, white digits.
        const REAL tile=side*.90f,origin=(side-tile)/2,radius=side*.25f,edge=std::max(1.0f,side*.062f);
        if(online&&!low&&!critical){
            SolidBrush fill(fg);rounded(graphics,&fill,nullptr,origin,origin,tile,tile,radius);
            if(full)drawCheck(graphics,center,center,tile*.52f,tile*.435f,side*.108f,fg,true);
            else knockOutText(graphics,label,L"Segoe UI",FontStyleBold,center,center,tile*.72f,tile*.56f);
        }else if(critical){
            SolidBrush fill(red);rounded(graphics,&fill,nullptr,origin,origin,tile,tile,radius);
            drawFittedText(graphics,label,L"Segoe UI",FontStyleBold,center,center,tile*.66f,tile*.50f,white);
        }else{
            Pen border(fg,edge);const REAL half=edge/2;rounded(graphics,nullptr,&border,origin+half,origin+half,tile-edge,tile-edge,radius-half);
            const REAL content=tile-2*edge;drawFittedText(graphics,label,L"Segoe UI Semibold",FontStyleRegular,center,center,content*.78f,content*.60f,fg);
        }
    }
    HICON result=nullptr;canvas.GetHICON(&result);return result;
}
std::wstring timeText(uint64_t utc){
    if(!utc)return L"尚未采样";
    ULARGE_INTEGER u;u.QuadPart=utc;FILETIME file{u.LowPart,u.HighPart};SYSTEMTIME universal,local;
    if(!FileTimeToSystemTime(&file,&universal)||!SystemTimeToTzSpecificLocalTime(nullptr,&universal,&local))return L"未知时间";
    wchar_t text[32];swprintf_s(text,L"%02u:%02u:%02u",local.wHour,local.wMinute,local.wSecond);return text;
}
int effectiveState(bool available,const Snapshot& data){
    if(!available||!serviceAlive(data))return Stopped;
    if(data.state==Waiting)return Waiting;
    // A sleeping controller keeps its transport object but reports connected=0. That is the normal
    // idle state, so show the quiet grey "x" instead of the amber read-failure mark.
    if(data.transportConnected!=1)return Offline;
    const auto now=utcNow();if(data.state==Online&&(!data.updatedUtc||(now>=data.updatedUtc&&now-data.updatedUtc>900000000ULL)))return ReadError;
    return data.state;
}
std::wstring tooltip(const Snapshot& data,int state){
    std::wstring result=L"飞智黑武士 5S Pro\n";
    if(state==Online){result+=std::to_wstring(data.percent)+L"%";if(data.percent<=10)result+=L" · ⚠ 电量很低";else if(data.percent<=warningPercent)result+=L" · 低电量";result+=L"\n更新 "+timeText(data.updatedUtc);}
    else if(state==Offline){result+=L"未连接或已休眠";if(data.updatedUtc)result+=L"\n上次 "+std::to_wstring(data.percent)+L"% · "+timeText(data.updatedUtc);}
    else if(state==ReadError){result+=L"暂时无法读取";if(data.updatedUtc)result+=L"\n上次 "+std::to_wstring(data.percent)+L"% · "+timeText(data.updatedUtc);}
    else if(state==Waiting)result+=L"正在读取电量…";
    else result+=L"后台服务未运行";
    return result;
}
void addTray(){
    tray={sizeof(tray)};tray.hWnd=window;tray.uID=1;tray.guidItem=TrayGuid;tray.uFlags=NIF_GUID|NIF_MESSAGE|NIF_ICON|NIF_TIP|NIF_SHOWTIP;tray.uCallbackMessage=TrayMessage;tray.hIcon=icon;
    StringCchCopyW(tray.szTip,ARRAYSIZE(tray.szTip),L"飞智黑武士 5S Pro · 正在连接后台服务");
    registered=Shell_NotifyIconW(NIM_ADD,&tray)!=FALSE;tray.uVersion=NOTIFYICON_VERSION_4;if(registered)Shell_NotifyIconW(NIM_SETVERSION,&tray);
}
void updateTray(bool force=false){
    if(!registered)addTray();
    Snapshot data;bool available=readSnapshot(data);const int state=effectiveState(available,data);const auto tip=tooltip(data,state);bool light=lightTaskbar();
    if(force||data.percent!=lastPercent||state!=lastState||warningPercent!=lastWarning||light!=lastLight){
        UINT dpi=GetDpiForWindow(window);int size=GetSystemMetricsForDpi(SM_CXSMICON,dpi?dpi:96);HICON next=makeIcon(data.percent,state,warningPercent,light,std::max(size,16));
        HICON previous=icon;icon=next;tray.hIcon=icon;tray.uFlags=NIF_GUID|NIF_ICON|NIF_TIP|NIF_SHOWTIP;
        StringCchCopyW(tray.szTip,ARRAYSIZE(tray.szTip),tip.c_str());if(registered)Shell_NotifyIconW(NIM_MODIFY,&tray);if(previous)DestroyIcon(previous);
        lastPercent=data.percent;lastState=state;lastWarning=warningPercent;lastLight=light;lastTip=tip;
    }else if(tip!=lastTip){tray.uFlags=NIF_GUID|NIF_TIP|NIF_SHOWTIP;StringCchCopyW(tray.szTip,ARRAYSIZE(tray.szTip),tip.c_str());if(registered)Shell_NotifyIconW(NIM_MODIFY,&tray);lastTip=tip;}
    const int severity=state==Online?(data.percent<=10?2:data.percent<=warningPercent?1:0):0;
    if(!severity)notified=0;
    if(notifications&&severity>notified){
        tray.uFlags=NIF_GUID|NIF_INFO;StringCchCopyW(tray.szInfoTitle,ARRAYSIZE(tray.szInfoTitle),severity==2?L"手柄电量很低":L"手柄低电量提醒");
        auto message=L"黑武士 5S Pro 剩余 "+std::to_wstring(data.percent)+L"% 电量。";StringCchCopyW(tray.szInfo,ARRAYSIZE(tray.szInfo),message.c_str());tray.dwInfoFlags=NIIF_WARNING|NIIF_RESPECT_QUIET_TIME;if(registered)Shell_NotifyIconW(NIM_MODIFY,&tray);notified=severity;
    }
}
void showDetails(){Snapshot data;bool available=readSnapshot(data);int state=effectiveState(available,data);auto text=tooltip(data,state)+L"\n\n连接方式：原有 2.4G 接收器\n提醒阈值："+std::to_wstring(warningPercent)+L"% 及以下\n自动采样：约每 30 秒";if(state==ReadError&&data.error){wchar_t error[64];swprintf_s(error,L"\n读取错误：0x%08X",data.error);text+=error;}MessageBoxW(window,text.c_str(),L"手柄电量",MB_OK|MB_ICONINFORMATION);}
void showMenu(){
    HMENU menu=CreatePopupMenu(),threshold=CreatePopupMenu();
    AppendMenuW(menu,MF_STRING|MF_DISABLED,0,L"飞智黑武士 5S Pro");AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,Refresh,L"立即刷新");AppendMenuW(menu,MF_STRING,Details,L"查看状态");
    for(int value:{10,20,30,40,50}){auto label=std::to_wstring(value)+L"% 及以下";AppendMenuW(threshold,MF_STRING|(value==warningPercent?MF_CHECKED:0),WarnBase+value,label.c_str());}
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(threshold),L"低电量提醒阈值");
    AppendMenuW(menu,MF_STRING|(notifications?MF_CHECKED:0),Notifications,L"同时显示通知提醒");
    AppendMenuW(menu,MF_STRING|(startsWithWindows()?MF_CHECKED:0),Startup,L"开机启动托盘图标");AppendMenuW(menu,MF_SEPARATOR,0,nullptr);AppendMenuW(menu,MF_STRING,Exit,L"退出托盘图标");
    POINT point;GetCursorPos(&point);SetForegroundWindow(window);UINT command=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,window,nullptr);PostMessageW(window,WM_NULL,0,0);DestroyMenu(menu);
    if(command==Refresh){if(!requestRefresh())MessageBoxW(window,L"后台服务未运行，请先运行安装程序。",L"手柄电量",MB_OK|MB_ICONINFORMATION);}
    else if(command==Details)showDetails();
    else if(command==Startup)setStartup(!startsWithWindows());
    else if(command==Notifications){notifications=!notifications;saveSetting(L"Notifications",notifications);notified=0;updateTray(true);}
    else if(command==Exit)DestroyWindow(window);
    else if(command>=WarnBase+10&&command<=WarnBase+50){warningPercent=int(command-WarnBase);saveSetting(L"WarningPercent",warningPercent);notified=0;updateTray(true);}
}
void paintPreview(HWND target){
    PAINTSTRUCT paint;HDC dc=BeginPaint(target,&paint);RECT client;GetClientRect(target,&client);HBRUSH background=CreateSolidBrush(RGB(25,29,36));FillRect(dc,&client,background);DeleteObject(background);
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(238,241,246));HFONT heading=CreateFontW(-22,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");auto old=SelectObject(dc,heading);RECT title{28,22,680,62};DrawTextW(dc,L"手柄电量 · 托盘图标样式（徽章方案）",-1,&title,DT_LEFT|DT_SINGLELINE|DT_VCENTER);SelectObject(dc,old);DeleteObject(heading);
    int values[]={100,60,40,10,-1,-1};int states[]={Online,Online,Online,Online,Offline,ReadError};const wchar_t* labels[]={L"已充满",L"正常",L"低电量",L"电量很低",L"离线",L"读取失败"};
    HFONT body=CreateFontW(-16,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");old=SelectObject(dc,body);
    for(int i=0;i<6;i++){int x=30+i*110;HICON sample=makeIcon(values[i],states[i],40,false,48);DrawIconEx(dc,x+25,88,sample,48,48,0,nullptr,DI_NORMAL);DestroyIcon(sample);RECT label{x,153,x+100,185};DrawTextW(dc,labels[i],-1,&label,DT_CENTER|DT_SINGLELINE);HICON smallIcon=makeIcon(values[i],states[i],40,false,16);DrawIconEx(dc,x+41,198,smallIcon,16,16,0,nullptr,DI_NORMAL);DestroyIcon(smallIcon);}
    RECT footer{28,238,690,298};SetTextColor(dc,RGB(160,172,190));DrawTextW(dc,L"100% 显示对勾；40% 及以下：琥珀描边 + 橙字；10% 及以下：红底白字\n上方为 24px 图标的 2 倍预览，下方为 16 px（100% 缩放）实际尺寸；预览不修改真实电量。",-1,&footer,DT_LEFT);SelectObject(dc,old);DeleteObject(body);EndPaint(target,&paint);
}
LRESULT CALLBACK procedure(HWND target,UINT message,WPARAM wParam,LPARAM lParam){
    if(message==taskbarCreated&&!preview){registered=false;addTray();updateTray(true);return 0;}
    switch(message){
    case WM_TIMER:if(!preview)updateTray();return 0;
    case WM_SETTINGCHANGE:case WM_DPICHANGED:if(!preview)updateTray(true);return 0;
    case WM_PAINT:if(preview){paintPreview(target);return 0;}break;
    case TrayMessage:{UINT event=LOWORD(lParam);if(event==WM_CONTEXTMENU||event==WM_RBUTTONUP)showMenu();else if(event==NIN_SELECT||event==NIN_KEYSELECT||event==WM_LBUTTONUP)requestRefresh();return 0;}
    case WM_CLOSE:DestroyWindow(target);return 0;
    case WM_DESTROY:if(!preview&&registered){tray.uFlags=NIF_GUID;Shell_NotifyIconW(NIM_DELETE,&tray);}if(icon){DestroyIcon(icon);icon=nullptr;}PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(target,message,wParam,lParam);
}
int statusFile(const wchar_t* path){
    Snapshot data;bool available=readSnapshot(data);FILE* file=nullptr;if(_wfopen_s(&file,path,L"wb")||!file)return 1;
    fprintf(file,"{\"service_available\":%s,\"alive\":%s,\"state\":%ld,\"percent\":%ld,\"raw\":%u,\"updated_utc\":%llu,\"replies\":%u,\"service_pid\":%u,\"service_is_system\":%s,\"warning_percent\":%u,\"transport_present\":%ld,\"transport_connected\":%ld,\"station\":\"%ls\",\"station_error\":%u}\n",available?"true":"false",available&&serviceAlive(data)?"true":"false",data.state,data.percent,data.raw,data.updatedUtc,data.replies,data.processId,data.isSystem?"true":"false",setting(L"WarningPercent",40),data.transportPresent,data.transportConnected,data.station,data.stationError);fclose(file);return available&&serviceAlive(data)?0:2;
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,wchar_t*,int){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);
    if(count>2&&wcscmp(args[1],L"--status")==0){int result=statusFile(args[2]);LocalFree(args);return result;}
    if(count>1&&wcscmp(args[1],L"--refresh")==0){bool result=requestRefresh();LocalFree(args);return result?0:2;}
    if(count>1&&wcscmp(args[1],L"--exit")==0){HWND existing=FindWindowW(WindowClass,L"Flydigi Battery");if(existing)PostMessageW(existing,WM_CLOSE,0,0);LocalFree(args);return 0;}
    preview=count>1&&wcscmp(args[1],L"--preview")==0;
    bool autostart=count>1&&wcscmp(args[1],L"--autostart")==0;LocalFree(args);
    HANDLE instanceMutex=nullptr;
    if(!preview){instanceMutex=CreateMutexW(nullptr,FALSE,L"Local\\FlydigiBattery.Tray.Instance.v1");if(!instanceMutex)return 1;if(GetLastError()==ERROR_ALREADY_EXISTS){CloseHandle(instanceMutex);requestRefresh();return 0;}}
    if(autostart)setStartup(true);
    warningPercent=int(setting(L"WarningPercent",40));if(warningPercent<10||warningPercent>50||warningPercent%10)warningPercent=40;notifications=setting(L"Notifications",0)!=0;
    GdiplusStartupInput startup;if(GdiplusStartup(&graphicsToken,&startup,nullptr)!=Ok)return 1;
    taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");WNDCLASSW klass{};klass.lpfnWndProc=procedure;klass.hInstance=instance;klass.lpszClassName=WindowClass;klass.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&klass);
    window=CreateWindowExW(preview?0:WS_EX_TOOLWINDOW,WindowClass,preview?L"Flydigi Battery · 样式预览":L"Flydigi Battery",preview?(WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_VISIBLE):0,CW_USEDEFAULT,CW_USEDEFAULT,720,360,nullptr,nullptr,instance,nullptr);
    if(!window){GdiplusShutdown(graphicsToken);return 1;}
    if(!preview){int size=GetSystemMetrics(SM_CXSMICON);icon=makeIcon(-1,Waiting,warningPercent,lightTaskbar(),std::max(size,16));addTray();SetTimer(window,1,1000,nullptr);updateTray(true);}
    MSG message;while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}GdiplusShutdown(graphicsToken);if(instanceMutex)CloseHandle(instanceMutex);return 0;
}
