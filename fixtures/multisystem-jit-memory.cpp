// SPDX-License-Identifier: GPL-3.0-or-later
// Execute only this original return-value fixture in owned code-cache mappings.
#include "NightshadeJitMemory.h"
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <fcntl.h>
#include <map>
#include <string>
#include <sys/mman.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif

#ifdef NIGHTSHADE_PS5
namespace {
int failure=0;
struct Owned { int fd; std::size_t size; };
std::map<void*,Owned> owned;
}
namespace Common {
void* AllocateMemoryPages(std::size_t size) noexcept {
    if (failure==1) return nullptr;
#ifdef __APPLE__
    int fd=-1;
    void* p=mmap(nullptr,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);assert(p!=MAP_FAILED);
#else
    int fd=memfd_create("nightshade-ds-jit-native-mock",MFD_CLOEXEC);assert(fd>=0);
    assert(ftruncate(fd,size)==0);
    void* p=mmap(nullptr,size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);assert(p!=MAP_FAILED);
#endif
    owned.emplace(p,Owned{fd,size});return p;
}
void* MapExecutableAlias(void* pointer,std::size_t size) noexcept {
    if (failure==2) return nullptr;
    if (failure==3) return pointer;
    auto m=owned.at(pointer);assert(m.size==size);
#ifdef __APPLE__
    mach_vm_address_t address=0;vm_prot_t current=0,maximum=0;
    assert(mach_vm_remap(mach_task_self(),&address,size,0,VM_FLAGS_ANYWHERE,
                        mach_task_self(),reinterpret_cast<mach_vm_address_t>(pointer),false,
                        &current,&maximum,VM_INHERIT_NONE)==KERN_SUCCESS);
    void* p=reinterpret_cast<void*>(address);assert(mprotect(p,size,PROT_READ|PROT_EXEC)==0);
#else
    void* p=mmap(nullptr,size,PROT_READ|PROT_EXEC,MAP_SHARED,m.fd,0);
#endif
    return p==MAP_FAILED?nullptr:p;
}
void FreeMemoryPages(void* p) noexcept {
    auto m=owned.at(p);assert(munmap(p,m.size)==0);
    if (m.fd>=0) assert(close(m.fd)==0);
    owned.erase(p);
}
}
#endif

static void CheckPermissions(void* pointer, std::size_t size, int expected) {
#ifdef __APPLE__
    mach_vm_address_t address=reinterpret_cast<mach_vm_address_t>(pointer);
    mach_vm_size_t length=0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count=VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object=MACH_PORT_NULL;
    assert(mach_vm_region(mach_task_self(),&address,&length,VM_REGION_BASIC_INFO_64,
                         reinterpret_cast<vm_region_info_t>(&info),&count,&object)==KERN_SUCCESS);
    assert(address<=reinterpret_cast<mach_vm_address_t>(pointer) &&
           address+length>=reinterpret_cast<mach_vm_address_t>(pointer)+size);
    assert(info.protection==expected);
    if (object!=MACH_PORT_NULL) assert(mach_port_deallocate(mach_task_self(),object)==KERN_SUCCESS);
#else
    std::ifstream maps("/proc/self/maps");std::string line;bool found=false;
    const auto address=reinterpret_cast<std::uintptr_t>(pointer);
    while (std::getline(maps,line)) {
        unsigned long start=0,end=0;char access[5]{};
        if (std::sscanf(line.c_str(),"%lx-%lx %4s",&start,&end,access)!=3) continue;
        if (address<start || address+size>end) continue;
        const int actual=(access[0]=='r'?PROT_READ:0)|(access[1]=='w'?PROT_WRITE:0)|(access[2]=='x'?PROT_EXEC:0);
        assert(actual==expected);found=true;break;
    }
    assert(found);
#endif
}

int main() {
    using namespace melonDS::NightshadeJit;
    const auto page=static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    assert(!Allocate(0) && !Allocate(page+1));
#ifdef NIGHTSHADE_PS5
    for (failure=1;failure<=3;++failure) {
        assert(!Allocate(page));assert(owned.empty());
    }
    failure=0;
#endif
    for (unsigned iteration=0;iteration<16;++iteration) {
        void* execute=Allocate(page);void* write=Writable(execute);
        assert(execute && write && execute!=write);
        CheckPermissions(write,page,PROT_READ|PROT_WRITE);
        CheckPermissions(execute,page,PROT_READ|PROT_EXEC);
        // mov eax, 42; ret
        const std::uint8_t fixture[]={0xb8,42,0,0,0,0xc3};
        std::memcpy(write,fixture,sizeof(fixture));
        Publish(execute,page);
        auto call=reinterpret_cast<int(*)()>(execute);
        assert(call()==42);
        static_cast<std::uint8_t*>(write)[1]=97;
        Publish(execute,page);
        assert(call()==97);
        CheckPermissions(write,page,PROT_READ|PROT_WRITE);
        CheckPermissions(execute,page,PROT_READ|PROT_EXEC);
        void* second=Allocate(page);assert(second && second!=execute && Writable(second)!=write);
        std::memcpy(Writable(second),fixture,sizeof(fixture));
        Publish(second,page);
        assert(reinterpret_cast<int(*)()>(second)()==42 && call()==97);
        Free(second);Free(execute);
        assert(!Writable(second) && !Writable(execute));
#ifdef NIGHTSHADE_PS5
        assert(owned.empty());
#endif
    }
    std::puts("PASS: distinct RW/NX and RX mappings execute and update owned code; repeated release and allocation-failure cleanup pass");
}
