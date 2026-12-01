// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Cafe/Filesystem/fsc.h"
#include "Cafe/GraphicPack/GraphicPack2.h"
#include "Cafe/HW/Espresso/Debugger/Debugger.h"
#include "Cafe/HW/Espresso/Interpreter/PPCInterpreterInternal.h"
#include "Cafe/HW/Latte/Core/Latte.h"
#include "Cafe/HW/MMU/MMU.h"
#include "Cafe/OS/RPL/COSModule.h"
#include "Cafe/OS/RPL/rpl.h"
#include "Cafe/OS/RPL/rpl_structs.h"
#include "Cafe/OS/common/OSCommon.h"
#include "Cafe/OS/libs/coreinit/coreinit_DynLoad.h"
#include "Cafe/OS/libs/coreinit/coreinit_OSScreen.h"
#include "Cafe/OS/libs/vpad/vpad.h"
#include "config/ActiveSettings.h"
#include "../../headless/update_check/self_update_sha256.h"
#ifdef NIGHTSHADE_CEMU_GUEST_VIDEO
#include "cemu-guest-video.h"
#endif

#include <bit>
#include <cstdio>
#include <functional>
#include <sys/mman.h>

uint8* memory_base;
DebuggerDispatcher g_debuggerDispatcher;
LatteGPUState_t LatteGPUState{};
decltype(s_loggingFlagMask) s_loggingFlagMask{};
extern std::vector<RPLDependency*> s_rplDependencyList;

