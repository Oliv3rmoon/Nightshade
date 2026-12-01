// SPDX-License-Identifier: GPL-3.0-or-later
#include <n64/n64.hpp>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace Node = ares::Node;
namespace N64 = ares::Nintendo64;

struct DiagnosticPlatform final : ares::Platform {
    bool a_pressed = false;
    int axis_x = 0;

    auto pak(Node::Object) -> nall::shared_pointer<nall::vfs::directory> override {
        return new nall::vfs::directory;
    }

    void input(Node::Input::Input input) override {
        if (input->name() == "A") input->cast<Node::Input::Button>()->setValue(a_pressed);
        if (input->name() == "X-Axis") input->cast<Node::Input::Axis>()->setValue(axis_x);
    }
};

constexpr std::uint32_t guest_address = 0x1000;
constexpr std::uint32_t dma_address = 0x2000;
constexpr std::uint32_t response_address = 0x2100;
constexpr std::uint32_t completion_address = response_address + 8;

void load_guest(const std::filesystem::path& binary) {
    std::ifstream file(binary, std::ios::binary);
    if (!file) throw std::runtime_error("unable to open guest binary");
    std::uint32_t address = guest_address;
    unsigned char instruction[4];
    while (file.read(reinterpret_cast<char*>(instruction), sizeof(instruction))) {
        if (address >= dma_address) throw std::runtime_error("guest overlaps the DMA buffer");
        std::uint32_t word = 0;
        for (auto byte : instruction) word = (word << 8) | byte;
        N64::rdram.ram.write<N64::Word>(address, word, "diagnostic program");
        address += sizeof(instruction);
    }
    if (file.bad() || file.gcount() != 0 || address == guest_address)
        throw std::runtime_error("guest must contain whole MIPS instructions");
}

void poll(const char* phase, std::uint32_t expected) {
    N64::rdram.ram.write<N64::Word>(completion_address, 0, "diagnostic record");
    // Start the original fixture directly in emulated RAM. No firmware instruction is run.
    N64::cpu.pipeline.setPc(0xffffffffa0000000ull | guest_address);
    for (unsigned instructions = 0; instructions < 100000; ++instructions) {
        N64::cpu.instruction();
        N64::cpu.synchronize();
        if (N64::rdram.ram.read<N64::Word>(completion_address, "diagnostic record") != 1) continue;
        const auto header = N64::rdram.ram.read<N64::Word>(response_address, "diagnostic record");
        const auto result = N64::rdram.ram.read<N64::Word>(response_address + 4, "diagnostic record");
        std::cout << phase << " header=0x" << std::hex << std::setfill('0') << std::setw(8)
                  << header << " state=0x" << std::setw(8) << result << '\n';
        if (header != 0xff010401 || result != expected) throw std::runtime_error("unexpected guest controller reply");
        return;
    }
    throw std::runtime_error("guest controller poll timed out");
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("expected the original controller-poll binary");
    DiagnosticPlatform emulator_platform;
    ares::platform = &emulator_platform;
    Node::System root;
    if (!N64::load(root, "[Nintendo] Nintendo 64 (NTSC)") || N64::system._BB())
        throw std::runtime_error("Nintendo 64 control machine was unavailable");
    auto n64_pad = N64::controllerPort1.port->allocate("Gamepad");
    if (!n64_pad || n64_pad->find<Node::Input::Button>("Power"))
        throw std::runtime_error("Nintendo 64 control machine exposes iQue controller inputs");
    root->unload();

    if (!N64::load(root, "[iQue] iQue Player") || !N64::system._BB())
        throw std::runtime_error("unable to construct the iQue machine");
    N64::option("Recompiler", "false");
    auto port = N64::controllerPort1.port;
    auto gamepad = port->allocate("Gamepad");
    if (!gamepad || !gamepad->find<Node::Input::Button>("Power"))
        throw std::runtime_error("iQue controller was unavailable");
    port->connect();
    root->power();
    load_guest(argv[1]);
    poll("neutral", 0);
    emulator_platform.a_pressed = true;
    emulator_platform.axis_x = 32767;
    poll("pressed", 0x80005500);
    emulator_platform.a_pressed = false;
    emulator_platform.axis_x = 0;
    poll("released", 0);
    root->unload();
    ares::platform = nullptr;
    std::cout << "PASS: iQue guest observed neutral, A plus stick, and released controller states\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "iQue controller diagnostic: " << e.what() << '\n';
    return 1;
}
