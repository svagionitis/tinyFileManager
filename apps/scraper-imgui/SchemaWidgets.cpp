/// @file SchemaWidgets.cpp
/// @brief Dear ImGui rendering for all 7 ScraperOptionType variants (ImGui 1.86+ compatible).
#include "SchemaWidgets.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

#include "ScraperConfigSchema.h"
#include "ScraperValueObjects.h"

namespace tfm::scraperui {

namespace {

void copyToBuf512(std::string_view src, std::array<char, 512U>& dst) noexcept {
    const std::size_t n{(src.size() < (dst.size() - 1U)) ? src.size() : (dst.size() - 1U)};
    if (n > 0U) {
        std::memcpy(dst.data(), src.data(), n);
    }
    dst[n] = '\0';
}

void attachTooltip(const std::string& desc) {
    if (!desc.empty() && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", desc.c_str());
    }
}

bool selectComboGetter(void* data, int idx, const char** outText) {
    const auto* choices{static_cast<const std::vector<std::string>*>(data)};
    if ((choices == nullptr) || (idx < 0) || (static_cast<std::size_t>(idx) >= choices->size())) {
        return false;
    }
    *outText = (*choices)[static_cast<std::size_t>(idx)].c_str();
    return true;
}

} // namespace

SchemaWidgetState::~SchemaWidgetState() noexcept {
    clearSecrets();
}

void SchemaWidgetState::clearSecrets() noexcept {
    for (auto& kv : secretBufs_) {
        tfm::scraper::secureZero(kv.second.data(), kv.second.size());
    }
    secretBufs_.clear();
}

void SchemaWidgetState::syncFromModel(const SchemaFormModel& form) {
    clearSecrets();
    textBufs_.clear();
    for (const SchemaFormRow& row : form.rows()) {
        if (row.def.type == tfm::scraper::ScraperOptionType::Text) {
            auto& buf{textBufs_[row.def.key]};
            buf.fill('\0');
            copyToBuf512(row.value.textValue, buf);
        } else if (row.def.type == tfm::scraper::ScraperOptionType::Secret) {
            auto& buf{secretBufs_[row.def.key]};
            buf.fill('\0');
            copyToBuf512(row.value.textValue, buf);
        }
    }
}

std::array<char, 512U>& SchemaWidgetState::bufferFor(const std::string& key, bool isSecret) {
    auto& mapRef{isSecret ? secretBufs_ : textBufs_};
    const auto it{mapRef.find(key)};
    if (it != mapRef.end()) {
        return it->second;
    }
    auto& buf{mapRef[key]};
    buf.fill('\0');
    return buf;
}

void drawSchemaForm(SchemaFormModel& form, SchemaWidgetState& state) {
    for (const SchemaFormRow& row : form.rows()) {
        if (!row.def.visible) {
            continue;
        }
        const std::string& key{row.def.key};
        const char* label{row.def.label.empty() ? key.c_str() : row.def.label.c_str()};

        ImGui::PushID(key.c_str());
        switch (row.def.type) {
            case tfm::scraper::ScraperOptionType::SectionLabel:
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::TextDisabled("%s", label);
                attachTooltip(row.def.description);
                break;

            case tfm::scraper::ScraperOptionType::Bool: {
                bool val{row.value.boolValue};
                if (ImGui::Checkbox(label, &val)) {
                    (void)form.setRowValue(key, tfm::scraper::ScraperOptionValue::makeBool(val));
                }
                attachTooltip(row.def.description);
                break;
            }

            case tfm::scraper::ScraperOptionType::Text: {
                auto& buf{state.bufferFor(key, false)};
                if (ImGui::InputText(label, buf.data(), buf.size())) {
                    (void)form.setRowValue(
                        key, tfm::scraper::ScraperOptionValue::makeText(buf.data()));
                }
                attachTooltip(row.def.description);
                break;
            }

            case tfm::scraper::ScraperOptionType::Secret: {
                auto& buf{state.bufferFor(key, true)};
                if (ImGui::InputText(label,
                                     buf.data(),
                                     buf.size(),
                                     ImGuiInputTextFlags_Password)) {
                    (void)form.setRowValue(
                        key, tfm::scraper::ScraperOptionValue::makeSecret(buf.data()));
                }
                attachTooltip(row.def.description);
                break;
            }

            case tfm::scraper::ScraperOptionType::Int: {
                int val{static_cast<int>(row.value.intValue)};
                if (ImGui::InputInt(label, &val)) {
                    std::int64_t nextVal{static_cast<std::int64_t>(val)};
                    if (row.def.minInt < row.def.maxInt) {
                        nextVal = std::clamp(nextVal, row.def.minInt, row.def.maxInt);
                    }
                    (void)form.setRowValue(key, tfm::scraper::ScraperOptionValue::makeInt(nextVal));
                }
                attachTooltip(row.def.description);
                break;
            }

            case tfm::scraper::ScraperOptionType::Select: {
                if (row.def.choices.empty()) {
                    ImGui::TextDisabled("%s (no choices)", label);
                    break;
                }
                int currentIdx{0};
                for (std::size_t i{0U}; i < row.def.choices.size(); ++i) {
                    if (row.def.choices[i] == row.value.textValue) {
                        currentIdx = static_cast<int>(i);
                        break;
                    }
                }
                auto choicesCopy{row.def.choices};
                if (ImGui::Combo(label,
                                 &currentIdx,
                                 &selectComboGetter,
                                 &choicesCopy,
                                 static_cast<int>(choicesCopy.size()))) {
                    (void)form.setRowValue(
                        key,
                        tfm::scraper::ScraperOptionValue::makeSelect(
                            choicesCopy[static_cast<std::size_t>(currentIdx)]));
                }
                attachTooltip(row.def.description);
                break;
            }

            case tfm::scraper::ScraperOptionType::MultiSelect: {
                ImGui::TextUnformatted(label);
                attachTooltip(row.def.description);
                ImGui::Indent();
                std::vector<std::string> selected{row.value.listValue};
                bool changed{false};
                for (const std::string& choice : row.def.choices) {
                    const auto it{std::find(selected.begin(), selected.end(), choice)};
                    bool checked{it != selected.end()};
                    if (ImGui::Checkbox(choice.c_str(), &checked)) {
                        changed = true;
                        if (checked && (it == selected.end())) {
                            selected.push_back(choice);
                        } else if (!checked && (it != selected.end())) {
                            selected.erase(it);
                        }
                    }
                }
                if (changed) {
                    (void)form.setRowValue(
                        key, tfm::scraper::ScraperOptionValue::makeList(std::move(selected)));
                }
                ImGui::Unindent();
                break;
            }
        }
        ImGui::PopID();
    }
}

} // namespace tfm::scraperui