namespace {
constexpr std::size_t kGuestBytes = std::size_t{1} << 32;
constexpr uint32 kReturn = 0x0b000000;
constexpr uint32 kHeapStart = 0x14000000;
constexpr uint32 kHeapEnd = 0x15000000;
constexpr uint32 kSysBlock = 0x0e000000;
constexpr uint32 kSystemInfo = 0x0c000100;
constexpr std::array<uint32, 3> kBackground{0x236cd2ff, 0xf49932ff, 0x236cd2ff};
constexpr std::array<uint32, 3> kGlyphPixels{1488, 1116, 1488};
constexpr std::array<uint32, 2> kWidth{1280, 896};
constexpr std::array<uint32, 2> kHeight{720, 480};

unsigned frame{};
unsigned polls{};
std::array<unsigned, 2> flips{};
uint32 heap_next = kHeapStart;
uint32 system_next = kSysBlock;
std::optional<uint32> guest_exit;

uint32 Allocate(uint32& next, uint32 end, uint32 size, uint32 alignment) {
    if (!std::has_single_bit(alignment)) std::abort();
    const auto aligned = (uint64{next} + alignment - 1) & ~(uint64{alignment} - 1);
    if (aligned > end || size > end - aligned) std::abort();
    next = static_cast<uint32>(aligned + size);
    return static_cast<uint32>(aligned);
}

void ReturnZero(PPCInterpreter_t* cpu) {
    osLib_returnFromFunction(cpu, 0);
}

void AllocateAligned(PPCInterpreter_t* cpu) {
    osLib_returnFromFunction(cpu, Allocate(heap_next, kHeapEnd, cpu->gpr[3], cpu->gpr[4]));
}

void AllocateDefault(PPCInterpreter_t* cpu) {
    osLib_returnFromFunction(cpu, Allocate(heap_next, kHeapEnd, cpu->gpr[3], 8));
}

void ReadPad(PPCInterpreter_t* cpu) {
    constexpr uint32 button_a = 0x8000;
    const auto address = cpu->gpr[4];
    const auto error = cpu->gpr[6];
    if (cpu->gpr[3] != 0 || cpu->gpr[5] != 1 || address < 0x13ffe000 ||
        address > 0x14000000 - sizeof(VPADStatus) || error < 0x13ffe000 || error > 0x13fffffc)
        std::abort();
    auto* sample = reinterpret_cast<VPADStatus*>(memory_base + address);
    *sample = {};
    sample->hold = frame == 1 ? button_a : 0;
    sample->trig = frame == 1 ? button_a : 0;
    sample->release = frame == 2 ? button_a : 0;
    memory_writeU32(error, 0);
    ++polls;
    osLib_returnFromFunction(cpu, 1);
}

void AdvanceFrame(PPCInterpreter_t* cpu) {
    ++frame;
    ReturnZero(cpu);
}

void ReadProcessState(PPCInterpreter_t* cpu) {
    // Foreground for three frames, then an orderly ProcUI exit.
    osLib_returnFromFunction(cpu, frame < kBackground.size() ? 0 : 3);
}

void ExitGuest(PPCInterpreter_t* cpu) {
    guest_exit = cpu->gpr[3];
    cpu->instructionPointer = kReturn;
}

void RegisterServices() {
    // The fixture uses a single guest thread and no mounted devices.
    for (const auto* name : {
        "FSAInit", "FSAAddClient", "OSInitSpinLock", "OSUninterruptibleSpinLock_Acquire",
        "OSUninterruptibleSpinLock_Release", "OSFastMutex_Init", "OSFastMutex_Lock",
        "OSFastMutex_Unlock", "OSIsDebuggerInitialized", "OSGetCoreId",
        "OSEnableHomeButtonMenu", "DCFlushRange",
    }) osLib_addFunctionInternal("coreinit", name, ReturnZero);
    for (const auto* name : {"ProcUIInitEx", "ProcUIRegisterCallback", "ProcUIShutdown"})
        osLib_addFunctionInternal("proc_ui", name, ReturnZero);
    osLib_addFunctionInternal("coreinit", "OSGetTitleID",
        +[](PPCInterpreter_t* cpu) { osLib_returnFromFunction64(cpu, 0); });
    memory_writeU32(kSystemInfo, 248625000);
    osLib_addFunctionInternal("coreinit", "OSGetSystemInfo",
        +[](PPCInterpreter_t* cpu) { osLib_returnFromFunction(cpu, kSystemInfo); });
    osLib_addFunctionInternal("coreinit", "OSSleepTicks", AdvanceFrame);
    osLib_addFunctionInternal("coreinit", "exit", ExitGuest);
    osLib_addFunctionInternal("proc_ui", "ProcUIProcessMessages", ReadProcessState);
    osLib_addFunctionInternal("vpad", "VPADRead", ReadPad);
    coreinit::InitializeOSScreen();

    struct DataImport { const char* name; void (*handler)(PPCInterpreter_t*); };
    constexpr DataImport allocator_imports[] = {
        {"MEMAllocFromDefaultHeapEx", AllocateAligned},
        {"MEMAllocFromDefaultHeap", AllocateDefault},
        {"MEMFreeToDefaultHeap", ReturnZero},
    };
    uint32 slot = 0x0c000000;
    for (const auto& [name, handler] : allocator_imports) {
        memory_writeU32(slot, RPLLoader_MakePPCCallable(handler));
        osLib_addVirtualPointer("coreinit", name, slot);
        slot += sizeof(uint32);
    }
}

using FrameSink = std::function<void(unsigned, std::span<const std::byte>, uint32, uint32)>;

bool VerifyScreenFlips(const FrameSink& submit) {
    for (unsigned display = 0; display < kWidth.size(); ++display) {
        const auto& screen = LatteGPUState.osScreen.screen[display];
        const auto count = screen.flipRequestCount.load();
        if (count == flips[display]) continue;
        const uint32 bytes = coreinit::OSScreenGetBufferSizeEx(display) / 2;
        const uint32 pixel_count = kWidth[display] * kHeight[display];
        if (frame >= kBackground.size() || count != flips[display] + 1 || count != frame + 1 ||
            !screen.isEnabled || bytes != pixel_count * sizeof(uint32) ||
            screen.physPtr < kHeapStart || screen.physPtr > kHeapEnd - bytes * 2)
            return false;
        flips[display] = count;
        const auto* pixels = reinterpret_cast<const uint32be*>(
            memory_base + screen.physPtr + ((count - 1) & 1) * bytes);
        unsigned glyphs = 0;
        for (unsigned index = 0; index < pixel_count; ++index) {
            const uint32 pixel = pixels[index];
            if (pixel == 0xffffffff) ++glyphs;
            else if (pixel != kBackground[frame]) return false;
        }
        if (glyphs != kGlyphPixels[frame]) return false;
        std::printf("Frame %u %s %08x, %u glyph pixels\n", frame, display ? "DRC" : "TV",
                    kBackground[frame], glyphs);
        if (submit) {
            try {
                static_assert(sizeof(uint32be) == 4);
                const auto rgba = std::as_bytes(std::span{pixels, pixel_count});
                submit(display, rgba, kWidth[display], kHeight[display]);
            } catch (const std::exception& error) {
                std::fprintf(stderr, "Guest video: %s\n", error.what());
                return false;
            }
            std::printf("Vulkan readback matched frame %u %s, %u RGBA pixels\n",
                        frame, display ? "DRC" : "TV", pixel_count);
        }
    }
    return true;
}

bool RunPrismCrossing(std::span<uint8> image, const FrameSink& submit) {
    RPLLoader_InitState();
    RegisterServices();
    RPLLoader_AddDependency("prism-crossing.rpx", true);
    auto* module = RPLLoader_LoadFromMemory(image.data(), static_cast<sint32>(image.size()),
                                          "prism-crossing.rpx");
    if (!module) return false;
    for (auto* dep : s_rplDependencyList) {
        if (dep->isMainExecutable) dep->rplLoaderContext = module;
    }
    RPLLoader_SetMainModule(module);
    RPLLoader_Link();

    PPCInterpreter_t cpu{};
    cpu.instructionPointer = RPLLoader_GetModuleEntrypoint(module);
    cpu.gpr[1] = 0x13fff000;
    cpu.gpr[2] = RPLLoader_GetSDA2Base();
    cpu.gpr[13] = RPLLoader_GetSDA1Base();
    cpu.spr.LR = kReturn;
    PPCInterpreter_setCurrentInstance(&cpu);
    unsigned instructions = 0;
    bool frames_valid = true;
    while (instructions < 50000 && cpu.instructionPointer != kReturn) {
        const auto pc = cpu.instructionPointer;
        const auto text = module->regionMappingBase_text.GetMPTR();
        const bool guest_text = pc >= text && pc - text < module->regionSize_text;
        const bool trampoline = pc >= MEMORY_CODE_TRAMPOLINE_AREA_ADDR &&
                                pc - MEMORY_CODE_TRAMPOLINE_AREA_ADDR < MEMORY_CODE_TRAMPOLINE_AREA_SIZE;
        if ((pc & 3) || !(guest_text || trampoline)) break;
        if (memory_readU32(pc) == 0x0400ffd0) {
            std::fprintf(stderr, "Unimplemented fixture service: %s\n", memory_base + pc + 8);
            break;
        }
        PPCInterpreterSlim_executeInstruction(&cpu);
        ++instructions;
        if (!VerifyScreenFlips(submit)) { frames_valid = false; break; }
    }
    PPCInterpreter_setCurrentInstance(nullptr);
    RPLLoader_UnloadAll();
    std::printf("%u guest instructions, %u input polls, %u frames, %u/%u flips, exit=%d\n",
                instructions, polls, frame, flips[0], flips[1], guest_exit ? int(*guest_exit) : -1);
    return frames_valid && guest_exit == 0 && frame == 3 && polls == 3 &&
           flips == std::array<unsigned, 2>{3, 3} && RPLLoader_GetModuleList().empty();
}
} // namespace

