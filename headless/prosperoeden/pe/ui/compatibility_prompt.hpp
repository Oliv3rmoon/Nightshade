// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "pe/ui/services.hpp"
#include "pe/ui/widgets.hpp"
#include "../../../compatibility_report.h"

#include <atomic>
#include <functional>
#include <future>

namespace pe::ui {

// The built-in launcher owns the whole dialog, even when a launcher pack is active.
class CompatibilityPrompt {
public:
    using Sender = std::function<bool(const std::string&, const std::string&, const std::atomic<bool>&)>;
    CompatibilityPrompt(std::optional<Nightshade::Compatibility::Draft> report, std::string_view release,
                        std::string directory, MenuBinding menu, Sender sender = {},
                        std::string destination = {});
    ~CompatibilityPrompt();
    bool Open() const { return !preview_.empty(); }
    void Press(Key key);
    void Tick();
    void Draw(gfx::DrawList& list, const Fonts& fonts) const;
    const std::string& Preview() const { return preview_; }
private:
    enum class Row { not_now, outcome, export_report, send };
    enum class Status { preview, choose_outcome, failed, exported, sending, send_failed, sent };
    std::optional<Nightshade::Compatibility::Draft> report_;
    std::string release_, directory_, preview_;
    Sender sender_;
    std::string destination_, receipt_;
    MenuBinding menu_;
    std::optional<Nightshade::Compatibility::Outcome> outcome_;
    Row row_ = Row::not_now;
    Status status_ = Status::preview;
    std::atomic<bool> transfer_stop_ = false;
    std::future<bool> transfer_;
};

} // namespace pe::ui
