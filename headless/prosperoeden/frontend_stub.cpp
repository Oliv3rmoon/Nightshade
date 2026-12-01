// SPDX-License-Identifier: GPL-3.0-or-later
// Builds without the PS5 OpenGL SDK have no launcher: it draws with OpenGL.
#include "frontend.h"

#include "diagnostics.h"

std::string SelectProsperoEdenGame(Eden::Multiplayer::RoomClient&, const std::string&, bool* system_settings,
                                 std::optional<Nightshade::Compatibility::Draft>, bool* resume_frame,
                                 std::string* selected_cover, const Eden::GraphicsRecovery::Offer&) {
    if (resume_frame) *resume_frame = false;
    if (system_settings) *system_settings = false;
    if (selected_cover) selected_cover->clear();
    Eden::Report("menu", "This build has no launcher (it needs the PS5 OpenGL SDK)");
    return {};
}