// Platform hooks for this single-threaded fixture. The loader, export registry,
// PowerPC dispatch, and graphics memory writes are compiled from Cemu itself.
bool cemuLog_log(LogType, std::string_view message) {
    std::fprintf(stderr, "%.*s\n", int(message.size()), message.data());
    return true;
}
bool cemuLog_advancedPPCLoggingEnabled() { return false; }
std::span<COSModule*> GetCOSModules() { return {}; }
void GraphicPack2::NotifyModuleLoaded(const RPLModule*) {}
bool fsc_doesFileExist(const char*, int) { return false; }
void LatteBufferCache_notifyDCFlush(uint32, uint32) {}
PPCInterpreter_t* PPCCore_executeCallbackInternal(uint32) { std::abort(); }
uint64 PPCTimer_getFromRDTSC() { return 0; }
uint32 coreinit::OSDynLoad_GetAllocator(betype<MPTR>*, betype<MPTR>*) { std::abort(); }
auto coreinit::OSGetCurrentThread() -> decltype(coreinit::OSGetCurrentThread()) { return nullptr; }
namespace coreinit { void codeGenHandleICBI(uint32) {} }
MPTR coreinit_allocFromSysArea(uint32 size, uint32 alignment) {
    return Allocate(system_next, kSysBlock + (1u << 20), size, alignment);
}
bool ActiveSettings::LoadSharedLibrariesEnabled() { return false; }
uint8* memory_getPointerFromPhysicalOffset(uint32 address) { return memory_base + address; }
uint8* memory_getPointerFromVirtualOffset(uint32 address) { return memory_base + address; }
uint32 memory_getVirtualOffsetFromPointer(void* ptr) {
    return ptr ? static_cast<uint32>(static_cast<uint8*>(ptr) - memory_base) : 0;
}
void memory_writeU32(uint32 address, uint32 value) { *reinterpret_cast<uint32be*>(memory_base + address) = value; }
void memory_writeU8(uint32 address, uint8 value) { memory_base[address] = value; }
uint32 memory_readU32(uint32 address) { return *reinterpret_cast<const uint32be*>(memory_base + address); }

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ifstream file(argv[1], std::ios::binary | std::ios::ate);
    const auto length = file.tellg();
    if (length <= 0 || length > (1 << 20)) return 3;
    std::vector<uint8> image(static_cast<std::size_t>(length));
    if (!file.seekg(0).read(reinterpret_cast<char*>(image.data()), length)) return 3;
    // This executable is an assessment for the exact audited fixture.
    self_update_sha256 hash;
    std::uint8_t digest[32];
    self_update_sha256_start(&hash);
    self_update_sha256_add(&hash, image.data(), image.size());
    self_update_sha256_finish(&hash, digest);
    if (!self_update_sha256_matches(digest, "24839d6a8eb02062704fb167bf786c78a524655628f3af3a5ff52988311e1220")) {
        std::fputs("Expected the original audited Prism Crossing RPX.\n", stderr);
        return 3;
    }
    auto* mapping = mmap(nullptr, kGuestBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mapping == MAP_FAILED) return 4;
    memory_base = static_cast<uint8*>(mapping);
    bool passed = false;
    try {
#ifdef NIGHTSHADE_CEMU_GUEST_VIDEO
        Nightshade::WiiU::GuestVideo video;
        passed = RunPrismCrossing(image, [&](unsigned display, auto rgba, uint32 width, uint32 height) {
            video.Submit(display, rgba, width, height);
        });
#else
        passed = RunPrismCrossing(image, {});
#endif
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Cemu homebrew check: %s\n", error.what());
    }
    if (munmap(mapping, kGuestBytes) || !passed) return 1;
    std::puts("PASS: standalone Cemu loaded, linked, stepped, drew, and unloaded the original Prism Crossing RPX");
}
