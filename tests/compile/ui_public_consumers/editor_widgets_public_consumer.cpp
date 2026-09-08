#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "tests/support/ui_layout_scale_test_support.h"

int main() {
    duct::editor_widgets::ButtonDesc button{
        .scale = duct::test::MakeUiLayoutScale(),
    };
    duct::editor_widgets::SelectDesc select{};
    (void)button;
    (void)select;
    return 0;
}
