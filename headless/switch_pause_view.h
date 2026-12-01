// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "switch_pause_menu.h"
#include <memory>

namespace Eden::SwitchPause {

// Owned by the presentation thread. Open, draw and destroy in the same HUD context.
class View {
public:
    View();
    ~View();
    bool Open(const std::string& font_path);
    bool Draw(const MenuSurface& menu, Item item, int width, int height);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace Eden::SwitchPause
