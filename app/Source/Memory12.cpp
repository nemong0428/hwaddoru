// Kept apart from JUCE: the system headers define names that JUCE uses too.
#include <cstdint>
#if defined(__APPLE__)
#include <mach/mach.h>
#include <sys/sysctl.h>
#elif defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

namespace hw {
std::uint64_t memoryInUse12(){
#if defined(__APPLE__)
    task_vm_info_data_t info{};
    mach_msg_type_number_t size=TASK_VM_INFO_COUNT;
    if(task_info(mach_task_self(),TASK_VM_INFO,(task_info_t)&info,&size)==KERN_SUCCESS)return info.phys_footprint;
#elif defined(_WIN32)
    PROCESS_MEMORY_COUNTERS info{};
    if(K32GetProcessMemoryInfo(GetCurrentProcess(),&info,sizeof(info)))return info.PagefileUsage;
#endif
    return 0;
}
std::uint64_t memoryInstalled12(){
#if defined(__APPLE__)
    std::uint64_t bytes=0;size_t size=sizeof(bytes);
    if(sysctlbyname("hw.memsize",&bytes,&size,nullptr,0)==0)return bytes;
#elif defined(_WIN32)
    MEMORYSTATUSEX info{};info.dwLength=sizeof(info);
    if(GlobalMemoryStatusEx(&info))return info.ullTotalPhys;
#endif
    return 0;
}
}
