// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "retro_session.h"
#include "hardware_gl.h"
#include "diagnostic_n64.h"
#include "retro_inspect_check.h"
#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#ifdef NIGHTSHADE_SANITIZE
#include <sanitizer/lsan_interface.h>
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
using namespace Nightshade::Retro;
namespace fs = std::filesystem;
struct TestHost : Host {
    HardwareGL graphics;
    std::vector<std::uint8_t> pixels;
    unsigned frames=0, buttons=0, width=0, height=0;
    bool fail_open=false;
    std::uint64_t samples=0, energy=0;
    void Message(const std::string& text) override { std::cerr<<text; }
    void Video(const Frame&) override { assert(false && "N64 must use its negotiated GL framebuffer"); }
    bool SupportsHardware(const retro_hw_render_callback& r) override { return HardwareGL::Supports(r); }
    bool OpenHardware(const retro_hw_render_callback& r,const retro_game_geometry& g) override { return !fail_open && graphics.Open(r,g); }
    bool EnterHardware() override { return graphics.Enter(); }
    bool LeaveHardware() override { return graphics.Leave(); }
    void CloseHardware() override { graphics.Close(); }
    std::uintptr_t HardwareFramebuffer() override { return graphics.Framebuffer(); }
    retro_proc_address_t HardwareProcAddress(const char* name) override { return graphics.ProcAddress(name); }
    void HardwareVideo(unsigned w,unsigned h,bool origin) override {
        assert(origin && w<=graphics.Width() && h<=graphics.Height());
        width=w; height=h; pixels.resize(w*h*4);
        const auto prior_error=glGetError();
        if (prior_error) {
            std::cerr<<"core GL error before readback: 0x"<<std::hex<<prior_error<<std::dec<<'\n';
            for (unsigned p=1;p<100;++p) if (glIsProgram(p)) {
                GLint linked=0; glGetProgramiv(p,GL_LINK_STATUS,&linked);
                if (!linked) {
                    char text[8192]{}; glGetProgramInfoLog(p,sizeof(text),nullptr,text); std::cerr<<"program "<<p<<": "<<text<<'\n';
                    GLuint shaders[8]{}; GLsizei count=0; glGetAttachedShaders(p,8,&count,shaders);
                    for (GLsizei i=0;i<count;++i) { glGetShaderInfoLog(shaders[i],sizeof(text),nullptr,text); std::cerr<<"shader: "<<text<<'\n'; }
                }
            }
        }
        GLint previous=0; glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&previous);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,graphics.Framebuffer());
        glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        glBindFramebuffer(GL_READ_FRAMEBUFFER,previous);
        const auto read_error=glGetError();
        if (read_error) std::cerr<<"readback GL error: 0x"<<std::hex<<read_error<<std::dec<<'\n';
        assert(!read_error && !prior_error); ++frames;
    }
    void Audio(std::span<const std::int16_t> data,double rate) override {
        assert(rate>=8000 && rate<=384000); samples+=data.size()/2;
        for (auto v:data) energy+=std::abs(static_cast<int>(v));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port,unsigned device,unsigned index,unsigned id) override {
        if (port || index || device!=RETRO_DEVICE_JOYPAD) return 0;
        return id==RETRO_DEVICE_ID_JOYPAD_MASK ? static_cast<std::int16_t>(buttons) : id<16 && ((buttons>>id)&1);
    }
};
int main(int argc,char** argv) {
    assert(argc==6);
    const fs::path base=argv[2], output=argv[3]; fs::create_directories(base/"bios"); fs::create_directories(output);
    auto display=eglGetDisplay(EGL_DEFAULT_DISPLAY); EGLint major=0,minor=0,count=0;
    assert(eglInitialize(display,&major,&minor) && eglBindAPI(EGL_OPENGL_API));
    const EGLint attrs[]{EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config{}; assert(eglChooseConfig(display,attrs,&config,1,&count) && count);
    const EGLint pbuf[]{EGL_WIDTH,640,EGL_HEIGHT,480,EGL_NONE};
    auto surface=eglCreatePbufferSurface(display,config,pbuf);
    const EGLint ctx[]{EGL_CONTEXT_MAJOR_VERSION_KHR,4,EGL_CONTEXT_MINOR_VERSION_KHR,5,
        EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,EGL_NONE};
    auto frontend=eglCreateContext(display,config,EGL_NO_CONTEXT,ctx);
    assert(surface!=EGL_NO_SURFACE && frontend!=EGL_NO_CONTEXT && eglMakeCurrent(display,surface,surface,frontend));
    // Distinct state must survive the core's drawing and state operations.
    glViewport(11,13,201,207); glEnable(GL_SCISSOR_TEST); glScissor(7,9,101,103);
    const auto check_frontend=[&] {
        assert(eglGetCurrentContext()==frontend);
        GLint viewport[4]{}; glGetIntegerv(GL_VIEWPORT,viewport);
        assert(viewport[0]==11 && viewport[1]==13 && viewport[2]==201 && viewport[3]==207 && glIsEnabled(GL_SCISSOR_TEST));
        assert(glGetError()==GL_NO_ERROR);
    };
    void* library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if (!library) { std::cerr<<dlerror()<<'\n'; return 1; }
    Api api;
#define BIND(name) api.name=reinterpret_cast<decltype(api.name)>(dlsym(library,"retro_" #name)); assert(api.name)
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment); BIND(set_video_refresh);
    BIND(set_audio_sample); BIND(set_audio_sample_batch); BIND(set_input_poll); BIND(set_input_state);
    BIND(get_system_info); BIND(get_system_av_info); BIND(set_controller_port_device);
    BIND(load_game); BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    Launch launch{(base/"diagnostic.z64").string(),"nightshade-system:n64:test:diagnostic.z64",
        "mupen64plus_next",argv[5],(base/"bios").string(),(base/"saves").string(),
        {{"mupen64plus-cpucore",argv[4]}, {"mupen64plus-43screensize","640x480"}, {"mupen64plus-FrameDuping","False"}}};
    const auto rom=Test::DiagnosticN64();
    { std::ofstream file(launch.game_path,std::ios::binary); file.write(reinterpret_cast<const char*>(rom.data()),rom.size()); assert(file.good()); }
    TestHost host; Session session(host);
    Test::CheckInspection(api,launch);
    if (!session.Open(api,launch)) { std::cerr<<session.Error()<<'\n'; return 1; }
    const auto options=session.Options();
    const auto cpu=std::find_if(options.begin(),options.end(),[](const auto& o){return o.key=="mupen64plus-cpucore";});
    assert(cpu!=options.end() && cpu->selected==argv[4]);
    check_frontend();
    const auto run=[&](unsigned n) { for(unsigned i=0;i<n;++i) { assert(session.Run()); check_frontend(); } };
    run(90);
    const auto* ram=static_cast<const std::uint32_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
    assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM)>=4u*1024*1024);
    std::cerr<<"\nN64 marker="<<std::hex<<ram[0x100/4]<<" input="<<ram[0x108/4]<<' '<<ram[0x10c/4]<<std::dec
             <<" frames="<<host.frames<<" audio="<<host.energy<<'\n';
    assert(ram[0x100/4]==0x4e363454 && ram[0x104/4]>0 && host.frames>10 && host.energy>0);
    stbi_flip_vertically_on_write(1);
    assert(stbi_write_png((output/"N64-diagnostic.png").c_str(),host.width,host.height,4,host.pixels.data(),host.width*4));
    // Lower/middle/upper GL rows correspond to blue/green/red in the cartridge.
    for (unsigned band=0;band<3;++band) {
        const auto at=((host.height*(1+band*2)/6)*host.width+host.width/2)*4;
        const unsigned channel=2-band;
        std::cerr<<"pixel "<<band<<": "<<unsigned(host.pixels[at])<<','<<unsigned(host.pixels[at+1])<<','<<unsigned(host.pixels[at+2])<<'\n';
        assert(host.pixels[at+channel]>180 && host.pixels[at+(channel+1)%3]<80 && host.pixels[at+(channel+2)%3]<80);
    }
    const auto idle=ram[0x108/4];
    // The core's published RetroPad layout maps B to the N64 A button.
    host.buttons=1u<<RETRO_DEVICE_ID_JOYPAD_B; run(5);
    assert((ram[0x108/4]^idle)&0x80);
    assert(session.SaveState(0)); check_frontend();
    const auto heartbeat=ram[0x104/4]; run(4); assert(ram[0x104/4]>heartbeat);
    assert(session.LoadState(0)); check_frontend(); assert(ram[0x104/4]==heartbeat);
    run(2);
    auto* battery=static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
    const auto battery_size=api.get_memory_size(RETRO_MEMORY_SAVE_RAM); assert(battery && battery_size>0);
    battery[battery_size-1]=0x5a;
    assert(session.Close()); check_frontend();
    assert(!host.graphics.Texture());
    // Failed GPU creation and closing before the first frame must never resume
    // a coroutine which has not started, or consume old session state.
    const auto frames=host.frames;
    host.fail_open=true; assert(!session.Open(api,launch)); host.fail_open=false; check_frontend();
    assert(host.frames==frames);
    assert(session.Open(api,launch));
    battery=static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
    assert(battery && battery[battery_size-1]==0x5a);
    assert(session.Close()); check_frontend(); assert(host.frames==frames);
    assert(session.Open(api,launch)); run(3); assert(session.Close()); check_frontend();
    auto after=launch; after.save_directory+="-after-session";
    Test::CheckInspection(api,after);
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroyContext(display,frontend); eglDestroySurface(display,surface); eglTerminate(display);
#ifdef NIGHTSHADE_SANITIZE
    // Keep symbols mapped for actionable leak stacks before unloading the DSO.
    __lsan_do_recoverable_leak_check();
#endif
    dlclose(library);
    std::cout<<"N64 CPU, GL framebuffer colors, audio, input, states, battery reload, failed-open cleanup, repeat sessions and context isolation passed ("<<argv[4]<<", "<<argv[5]<<").\n";
}
