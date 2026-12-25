#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace battery {
inline constexpr wchar_t ServiceName[]=L"FlydigiBatteryService";
inline constexpr wchar_t MappingName[]=L"Global\\FlydigiBattery.State.v1";
inline constexpr wchar_t RefreshName[]=L"Global\\FlydigiBattery.Refresh.v1";
inline constexpr wchar_t UserSettings[]=L"Software\\FlydigiBattery";
inline constexpr uint32_t Magic=0xF5B50001;
enum State : LONG {Waiting=0, Online=1, Offline=2, ReadError=3, Stopped=4};
struct alignas(8) Snapshot {
    uint32_t magic=Magic;
    uint32_t version=1;
    volatile LONG sequence=0;
    LONG state=Waiting;
    LONG percent=-1;
    uint32_t raw=0;
    uint64_t updatedUtc=0;
    uint64_t attemptedUtc=0;
    uint64_t heartbeatUtc=0;
    uint32_t error=0;
    uint32_t replies=0;
    uint32_t processId=0;
    uint32_t isSystem=0;
    LONG transportPresent=0;
    LONG transportConnected=-1;
    uint32_t stationError=0;
    wchar_t station[64]{};
};
inline uint64_t utcNow(){FILETIME value;GetSystemTimeAsFileTime(&value);ULARGE_INTEGER u;u.LowPart=value.dwLowDateTime;u.HighPart=value.dwHighDateTime;return u.QuadPart;}
inline bool readSnapshot(Snapshot& result){
    HANDLE mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,MappingName);
    if(!mapping)return false;
    auto data=static_cast<const Snapshot*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,sizeof(Snapshot)));
    bool ok=false;
    if(data){
        for(int i=0;i<10;i++){
            const LONG before=data->sequence;if(before&1){Sleep(0);continue;}
            MemoryBarrier();std::memcpy(&result,data,sizeof(result));MemoryBarrier();
            if(before==data->sequence){ok=result.magic==Magic&&result.version==1;break;}
        }
        UnmapViewOfFile(data);
    }
    CloseHandle(mapping);return ok;
}
inline bool requestRefresh(){HANDLE event=OpenEventW(EVENT_MODIFY_STATE,FALSE,RefreshName);if(!event)return false;BOOL ok=SetEvent(event);CloseHandle(event);return ok!=FALSE;}
inline bool serviceAlive(const Snapshot& data){const auto now=utcNow();return data.state!=Stopped&&data.heartbeatUtc&&(now<data.heartbeatUtc||now-data.heartbeatUtc<150000000ULL);}
}
