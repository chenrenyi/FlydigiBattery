#include <unknwn.h>
#include <inspectable.h>
#include <sddl.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Gaming.Input.h>
#include <winrt/Windows.Gaming.Input.Custom.h>
#include <atomic>
#include <mutex>
#include "common.h"
using namespace winrt;
using namespace Windows::Foundation;
using namespace Windows::Gaming::Input;
using namespace Windows::Gaming::Input::Custom;
using namespace battery;

namespace {
SERVICE_STATUS_HANDLE serviceHandle=nullptr;
SERVICE_STATUS serviceStatus{};
HANDLE stopEvent=nullptr,refreshEvent=nullptr,responseEvent=nullptr,mapping=nullptr;
Snapshot* shared=nullptr;
Snapshot current;
std::mutex providerLock;
IGipGameControllerProvider provider{nullptr};
std::atomic<bool> awaiting{false};
std::atomic<int> replyRaw{-1};
std::atomic<uint64_t> generation{0};

void status(DWORD value,DWORD error=NO_ERROR){
    serviceStatus.dwServiceType=SERVICE_WIN32_OWN_PROCESS;
    serviceStatus.dwCurrentState=value;
    serviceStatus.dwControlsAccepted=value==SERVICE_RUNNING?(SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_SHUTDOWN|SERVICE_ACCEPT_POWEREVENT):0;
    serviceStatus.dwWin32ExitCode=error;
    serviceStatus.dwWaitHint=value==SERVICE_START_PENDING||value==SERVICE_STOP_PENDING?10000:0;
    serviceStatus.dwCheckPoint=value==SERVICE_START_PENDING||value==SERVICE_STOP_PENDING?1:0;
    if(serviceHandle)SetServiceStatus(serviceHandle,&serviceStatus);
}
void publish(){
    current.heartbeatUtc=utcNow();if(!shared)return;
    InterlockedIncrement(&shared->sequence);MemoryBarrier();
    const LONG sequence=shared->sequence;
    // One writer. Preserve the odd sequence until every field has been copied.
    current.sequence=sequence;
    std::memcpy(shared,&current,sizeof(current));MemoryBarrier();
    InterlockedIncrement(&shared->sequence);
}
bool isSystem(){
    HANDLE token=nullptr;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return false;
    BYTE storage[256];DWORD size=sizeof(storage);bool result=false;
    if(GetTokenInformation(token,TokenUser,storage,size,&size))result=IsWellKnownSid(reinterpret_cast<TOKEN_USER*>(storage)->User.Sid,WinLocalSystemSid)!=FALSE;
    CloseHandle(token);return result;
}
struct Security {
    PSECURITY_DESCRIPTOR descriptor=nullptr;
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES),nullptr,FALSE};
    explicit Security(const wchar_t* sddl){check_bool(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl,SDDL_REVISION_1,&descriptor,nullptr));attributes.lpSecurityDescriptor=descriptor;}
    ~Security(){if(descriptor)LocalFree(descriptor);}
};
struct __declspec(uuid("06e58977-7684-4dc5-bad1-cda52a4aa06d")) IControllerInitialize : ::IInspectable {
    virtual HRESULT __stdcall Initialize(::IInspectable*,::IInspectable*) noexcept=0;
};
struct Sink : implements<Sink,IGameControllerInputSink,IGipGameControllerInputSink,IControllerInitialize> {
    IGameControllerProvider device{nullptr};
    ::IInspectable* outer=nullptr;
    explicit Sink(IGameControllerProvider const& value):device(value){}
    HRESULT __stdcall Initialize(::IInspectable* value,::IInspectable*) noexcept override {outer=value;return S_OK;}
    int32_t query_interface_tearoff(guid const& id,void** out) const noexcept override {return outer?outer->QueryInterface(reinterpret_cast<GUID const&>(id),out):E_NOINTERFACE;}
    void OnInputResumed(uint64_t){}
    void OnInputSuspended(uint64_t){}
    void OnKeyReceived(uint64_t,uint8_t,bool){}
    void OnMessageReceived(uint64_t,GipMessageClass const& cls,uint8_t id,uint8_t,array_view<uint8_t const> bytes){
        if(!awaiting.load()||cls!=GipMessageClass::LowLatency||id!=0x10||bytes.size()!=32)return;
        if(bytes[0]!=0x5a||bytes[1]!=0xa5||bytes[2]!=1||bytes[3]!=1||bytes[4]!=0||bytes[5]!=0xa5)return;
        unsigned sum=0;for(unsigned i=2;i<31;i++)sum+=bytes[i];
        if(uint8_t(sum)!=bytes[31]||(bytes[11]&31)>10)return;
        bool expected=true;if(!awaiting.compare_exchange_strong(expected,false))return;
        replyRaw.store(bytes[11]);SetEvent(responseEvent);
    }
};
struct Factory : implements<Factory,ICustomGameControllerFactory> {
    IInspectable CreateGameController(IGameControllerProvider const& device){
        if(device.HardwareVendorId()!=0x37d7||device.HardwareProductId()!=0x2815)return nullptr;
        auto gip=device.try_as<IGipGameControllerProvider>();if(!gip)return nullptr;
        {std::lock_guard lock(providerLock);provider=gip;}
        generation.fetch_add(1);return make<Sink>(device);
    }
    void OnGameControllerAdded(IGameController const&){}
    void OnGameControllerRemoved(IGameController const&){generation.fetch_add(1);}
};
void pump(){MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}}
DWORD WINAPI control(DWORD code,DWORD eventType,void*,void*){
    if(code==SERVICE_CONTROL_STOP||code==SERVICE_CONTROL_SHUTDOWN){status(SERVICE_STOP_PENDING);SetEvent(stopEvent);return NO_ERROR;}
    if(code==SERVICE_CONTROL_POWEREVENT){if(eventType==PBT_APMRESUMEAUTOMATIC||eventType==PBT_APMRESUMESUSPEND)SetEvent(refreshEvent);return NO_ERROR;}
    if(code==SERVICE_CONTROL_INTERROGATE){SetServiceStatus(serviceHandle,&serviceStatus);return NO_ERROR;}
    return ERROR_CALL_NOT_IMPLEMENTED;
}
void collect(){
    // SCM starts services on a private window station. WGI discovery needs the
    // session's input window station, even for a hidden LocalSystem collector.
    DWORD session=0;ProcessIdToSessionId(GetCurrentProcessId(),&session);
    if(session==0){
        HWINSTA station=OpenWindowStationW(L"WinSta0",FALSE,WINSTA_ALL_ACCESS);
        if(station){
            if(SetProcessWindowStation(station)){
                HDESK desktop=OpenDesktopW(L"Default",0,FALSE,DESKTOP_CREATEWINDOW|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS);
                if(!desktop||!SetThreadDesktop(desktop))current.stationError=GetLastError();
            }else current.stationError=GetLastError();
        }else current.stationError=GetLastError();
    }
    const auto stationError=current.stationError;
    init_apartment(apartment_type::multi_threaded);
    struct ApartmentGuard {~ApartmentGuard(){uninit_apartment();}} apartmentGuard;
    Security readAccess(L"D:P(A;;GA;;;SY)(A;;GR;;;IU)(A;;GR;;;BA)");
    mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,&readAccess.attributes,PAGE_READWRITE,0,sizeof(Snapshot),MappingName);check_bool(mapping!=nullptr);
    shared=static_cast<Snapshot*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Snapshot)));check_bool(shared!=nullptr);
    *shared=Snapshot{};current=Snapshot{};current.stationError=stationError;current.processId=GetCurrentProcessId();current.isSystem=isSystem();
    DWORD stationBytes=0;GetUserObjectInformationW(GetProcessWindowStation(),UOI_NAME,current.station,sizeof(current.station),&stationBytes);publish();
    Security eventAccess(L"D:P(A;;GA;;;SY)(A;;0x00100002;;;IU)(A;;0x00100002;;;BA)");
    refreshEvent=CreateEventW(&eventAccess.attributes,FALSE,FALSE,RefreshName);check_bool(refreshEvent!=nullptr);
    responseEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);check_bool(responseEvent!=nullptr);
    HWND window=CreateWindowExW(0,L"STATIC",L"Flydigi battery collector",0,0,0,0,0,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);check_bool(window!=nullptr);
    RAWINPUTDEVICE input{1,5,RIDEV_INPUTSINK,window};check_bool(RegisterRawInputDevices(&input,1,sizeof(input))!=FALSE);
    auto factory=make<Factory>();
    auto initial=RawGameController::RawGameControllers();
    GameControllerFactoryManager::RegisterCustomFactoryForHardwareId(factory,0x37d7,0x2815);
    GameControllerFactoryManager::RegisterCustomFactoryForGipInterface(factory,guid("082e402c-07df-45e1-a5ab-a3127af197b5"));
    status(SERVICE_RUNNING);
    uint64_t nextQuery=0,deadline=0,lastSend=0,lastGeneration=0;
    HANDLE events[]={stopEvent,refreshEvent,responseEvent};
    bool running=true;
    while(running){
        pump();const auto now=GetTickCount64();
        const auto version=generation.load();if(version!=lastGeneration){lastGeneration=version;nextQuery=0;}
        IGipGameControllerProvider transport{nullptr};{std::lock_guard lock(providerLock);transport=provider;}
        const bool connected=bool(transport);
        current.transportPresent=connected;current.transportConnected=-1;
        try{if(transport)current.transportConnected=transport.as<IGameControllerProvider>().IsConnected()?1:0;}catch(hresult_error const&){}
        // A controller that auto-slept keeps its provider object but reports IsConnected()==false.
        // That is the normal idle state: publish the quiet Offline state and do not probe a sleeping device.
        const bool ready=connected&&current.transportConnected==1;
        if(!connected||!ready){
            awaiting=false;deadline=0;replyRaw.store(-1);nextQuery=now+1000;current.state=Offline;current.error=0;
        }else if(replyRaw.load()>=0){
            const int raw=replyRaw.exchange(-1);current.raw=raw;current.percent=(raw&31)*10;current.state=Online;
            current.updatedUtc=utcNow();current.error=0;current.replies++;deadline=0;nextQuery=now+30000;
        }else if(deadline&&now>=deadline){
            awaiting=false;deadline=0;current.state=ReadError;current.error=WAIT_TIMEOUT;nextQuery=now+10000;
        }
        if(ready&&!deadline&&now>=nextQuery&&now-lastSend>=3000){
            uint8_t query[32]={0x5a,0xa5,1,2};query[31]=3;
            current.attemptedUtc=utcNow();lastSend=now;replyRaw=-1;awaiting=true;
            try{transport.SendMessage(GipMessageClass::Command,0x10,query);deadline=now+4000;}
            catch(hresult_error const& error){awaiting=false;current.state=current.transportConnected==1?ReadError:Offline;current.error=unsigned(error.code());nextQuery=now+10000;}
        }
        publish();
        // Batch ordinary raw-input window messages; only service events wake us early.
        const DWORD wait=WaitForMultipleObjects(3,events,FALSE,1000);
        if(wait==WAIT_OBJECT_0)running=false;
        else if(wait==WAIT_OBJECT_0+1)nextQuery=0;
        else if(wait==WAIT_FAILED)throw hresult_error(HRESULT_FROM_WIN32(GetLastError()));
    }
    awaiting=false;current.state=Stopped;publish();
    {std::lock_guard lock(providerLock);provider=nullptr;}
    factory=nullptr;DestroyWindow(window);
}
void WINAPI serviceMain(DWORD,wchar_t**){
    serviceHandle=RegisterServiceCtrlHandlerExW(ServiceName,control,nullptr);if(!serviceHandle)return;
    status(SERVICE_START_PENDING);stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    DWORD error=NO_ERROR;
    try{check_bool(stopEvent!=nullptr);collect();}
    catch(hresult_error const& failure){error=unsigned(failure.code());current.state=ReadError;current.error=error;publish();}
    catch(...){error=ERROR_UNHANDLED_EXCEPTION;}
    if(shared){UnmapViewOfFile(shared);shared=nullptr;}
    for(HANDLE value:{mapping,refreshEvent,responseEvent,stopEvent})if(value)CloseHandle(value);
    status(SERVICE_STOPPED,error);
}
}
int wmain(){SERVICE_TABLE_ENTRYW table[]={{const_cast<wchar_t*>(ServiceName),serviceMain},{nullptr,nullptr}};return StartServiceCtrlDispatcherW(table)?0:int(GetLastError());}
