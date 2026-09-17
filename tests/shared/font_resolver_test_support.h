#pragma once

#include "engine/core/error/error_code.h"
#include "engine/ui/ui_theme/ui_theme.h"

namespace duct::tests::ui_theme {

class FontResolver final : public duct::ui_theme::IFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::FontSpec& spec)
        -> duct::Result<duct::ui_theme::FontBinding> override {
        return duct::Result<duct::ui_theme::FontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

class ValidatingFontResolver final : public duct::ui_theme::IFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::FontSpec& spec)
        -> duct::Result<duct::ui_theme::FontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::FontBinding>::Err(duct::ErrorCode::InvalidData,
                                                                  "invalid font specification",
                                                                  duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::FontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

} // namespace duct::tests::ui_theme
