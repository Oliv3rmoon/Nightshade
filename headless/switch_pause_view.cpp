// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "switch_pause_view.h"
#include "systems/pause_menu_style.h"
#include "pe/core/file.hpp"
#include "pe/gfx/gl_batch.hpp"

namespace Eden::SwitchPause {

struct View::State {
    pe::gfx::GlBatch batch;
    pe::gfx::Font font;
    std::uint32_t texture = 0;
    ~State() { if (texture) batch.delete_texture(texture); }
};

View::View() : state_(std::make_unique<State>()) {}
View::~View() = default;

bool View::Open(const std::string& font_path) {
    std::string bytes;
    if (!pe::read_file(font_path, &bytes) || !state_->font.load(bytes) || !state_->batch.init()) return false;
    state_->texture = state_->batch.create_font_texture(state_->font);
    return state_->texture != 0;
}

bool View::Draw(const MenuSurface& menu, Item item, int width, int height) {
    if (width <= 0 || height <= 0 || !state_->texture) return false;
    using pe::gfx::Color;
    pe::gfx::DrawList list;
    const auto& font = state_->font;
    const auto texture = state_->texture;
    Nightshade::Systems::DrawPauseShell(list, font, texture, menu.title, menu.access);
    const auto row = [&](Item choice, float y, std::string_view label) {
        if (item == choice) Nightshade::Systems::DrawPauseFocus(list, {460, y, 1000, 62}, 10, menu.access);
        list.text(font, texture, label, 487, y + 31 + menu.access.Grown(10), menu.access.Grown(25), Color::rgb(0xffffff));
    };
    row(Item::resume, 330, "Resume game");
    row(Item::library, 402, "Return to Library");
    const auto hints = menu.confirm + " chooses    " + menu.back + " resumes";
    list.text(font, texture, hints, 470, 785, menu.access.Grown(22), Color::rgb(menu.access.contrast ? 0xffffff : 0xc9c3d1));
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(.012f, .012f, .018f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    state_->batch.sync_font_texture(texture, font);
    state_->batch.draw(list, pe::gfx::fit_viewport(width, height), width, height);
    return glGetError() == GL_NO_ERROR;
}

} // namespace Eden::SwitchPause
