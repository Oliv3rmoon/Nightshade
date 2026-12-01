// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "pe/ui/services.hpp"
#include "pe/ui/widgets.hpp"
#include "../../../compatibility_report.h"

namespace pe::ui {

// The built-in launcher owns the whole dialog, even when a launcher pack is active.
class CompatibilityPrompt {
public:
    CompatibilityPrompt(std::optional<Nightshade::Compatibility::Draft> report, std::string_view release,
                        std::string directory, MenuBinding menu);
    bool Open() const { return !preview_.empty(); }
    void Press(Key key);
    void Draw(gfx::DrawList& list, const Fonts& fonts) const;
    const std::string& Preview() const { return preview_; }
private:
    enum class Row { not_now, outcome, export_report };
    enum class Status { preview, choose_outcome, failed, exported };
    std::optional<Nightshade::Compatibility::Draft> report_;
    std::string release_, directory_, preview_;
    MenuBinding menu_;
    std::optional<Nightshade::Compatibility::Outcome> outcome_;
    Row row_ = Row::not_now;
    Status status_ = Status::preview;
};

} // namespace pe::ui
