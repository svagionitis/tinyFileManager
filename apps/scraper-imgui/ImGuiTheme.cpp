/// @file ImGuiTheme.cpp
/// @brief Implementation of ImGui 1.86-compatible Dark/Light palettes and Unicode font loading.
#include "ImGuiTheme.h"

#include <array>
#include <filesystem>

#include <imgui.h>

#include "ThemeImagePolicy.h"

namespace tfm::scraperui {

namespace {

float clampScale(float dpiScale) noexcept {
    if (!(dpiScale >= 1.0F)) {
        return 1.0F;
    }
    if (dpiScale > 3.0F) {
        return 3.0F;
    }
    return dpiScale;
}

} // namespace

void applyTheme(UiTheme theme, float dpiScale) {
    ImGuiStyle style{};
    if (theme == UiTheme::Light) {
        ImGui::StyleColorsLight(&style);
    } else {
        ImGui::StyleColorsDark(&style);
    }
    style.WindowRounding = 0.0F;
    style.ChildRounding = 3.0F;
    style.FrameRounding = 4.0F;
    style.GrabRounding = 3.0F;
    style.TabRounding = 3.0F;
    style.ScaleAllSizes(clampScale(dpiScale));
    ImGui::GetStyle() = style;
}

bool loadUnicodeFont(ImGuiIO& io, float dpiScale) {
    static constexpr std::array<const char*, 5U> kCandidates{
#ifdef _WIN32
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
        "C:\\Windows\\Fonts\\tahoma.ttf",
        "C:\\Windows\\Fonts\\calibri.ttf",
        "C:\\Windows\\Fonts\\verdana.ttf",
#else
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
#endif
    };

    const float pxSize{15.0F * clampScale(dpiScale)};
    static constexpr ImWchar kGreekRanges[]{0x0370, 0x03FF, 0x1F00, 0x1FFF, 0};
    ImFontGlyphRangesBuilder builder{};
    builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
    builder.AddRanges(kGreekRanges);
    builder.AddRanges(io.Fonts->GetGlyphRangesCyrillic());
    static ImVector<ImWchar> sRanges{};
    sRanges.clear();
    builder.BuildRanges(&sRanges);

    for (const char* path : kCandidates) {
        std::error_code ec{};
        if (!std::filesystem::is_regular_file(path, ec)) {
            continue;
        }
        if (io.Fonts->AddFontFromFileTTF(path, pxSize, nullptr, sRanges.Data) != nullptr) {
            return true;
        }
    }
    (void)io.Fonts->AddFontDefault();
    return false;
}

} // namespace tfm::scraperui
