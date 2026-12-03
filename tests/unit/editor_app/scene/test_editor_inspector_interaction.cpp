#include "editor-app/app/product/dispatch/editor_asset_browser_session.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "tests/shared/ui_draw_test_support.h"

#include "editor-app/app/product/editor_asset_references.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "engine/camera/camera_component.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/io/atomic_file.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command.h"
#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/shared/temp_dir.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {
namespace {

class FailRevertCommand final : public editor_framework::ICommand {
  public:
    explicit FailRevertCommand(int& value, int newValue) : value_(&value), newValue_(newValue) {}

    auto Apply(editor_framework::ICommandContext&) -> Result<void> override {
        *value_ = newValue_;
        return Result<void>::Ok();
    }

    auto Revert(editor_framework::ICommandContext&) -> Result<void> override {
        return Result<void>::Err(ErrorCode::InvalidData, "Inspector revert failed",
                                 ErrorSubsystem::Editor);
    }

    auto Label() const -> std::string_view override { return "Fail Revert"; }

  private:
    int* value_ = nullptr;
    int newValue_ = 0;
};

[[nodiscard]] auto MakeFrame(std::span<const core::SceneEntityId> selected,
                             std::optional<core::SceneEntityId> primary) -> ProductFrameView {
    return {
        .frameSerial = 1,
        .activeDocumentName = "Inspector",
        .selectedEntities = selected,
        .primarySelection = primary,
        .activeToolName = "select",
    };
}

[[nodiscard]] auto FindInspectorKey(const inspector::Model& model, std::string_view label)
    -> UiKey {
    for (const inspector::SectionModel& section : model.sections) {
        for (const inspector::RowModel& row : section.rows) {
            const bool matches =
                std::visit([label](const auto& typed) { return typed.label == label; }, row);
            if (!matches) {
                continue;
            }
            return std::visit(
                [](const auto& typed) -> UiKey {
                    if constexpr (requires { typed.key; }) {
                        return typed.key;
                    } else {
                        return {};
                    }
                },
                row);
        }
    }
    return {};
}

[[nodiscard]] auto PropertyEditing(const inspector::Model& model, std::string_view label)
    -> std::optional<bool> {
    for (const inspector::SectionModel& section : model.sections) {
        for (const inspector::RowModel& row : section.rows) {
            std::optional<bool> editing;
            std::visit(
                [label, &editing](const auto& typed) {
                    if constexpr (requires { typed.editing; }) {
                        if (typed.label == label) {
                            editing = typed.editing;
                        }
                    }
                },
                row);
            if (editing.has_value()) {
                return editing;
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto CountPropertyPhase(std::span<const inspector::Intent> intents,
                                      inspector::PropertyEditPhase phase) -> std::size_t {
    std::size_t count = 0;
    for (const inspector::Intent& intent : intents) {
        const auto* edit = std::get_if<inspector::EditPropertyIntent>(&intent);
        if (edit != nullptr && edit->phase == phase) {
            ++count;
        }
    }
    return count;
}

struct InspectorDrawSupport : duct::tests::ui_draw::Context {
    inspector::Fonts fonts;
    editor_widgets::ColorPickerState colorPicker;
    inspector::RotationEditState rotationEdit;
    std::uint64_t inputGeneration = 0;

    auto Initialize() -> duct::Result<void> {
        DUCT_TRY(duct::tests::ui_draw::Context::Initialize());
        const auto* current = theme.Current();
        fonts = {
            .body = current->fonts[static_cast<std::size_t>(ui_theme::FontRole::Body)],
            .panelTitle = current->fonts[static_cast<std::size_t>(ui_theme::FontRole::PanelTitle)],
        };
        return duct::Result<void>::Ok();
    }
};

[[nodiscard]] auto MakeInspectorStyle() -> inspector::Style {
    return {
        .panel = 0xFF181818U,
        .toolbar = 0xFF202020U,
        .border = 0xFF303030U,
        .borderStrong = 0xFF404040U,
        .surfaceActive = 0xFF202020U,
        .raised = 0xFF282828U,
        .headerShadow = 0xFF060606U,
        .accent = 0xFF0080FFU,
        .accentHigh = 0xFF20A0FFU,
        .text = 0xFFFFFFFFU,
        .textSecondary = 0xFFB0B0B0U,
        .textMuted = 0xFF707070U,
        .axisColors = {0xFF0080FFU, 0xFF68A06CU, 0xFF6282BAU},
        .meshGradient = {0xFF717065U, 0xFF383730U, 0xFF1E1D19U, 0xFF47463EU},
        .materialBase = 0xFF35332FU,
        .materialMid = 0xFF5B574EU,
        .materialHighlight = 0xFF918C7DU,
        .materialOutline = 0xFF767369U,
    };
}

[[nodiscard]] auto DrawInspectorModel(dgui::Runtime& runtime, InspectorDrawSupport& support,
                                      const inspector::Model& model,
                                      std::optional<dgui::InputState> input = std::nullopt)
    -> Result<inspector::DrawResult> {
    dgui::test::ImGuiWindowScope window{"inspector", 360.0F, 280.0F};
    auto ui = support.ui;
    auto scaleEnvironment = ui_runtime::MakeScaleEnvironment(1.0F, 1.0F);
    if (scaleEnvironment.IsErr()) {
        return Result<inspector::DrawResult>::Err(std::move(scaleEnvironment).TakeError());
    }
    ui.scale = scaleEnvironment.Unwrap();
    auto frameResult = dgui::test::BeginFrame(runtime, ui);
    if (frameResult.IsErr()) {
        return Result<inspector::DrawResult>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return Result<inspector::DrawResult>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    DUCT_TRY_ASSIGN(const auto nativeInput, dgui::QueryInputState(frame.Context()));
    auto result = inspector::Draw(
        canvas, frame.Context(),
        {.rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}},
         .model = model,
         .fonts = support.fonts,
         .style = MakeInspectorStyle(),
         .input = input.value_or(nativeInput),
         .colorPicker = &support.colorPicker,
         .rotationEdit = &support.rotationEdit,
         .inputGeneration = support.inputGeneration});
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return Result<inspector::DrawResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto Owner(UiKey key, bool inside = true) -> inspector::OwnerObservation {
    return {.paneDrawn = true, .observedKey = key, .pointerInsideControl = inside};
}

class InspectorInteractionFixture : public ::testing::Test {
  protected:
    void SetUp() override {
        world_ = std::make_unique<ecs::World>();
        sceneWorld_ = std::make_unique<scene::World>(*world_);
        auto reflResult = editor_framework::ReflectionContext::Create();
        ASSERT_TRUE(reflResult.IsOk()) << reflResult.GetError().Message();
        reflection_ =
            std::make_unique<editor_framework::ReflectionContext>(std::move(reflResult).Unwrap());
        serializer_ = std::make_unique<scene::Serializer>(reflection_->Types());

        editContext_.sceneWorld = sceneWorld_.get();
        coordinator_.SetToolManager(&tools_);
        ASSERT_TRUE(tools_.Register(std::make_unique<SelectTool>()).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<TranslateTool>()).IsOk());
        ASSERT_TRUE(tools_.Activate("select").IsOk());

        auto docResult = editor::SceneDocument::Create(
            editor::SceneDocumentSource::Unsaved("Inspector.ductscene"), *sceneWorld_, *serializer_,
            editContext_.commandStack, std::nullopt, 1, false);
        ASSERT_TRUE(docResult.IsOk()) << docResult.GetError().Message();
        document_ = std::move(docResult).Unwrap();
        coordinator_.SetActiveDocument(document_.get());

        auto created = sceneWorld_->CreateEntity();
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        entity_ = created.Unwrap();
        id_ = *sceneWorld_->GetSceneId(entity_);
        ASSERT_TRUE(world_->AddComponent<camera::CameraComponent>(entity_).IsOk());
        ASSERT_TRUE(coordinator_
                        .RequestSelection(SelectionRequest{.source = SelectionSource::Hierarchy,
                                                           .targets = {id_}})
                        .IsOk());

        ASSERT_TRUE(Reproject().IsOk());
        positionKey_ = FindInspectorKey(projection_->Model(), "Position");
        activeKey_ = FindInspectorKey(projection_->Model(), "Active");
        projectionKey_ = FindInspectorKey(projection_->Model(), "Projection");
        ASSERT_TRUE(positionKey_.IsValid());
        ASSERT_TRUE(activeKey_.IsValid());
        ASSERT_TRUE(projectionKey_.IsValid());
        beforePosition_ = world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position;
    }

    auto Reproject() -> Result<void> {
        const std::array selected{id_};
        std::optional<UiKey> editing;
        if (const auto* key = interaction_.InspectorKey()) {
            editing = *key;
        }
        auto projected = InspectorProjection::Project({.sceneWorld = sceneWorld_.get(),
                                                       .reflection = reflection_.get(),
                                                       .frame = MakeFrame(selected, id_),
                                                       .uiState = &uiState_,
                                                       .editingProperty = editing});
        if (projected.IsErr()) {
            return Result<void>::Err(std::move(projected).TakeError());
        }
        projection_ = std::make_unique<InspectorProjection>(std::move(projected).Unwrap());
        return Result<void>::Ok();
    }

    auto Dispatch(std::span<const inspector::Intent> intents,
                  const inspector::OwnerObservation& owner) -> Result<void> {
        return coordinator_.DispatchInspector(intents, owner, *projection_, *reflection_);
    }

    auto DrawPositionInspector(dgui::Runtime& runtime, InspectorDrawSupport& support)
        -> Result<inspector::DrawResult> {
        coordinator_.BeginFrame();
        DUCT_TRY(Reproject());
        const std::array rows{inspector::RowModel{inspector::Float3RowModel{
            .key = positionKey_,
            .label = "Position",
            .value = world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
            .editing = interaction_.InspectorKey() != nullptr}}};
        const std::array sections{inspector::SectionModel{
            .key = UiKey{20}, .title = "TRANSFORM", .bodySurfaceHeight = 24, .rows = rows}};
        const inspector::Model model{
            .identity = {.name = "Inspector", .typeLabel = "Scene Entity", .status = "Editable"},
            .sections = sections};
        support.inputGeneration = coordinator_.InspectorInputGeneration();
        DUCT_TRY_ASSIGN(auto drawn, DrawInspectorModel(runtime, support, model));
        InspectorIntentDispatcher dispatcher;
        DUCT_TRY(RouteInspectorIntents({.dispatcher = &dispatcher,
                                        .state = &uiState_,
                                        .projection = projection_.get(),
                                        .sceneEdit = &coordinator_,
                                        .intents = drawn.intents,
                                        .owner = &drawn.owner,
                                        .reflection = reflection_.get()}));
        DUCT_TRY(coordinator_.EndFrame());
        return Result<inspector::DrawResult>::Ok(std::move(drawn));
    }

    [[nodiscard]] auto MakeObservation(core::SceneEntityId entityId, const scene::Transform& source,
                                       const scene::Transform& candidate, bool usingGizmo,
                                       bool changed) -> GizmoObservation {
        GizmoObservation observation;
        observation.entityId = entityId;
        observation.source = source;
        observation.candidate = candidate;
        observation.available = true;
        observation.usingGizmo = usingGizmo;
        observation.changed = changed;
        observation.started = usingGizmo;
        observation.ended = !usingGizmo;
        return observation;
    }

    scene::World& SceneWorld() { return *sceneWorld_; }
    editor_framework::IDocument& Document() { return *document_; }

    editor_framework::EditContext editContext_{};
    SceneInteractionSession interaction_{};
    SelectionController selection_{};
    SceneEditCoordinator coordinator_{editContext_, interaction_, selection_};
    ToolManager tools_{};
    InspectorUiState uiState_{};

    std::unique_ptr<ecs::World> world_;
    std::unique_ptr<scene::World> sceneWorld_;
    std::unique_ptr<editor_framework::ReflectionContext> reflection_;
    std::unique_ptr<scene::Serializer> serializer_;
    std::unique_ptr<editor_framework::IDocument> document_;
    std::unique_ptr<InspectorProjection> projection_;
    ecs::EntityHandle entity_{};
    core::SceneEntityId id_{};
    UiKey positionKey_{};
    UiKey activeKey_{};
    UiKey projectionKey_{};
    math::float3 beforePosition_{};
};

TEST_F(InspectorInteractionFixture, LayerSelectorRoutesMixedAndLockedSelectionThroughUndo) {
    const auto b = SceneWorld().CreateEntity().Unwrap();
    const auto bId = *SceneWorld().GetSceneId(b);
    const auto layer = SceneWorld().CreateLayer("Architecture", {1, 2, 3}).Unwrap();
    ASSERT_TRUE(SceneWorld().SetEntityLayer(id_, layer).IsOk());
    ASSERT_TRUE(SceneWorld().SetLayerFlags(layer, false, true).IsOk());
    const std::array selected{id_, bId};
    ASSERT_TRUE(coordinator_.RequestSelection({.targets = {bId, id_}}).IsOk());
    const auto project = [&](std::span<const core::SceneEntityId> selection) {
        return InspectorProjection::Project({.sceneWorld = &SceneWorld(),
                                             .reflection = reflection_.get(),
                                             .frame = MakeFrame(selection, id_),
                                             .uiState = &uiState_,
                                             .readOnly = true,
                                             .lockSource = coordinator_.FindLockSource(id_)});
    };
    const auto mixed = project(selected);
    ASSERT_TRUE(mixed.IsOk());
    const auto& identity = mixed.Unwrap().Model().identity;
    ASSERT_EQ(identity.layers.size(), 2U);
    EXPECT_EQ(identity.typeLabel, "2 objects");
    EXPECT_EQ(identity.layers[1].colorSrgb, (std::array<std::uint8_t, 3>{1, 2, 3}));
    EXPECT_FALSE(identity.selectedLayer);
    EXPECT_TRUE(identity.locked);
    EXPECT_EQ(mixed.Unwrap().Model().sections.front().title, "Camera Component");

    InspectorIntentDispatcher dispatcher;
    const auto assign = [&](const InspectorProjection& projection, std::size_t index) {
        const std::array intents{inspector::Intent{inspector::SetEntityLayerIntent{index}}};
        return RouteInspectorIntents({.dispatcher = &dispatcher,
                                      .state = &uiState_,
                                      .projection = &projection,
                                      .sceneEdit = &coordinator_,
                                      .intents = intents,
                                      .reflection = reflection_.get()});
    };
    ASSERT_TRUE(assign(mixed.Unwrap(), 1).IsOk());
    EXPECT_EQ(SceneWorld().GetEntityLayer(bId), layer);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(SceneWorld().GetEntityLayer(bId), scene::kDefaultSceneLayerId);
    EXPECT_EQ(SceneWorld().GetEntityLayer(id_), layer);
    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    EXPECT_EQ(SceneWorld().GetEntityLayer(bId), layer);

    ASSERT_TRUE(coordinator_.RequestSelection({.targets = {id_}}).IsOk());
    const auto single = project(std::span{&id_, 1});
    ASSERT_TRUE(single.IsOk());
    EXPECT_EQ(single.Unwrap().Model().identity.selectedLayer, 1U);
    ASSERT_TRUE(assign(single.Unwrap(), 0).IsOk());
    EXPECT_EQ(SceneWorld().GetEntityLayer(id_), scene::kDefaultSceneLayerId);
    EXPECT_EQ(SceneWorld().GetEntityLayer(bId), layer);
}

TEST_F(InspectorInteractionFixture, ReflectionStatusReplacesOnlyTheBakeOwnedAssetRow) {
    ASSERT_TRUE(world_->RemoveComponent<camera::CameraComponent>(entity_).IsOk());
    ASSERT_TRUE(coordinator_.CreateReflectionProbe().IsOk());
    entity_ = *editContext_.selection.primary;
    id_ = *sceneWorld_->GetSceneId(entity_);
    auto* probe = world_->TryGetComponent<scene::ReflectionProbe>(entity_);
    ASSERT_NE(probe, nullptr);
    probe->reflection.assetId = {0x581, 7};
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(projection_->Model().identity.icon, ui_theme::EditorIconRole::EditorReflectionProbe);
    const auto& sections = projection_->Model().sections;
    const auto found =
        std::ranges::find(sections, "Reflection Probe", &inspector::SectionModel::title);
    ASSERT_NE(found, sections.end());
    ASSERT_EQ(found->rows.size(), 4U);
    const auto* reflection = std::get_if<inspector::TextRowModel>(&found->rows.front());
    ASSERT_NE(reflection, nullptr);
    EXPECT_EQ(reflection->label, "Reflection");
    EXPECT_EQ(reflection->value, "Baked");
    EXPECT_EQ(reflection->access, inspector::PropertyAccess::ReadOnly);
    auto bytes = serializer_->Save(*sceneWorld_);
    ASSERT_TRUE(bytes.IsOk());
    auto references = InspectSceneAssetReferences(bytes.Unwrap());
    ASSERT_TRUE(references.IsOk()) << references.GetError().Message();
    EXPECT_NE(std::ranges::find(references.Unwrap(), probe->reflection.assetId),
              references.Unwrap().end());
}

TEST_F(InspectorInteractionFixture, CreatedDirectionalLightCanEnableAndPersistShadows) {
    // The fixture's runtime camera is intentionally excluded from authored scene persistence.
    ASSERT_TRUE(world_->RemoveComponent<camera::CameraComponent>(entity_).IsOk());
    ASSERT_TRUE(coordinator_.CreateDirectionalLight().IsOk());
    ASSERT_TRUE(editContext_.selection.primary.has_value());
    entity_ = *editContext_.selection.primary;
    id_ = *sceneWorld_->GetSceneId(entity_);
    ASSERT_TRUE(Reproject().IsOk());
    const auto key = FindInspectorKey(projection_->Model(), "Casts Shadow");
    ASSERT_TRUE(key.IsValid());
    const std::array<inspector::Intent, 3> intents{
        inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Begin},
        inspector::EditPropertyIntent{
            .key = key, .phase = inspector::PropertyEditPhase::Update, .value = true},
        inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Commit},
    };
    ASSERT_TRUE(Dispatch(intents, Owner(key)).IsOk());
    EXPECT_TRUE(world_->GetComponent<scene::DirectionalLight>(entity_).Unwrap().get().castsShadow);
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_TRUE(FindInspectorKey(projection_->Model(), "Shadow Depth Bias").IsValid());
    EXPECT_TRUE(FindInspectorKey(projection_->Model(), "Shadow Normal Offset").IsValid());
    auto saved = serializer_->Save(*sceneWorld_);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    ecs::World loadedWorld;
    scene::World loadedScene{loadedWorld};
    auto loaded = serializer_->Load(loadedScene, saved.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto loadedEntity = loadedScene.FindBySceneId(id_);
    ASSERT_TRUE(loadedEntity.has_value());
    const auto* light = loadedWorld.TryGetComponent<scene::DirectionalLight>(*loadedEntity);
    ASSERT_NE(light, nullptr);
    EXPECT_TRUE(light->castsShadow);
    EXPECT_EQ(loadedScene.GetName(*loadedEntity), "Directional Light");
}

TEST_F(InspectorInteractionFixture,
       DirectionalLightShadowControlsFollowEnablementAndPreserveBiasPrecision) {
    auto light = world_->AddComponent<scene::DirectionalLight>(entity_);
    ASSERT_TRUE(light.IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_TRUE(FindInspectorKey(projection_->Model(), "Casts Shadow").IsValid());
    EXPECT_FALSE(FindInspectorKey(projection_->Model(), "Shadow Depth Bias").IsValid());
    EXPECT_FALSE(FindInspectorKey(projection_->Model(), "Shadow Normal Offset").IsValid());
    light.Unwrap().get().castsShadow = true;
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_TRUE(FindInspectorKey(projection_->Model(), "Shadow Normal Offset").IsValid());
    const inspector::FloatRowModel* bias = nullptr;
    for (const auto& section : projection_->Model().sections) {
        for (const auto& row : section.rows) {
            const auto* scalar = std::get_if<inspector::FloatRowModel>(&row);
            if (scalar && scalar->label == "Shadow Depth Bias")
                bias = scalar;
        }
    }
    ASSERT_NE(bias, nullptr);
    EXPECT_EQ(bias->precision, 2);
    EXPECT_FLOAT_EQ(bias->step, 0.05F);
    EXPECT_FLOAT_EQ(bias->value, 1.0F);
    EXPECT_EQ(bias->hint, "0–4 texels");
}

TEST_F(InspectorInteractionFixture, DirectionalLightShadowTogglePrecedesItsDependentRows) {
    ASSERT_TRUE(world_->AddComponent<scene::DirectionalLight>(entity_).IsOk());
    auto& directional = world_->GetComponent<scene::DirectionalLight>(entity_).Unwrap().get();
    ASSERT_TRUE(Reproject().IsOk());
    const auto toggle = FindInspectorKey(projection_->Model(), "Casts Shadow");
    EXPECT_FALSE(FindInspectorKey(projection_->Model(), "Angular Diameter").IsValid());
    EXPECT_FALSE(FindInspectorKey(projection_->Model(), "Contact Length").IsValid());
    directional.castsShadow = true;
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(FindInspectorKey(projection_->Model(), "Casts Shadow"), toggle);
    const auto& sections = projection_->Model().sections;
    const auto light =
        std::ranges::find(sections, "Directional Light", &inspector::SectionModel::title);
    ASSERT_NE(light, sections.end());
    std::vector<std::string_view> labels;
    for (const auto& row : light->rows)
        labels.push_back(std::visit([](const auto& typed) { return typed.label; }, row));
    const std::vector<std::string_view> expected{"Color",
                                                 "Intensity",
                                                 "Ambient Strength",
                                                 "Casts Shadow",
                                                 "Shadow Depth Bias",
                                                 "Shadow Normal Offset",
                                                 "Shadow Distance",
                                                 "Angular Diameter",
                                                 "Contact Length",
                                                 "Volumetric Scattering",
                                                 "Light Shafts"};
    EXPECT_EQ(labels, expected);
    const auto* angle = std::get_if<inspector::FloatRowModel>(&light->rows[7]);
    ASSERT_NE(angle, nullptr);
    EXPECT_EQ(angle->unit, editor_widgets::NumberUnit::Radians);
    EXPECT_EQ(angle->precision, 2);
    EXPECT_EQ(angle->minimum, 0.0F);
    EXPECT_EQ(angle->maximum, scene::kDirectionalLightAngularDiameterMax);
    EXPECT_TRUE(angle->rejectOutOfRangeText);
    EXPECT_TRUE(angle->hint.empty());
    const auto* contact = std::get_if<inspector::FloatRowModel>(&light->rows[8]);
    ASSERT_NE(contact, nullptr);
    EXPECT_EQ(contact->unit, editor_widgets::NumberUnit::Metres);
    EXPECT_FLOAT_EQ(contact->step, 0.01F);
    ASSERT_TRUE(contact->maximum.has_value());
    EXPECT_FLOAT_EQ(*contact->maximum, 0.5F);
    const auto quick = projection_->QuickProperties();
    ASSERT_EQ(quick.size(), 2U);
    EXPECT_EQ(quick[0].name, "color");
    EXPECT_EQ(quick[1].name, "intensity");
}

TEST_F(InspectorInteractionFixture, LightShaftsAreUndoableWithoutEnablingShadows) {
    auto& light = world_->AddComponent<scene::DirectionalLight>(entity_).Unwrap().get();
    ASSERT_TRUE(Reproject().IsOk());
    const auto key = FindInspectorKey(projection_->Model(), "Light Shafts");
    ASSERT_TRUE(key.IsValid());
    const inspector::FloatRowModel* shafts = nullptr;
    for (const auto& section : projection_->Model().sections)
        for (const auto& row : section.rows)
            if (const auto* field = std::get_if<inspector::FloatRowModel>(&row);
                field && field->key == key)
                shafts = field;
    ASSERT_NE(shafts, nullptr);
    EXPECT_FLOAT_EQ(shafts->step, 0.01F);
    EXPECT_EQ(shafts->minimum, 0.F);
    EXPECT_EQ(shafts->maximum, 1.F);
    using Phase = inspector::PropertyEditPhase;
    const std::array<inspector::Intent, 3> intents{
        inspector::EditPropertyIntent{key, Phase::Begin},
        inspector::EditPropertyIntent{key, Phase::Update, 0.44F},
        inspector::EditPropertyIntent{key, Phase::Commit}};
    ASSERT_TRUE(Dispatch(intents, Owner(key)).IsOk());
    EXPECT_FALSE(light.castsShadow);
    EXPECT_FLOAT_EQ(light.lightShaftIntensity, 0.44F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(light.lightShaftIntensity, 0.F);
    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(light.lightShaftIntensity, 0.44F);
}

TEST_F(InspectorInteractionFixture, LocalShadowControlsAreUndoableAndRejectInvalidBias) {
    const auto exercise = [&]<typename Light>() {
        ASSERT_TRUE(world_->AddComponent<Light>(entity_).IsOk());
        ASSERT_TRUE(Reproject().IsOk());
        const auto key = [&](std::string_view label) {
            return FindInspectorKey(projection_->Model(), label);
        };
        using Phase = inspector::PropertyEditPhase;
        const auto change = [&](UiKey target, inspector::PropertyValue value) {
            const std::array<inspector::Intent, 3> intents{
                inspector::EditPropertyIntent{target, Phase::Begin},
                inspector::EditPropertyIntent{target, Phase::Update, value},
                inspector::EditPropertyIntent{target, Phase::Commit}};
            return Dispatch(intents, Owner(target));
        };
        EXPECT_FALSE(key("Shadow Depth Bias").IsValid());
        EXPECT_FALSE(key("Shadow Normal Offset").IsValid());
        const auto toggle = key("Casts Shadow");
        ASSERT_TRUE(toggle.IsValid());
        ASSERT_TRUE(change(toggle, true).IsOk());
        ASSERT_TRUE(Reproject().IsOk());
        const auto bias = key("Shadow Depth Bias");
        const auto normal = key("Shadow Normal Offset");
        ASSERT_TRUE(bias.IsValid());
        ASSERT_TRUE(normal.IsValid());
        for (const auto& section : projection_->Model().sections) {
            for (const auto& row : section.rows) {
                const auto* field = std::get_if<inspector::FloatRowModel>(&row);
                if (field && (field->key == bias || field->key == normal)) {
                    EXPECT_EQ(field->minimum, 0.0F);
                    EXPECT_EQ(field->maximum, 4.0F);
                    EXPECT_TRUE(field->rejectOutOfRangeText);
                }
            }
        }
        const auto startingCursor = editContext_.commandStack.GetUndoCursor();
        ASSERT_TRUE(change(bias, 3.75F).IsOk());
        EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), startingCursor + 1);
        auto* light = world_->TryGetComponent<Light>(entity_);
        EXPECT_FLOAT_EQ(light->shadowDepthBias, 3.75F);
        ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
        EXPECT_FLOAT_EQ(light->shadowDepthBias, 1.0F);
        ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
        EXPECT_FLOAT_EQ(light->shadowDepthBias, 3.75F);
        if constexpr (requires { light->sourceRadius; }) {
            const auto radius = key("Source Radius");
            ASSERT_TRUE(radius.IsValid());
            ASSERT_TRUE(change(radius, 0.55F).IsOk());
            EXPECT_FLOAT_EQ(light->sourceRadius, 0.55F);
            ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
            EXPECT_FLOAT_EQ(light->sourceRadius, 0.F);
        } else {
            EXPECT_FALSE(key("Source Radius").IsValid());
        }
        EXPECT_TRUE(change(normal, 4.01F).IsErr());
        EXPECT_TRUE(change(normal, std::numeric_limits<float>::infinity()).IsErr());
        EXPECT_FLOAT_EQ(light->shadowNormalOffset, 0.5F);
        EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), startingCursor + 1);
        ASSERT_TRUE(change(toggle, false).IsOk());
        ASSERT_TRUE(Reproject().IsOk());
        EXPECT_FALSE(key("Shadow Depth Bias").IsValid());
        EXPECT_FALSE(key("Shadow Normal Offset").IsValid());
        ASSERT_TRUE(world_->RemoveComponent<Light>(entity_).IsOk());
    };
    exercise.operator()<scene::PointLight>();
    exercise.operator()<scene::SpotLight>();
    exercise.operator()<scene::RectangleLight>();
}

TEST_F(InspectorInteractionFixture, DiscreteBoolWritesOneUndoableCommand) {
    const bool before =
        world_->GetComponent<camera::CameraComponent>(entity_).Unwrap().get().active;
    const std::array<inspector::Intent, 3> intents{
        inspector::EditPropertyIntent{.key = activeKey_,
                                      .phase = inspector::PropertyEditPhase::Begin},
        inspector::EditPropertyIntent{
            .key = activeKey_, .phase = inspector::PropertyEditPhase::Update, .value = !before},
        inspector::EditPropertyIntent{.key = activeKey_,
                                      .phase = inspector::PropertyEditPhase::Commit},
    };
    ASSERT_TRUE(Dispatch(intents, Owner(activeKey_)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
    EXPECT_EQ(world_->GetComponent<camera::CameraComponent>(entity_).Unwrap().get().active,
              !before);
    EXPECT_TRUE(editContext_.commandStack.CanUndo());
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(world_->GetComponent<camera::CameraComponent>(entity_).Unwrap().get().active, before);
}

TEST_F(InspectorInteractionFixture, DiscreteEnumWritesOneUndoableCommand) {
    const auto cameraBinding = world_->GetComponent<camera::CameraComponent>(entity_).Unwrap();
    const auto& camera = cameraBinding.get();
    const auto before = static_cast<std::uint64_t>(camera.projection);
    const std::uint64_t next = before == 0 ? 1 : 0;
    const std::array<inspector::Intent, 3> intents{
        inspector::EditPropertyIntent{.key = projectionKey_,
                                      .phase = inspector::PropertyEditPhase::Begin},
        inspector::EditPropertyIntent{
            .key = projectionKey_, .phase = inspector::PropertyEditPhase::Update, .value = next},
        inspector::EditPropertyIntent{.key = projectionKey_,
                                      .phase = inspector::PropertyEditPhase::Commit},
    };
    ASSERT_TRUE(Dispatch(intents, Owner(projectionKey_)).IsOk());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
    EXPECT_EQ(static_cast<std::uint64_t>(
                  world_->GetComponent<camera::CameraComponent>(entity_).Unwrap().get().projection),
              next);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(static_cast<std::uint64_t>(
                  world_->GetComponent<camera::CameraComponent>(entity_).Unwrap().get().projection),
              before);
}

TEST_F(InspectorInteractionFixture, ContinuousFloat3UpdatesMergeIntoOneUndo) {
    coordinator_.BeginFrame();
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    EXPECT_TRUE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(interaction_.Kind(), InteractionKind::InspectorProperty);
    EXPECT_TRUE(editContext_.commandStack.IsMergeGestureActive());

    math::float3 last = beforePosition_;
    for (int i = 1; i <= 5; ++i) {
        last = {static_cast<float>(i), beforePosition_.y, beforePosition_.z};
        const std::array update{inspector::Intent{inspector::EditPropertyIntent{
            .key = positionKey_,
            .phase = inspector::PropertyEditPhase::Update,
            .value = last,
        }}};
        ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());
        EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position, last);
    }
    const std::array commit{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Commit}}};
    ASSERT_TRUE(Dispatch(commit, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());

    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position, last);
}

TEST_F(InspectorInteractionFixture, UnchangedContinuousCommitDoesNotEnterHistory) {
    coordinator_.BeginFrame();
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array commit{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Commit}}};
    ASSERT_TRUE(Dispatch(commit, Owner(positionKey_)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
}

TEST_F(InspectorInteractionFixture, DragOutCancelsAndRestores) {
    coordinator_.BeginFrame();
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const math::float3 preview{4.0F, 5.0F, 6.0F};
    const std::array update{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Update, .value = preview}}};
    ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());
    const std::array cancel{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Cancel}}};
    ASSERT_TRUE(Dispatch(cancel, Owner(positionKey_, false)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
    EXPECT_FALSE(interaction_.AwaitingPointerRelease());
}

TEST_F(InspectorInteractionFixture, ReleaseOutObservationCancelsWithoutAwaitingPointerRelease) {
    coordinator_.BeginFrame();
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array update{inspector::Intent{
        inspector::EditPropertyIntent{.key = positionKey_,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{1.0F, 2.0F, 3.0F}}}};
    ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(Dispatch({}, Owner(positionKey_, false)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
    EXPECT_FALSE(interaction_.AwaitingPointerRelease());
}

TEST_F(InspectorInteractionFixture, WindowFocusLostRestoresBefore) {
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array update{inspector::Intent{
        inspector::EditPropertyIntent{.key = positionKey_,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{2.0F, 0.0F, 0.0F}}}};
    ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::WindowFocusLost).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
    EXPECT_FALSE(interaction_.AwaitingPointerRelease());
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_TRUE(PropertyEditing(projection_->Model(), "Position").has_value());
    EXPECT_FALSE(*PropertyEditing(projection_->Model(), "Position"));
    ASSERT_TRUE(Dispatch({}, Owner(positionKey_)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
}

TEST_F(InspectorInteractionFixture, FrameAbortRestoresBefore) {
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array update{inspector::Intent{
        inspector::EditPropertyIntent{.key = positionKey_,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{2.0F, 0.0F, 0.0F}}}};
    ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(coordinator_.AbortFrame(InteractionCancelReason::FrameAborted).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
}

TEST_F(InspectorInteractionFixture, SelectionChangeRestoresAAndDoesNotWriteB) {
    auto createdB = sceneWorld_->CreateEntity();
    ASSERT_TRUE(createdB.IsOk()) << createdB.GetError().Message();
    const auto entityB = createdB.Unwrap();
    const auto idB = *sceneWorld_->GetSceneId(entityB);
    const auto beforeB = world_->GetComponent<scene::Transform>(entityB).Unwrap().get().position;

    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array update{inspector::Intent{
        inspector::EditPropertyIntent{.key = positionKey_,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{9.0F, 8.0F, 7.0F}}}};
    ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(coordinator_
                    .RequestSelection(
                        SelectionRequest{.source = SelectionSource::Hierarchy, .targets = {idB}})
                    .IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entityB).Unwrap().get().position, beforeB);
    EXPECT_FALSE(interaction_.AwaitingPointerRelease());
}

TEST_F(InspectorInteractionFixture, OwnerDisappearEndFrameCancels) {
    coordinator_.BeginFrame();
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array update{inspector::Intent{
        inspector::EditPropertyIntent{.key = positionKey_,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{3.0F, 0.0F, 0.0F}}}};
    ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    EXPECT_TRUE(coordinator_.HasActiveInteraction());

    coordinator_.BeginFrame();
    ASSERT_TRUE(Dispatch({}, {.paneDrawn = true}).IsOk());
    ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
}

TEST_F(InspectorInteractionFixture, HeartbeatWithoutIntentsKeepsGesture) {
    coordinator_.BeginFrame();
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    coordinator_.BeginFrame();
    ASSERT_TRUE(Dispatch({}, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    EXPECT_TRUE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(interaction_.Kind(), InteractionKind::InspectorProperty);
}

TEST_F(InspectorInteractionFixture, SuccessfulCancelRestoresRedoAndSavePoint) {
    math::float3 saved = beforePosition_;
    saved.x = 1.0F;
    math::float3 redoValue = beforePosition_;
    redoValue.x = 2.0F;
    const auto discreteEdit = [this](const math::float3& value) {
        const std::array intents{
            inspector::Intent{inspector::EditPropertyIntent{
                .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}},
            inspector::Intent{
                inspector::EditPropertyIntent{.key = positionKey_,
                                              .phase = inspector::PropertyEditPhase::Update,
                                              .value = value}},
            inspector::Intent{inspector::EditPropertyIntent{
                .key = positionKey_, .phase = inspector::PropertyEditPhase::Commit}},
        };
        return Dispatch(intents, Owner(positionKey_));
    };
    ASSERT_TRUE(discreteEdit(saved).IsOk());
    editContext_.commandStack.MarkSavePoint();
    ASSERT_TRUE(discreteEdit(redoValue).IsOk());
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_TRUE(editContext_.commandStack.CanRedo());
    EXPECT_FALSE(editContext_.commandStack.IsDirty());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position, saved);

    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array update{inspector::Intent{
        inspector::EditPropertyIntent{.key = positionKey_,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{8.0F, 0.0F, 0.0F}}}};
    ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());
    const std::array cancel{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Cancel}}};
    ASSERT_TRUE(Dispatch(cancel, Owner(positionKey_)).IsOk());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
    EXPECT_TRUE(editContext_.commandStack.CanRedo());
    EXPECT_FALSE(editContext_.commandStack.IsDirty());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position, saved);
}

TEST_F(InspectorInteractionFixture, RevertFailureReleasesMergeAndKeepsDirty) {
    int value = 0;
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(
        interaction_.UpdateInspector(std::make_unique<FailRevertCommand>(value, 11)).IsOk());
    const auto cancelled = coordinator_.CancelActive(InteractionCancelReason::Escape);
    ASSERT_TRUE(cancelled.IsErr());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
    EXPECT_TRUE(editContext_.commandStack.IsDirty());
    EXPECT_EQ(value, 11);
    EXPECT_FALSE(interaction_.AwaitingPointerRelease());
}

TEST_F(InspectorInteractionFixture, GizmoBeginCancelsInspectorAndDropsStaleIntents) {
    ASSERT_TRUE(tools_.Activate("translate").IsOk());
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array update{inspector::Intent{
        inspector::EditPropertyIntent{.key = positionKey_,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{4.0F, 0.0F, 0.0F}}}};
    ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());

    const auto before = world_->GetComponent<scene::Transform>(entity_).Unwrap().get();
    scene::Transform candidate = before;
    candidate.position.x = before.position.x;
    ASSERT_TRUE(
        coordinator_.ObserveGizmo(MakeObservation(id_, before, candidate, true, false)).IsOk());
    EXPECT_EQ(interaction_.Kind(), InteractionKind::GizmoTransform);
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);

    const std::array stale{inspector::Intent{
        inspector::EditPropertyIntent{.key = positionKey_,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{12.0F, 0.0F, 0.0F}}}};
    ASSERT_TRUE(Dispatch(stale, Owner(positionKey_)).IsOk());
    EXPECT_EQ(interaction_.Kind(), InteractionKind::GizmoTransform);
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
}

TEST_F(InspectorInteractionFixture, InspectorBeginIsDroppedWhileGizmoIsActive) {
    ASSERT_TRUE(tools_.Activate("translate").IsOk());
    const auto before = world_->GetComponent<scene::Transform>(entity_).Unwrap().get();
    scene::Transform candidate = before;
    candidate.position.x = 6.0F;
    ASSERT_TRUE(
        coordinator_.ObserveGizmo(MakeObservation(id_, before, candidate, true, true)).IsOk());
    EXPECT_EQ(interaction_.Kind(), InteractionKind::GizmoTransform);

    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    EXPECT_EQ(interaction_.Kind(), InteractionKind::GizmoTransform);
    EXPECT_FLOAT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position.x,
                    6.0F);
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
}

TEST_F(InspectorInteractionFixture, ExternalCancelClearsEditingProjection) {
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_TRUE(PropertyEditing(projection_->Model(), "Position").has_value());
    EXPECT_TRUE(*PropertyEditing(projection_->Model(), "Position"));

    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::WindowFocusLost).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_TRUE(PropertyEditing(projection_->Model(), "Position").has_value());
    EXPECT_FALSE(*PropertyEditing(projection_->Model(), "Position"));
    EXPECT_EQ(coordinator_.ActiveInspectorKey(), nullptr);
}

TEST_F(InspectorInteractionFixture, EqualValueUpdateDoesNotEnterHistory) {
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array update{inspector::Intent{
        inspector::EditPropertyIntent{.key = positionKey_,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = beforePosition_}}};
    ASSERT_TRUE(Dispatch(update, Owner(positionKey_)).IsOk());
    const std::array commit{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Commit}}};
    ASSERT_TRUE(Dispatch(commit, Owner(positionKey_)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
}

TEST_F(InspectorInteractionFixture, UpdateCommandErrorReleasesMerge) {
    const std::array begin{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, Owner(positionKey_)).IsOk());
    const std::array update{inspector::Intent{inspector::EditPropertyIntent{
        .key = positionKey_, .phase = inspector::PropertyEditPhase::Update, .value = true}}};
    const auto updated = Dispatch(update, Owner(positionKey_));
    ASSERT_TRUE(updated.IsErr());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
}

TEST_F(InspectorInteractionFixture, ColorPopupOwnsPreviewOutsideTheRowAndAppliesOneUndo) {
    ASSERT_TRUE(world_->AddComponent<scene::DirectionalLight>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    const auto key = FindInspectorKey(projection_->Model(), "Color");
    ASSERT_TRUE(key.IsValid());
    const inspector::OwnerObservation owner{
        .paneDrawn = true, .observedKey = key, .ownsEditFocus = true};
    const std::array begin{
        inspector::Intent{inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, owner).IsOk());
    for (const math::float3 color : {math::float3{2, 0.5F, 0}, math::float3{4, 2, 1}}) {
        const std::array update{inspector::Intent{
            inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Update, color}}};
        ASSERT_TRUE(Dispatch(update, owner).IsOk());
        EXPECT_EQ(world_->TryGetComponent<scene::DirectionalLight>(entity_)->color, color);
        EXPECT_TRUE(coordinator_.HasActiveInteraction());
    }
    const std::array commit{inspector::Intent{
        inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Commit}}};
    ASSERT_TRUE(Dispatch(commit, owner).IsOk());
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(world_->TryGetComponent<scene::DirectionalLight>(entity_)->color,
              (math::float3{1, 1, 1}));
}

TEST_F(InspectorInteractionFixture, CancellingColorPreviewRestoresOriginalWithoutUndo) {
    ASSERT_TRUE(world_->AddComponent<scene::DirectionalLight>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    const auto key = FindInspectorKey(projection_->Model(), "Color");
    const inspector::OwnerObservation owner{
        .paneDrawn = true, .observedKey = key, .ownsEditFocus = true};
    const std::array begin{
        inspector::Intent{inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(Dispatch(begin, owner).IsOk());
    const std::array update{inspector::Intent{inspector::EditPropertyIntent{
        key, inspector::PropertyEditPhase::Update, math::float3{6, 2, 1}}}};
    ASSERT_TRUE(Dispatch(update, owner).IsOk());
    const std::array cancel{inspector::Intent{
        inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Cancel}}};
    ASSERT_TRUE(Dispatch(cancel, owner).IsOk());
    EXPECT_EQ(world_->TryGetComponent<scene::DirectionalLight>(entity_)->color,
              (math::float3{1, 1, 1}));
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
}

TEST_F(InspectorInteractionFixture, LocalLightColorCancelRestoresHdrPreviewWithoutUndo) {
    ASSERT_TRUE(world_->AddComponent<scene::SpotLight>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    const auto key = FindInspectorKey(projection_->Model(), "Color");
    ASSERT_TRUE(key.IsValid());
    const auto* light = world_->TryGetComponent<scene::SpotLight>(entity_);
    ASSERT_NE(light, nullptr);
    const inspector::OwnerObservation owner{
        .paneDrawn = true, .observedKey = key, .ownsEditFocus = true};
    const math::float3 preview{2, 0.5F, 4};
    const std::array edits{
        inspector::Intent{inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Begin}},
        inspector::Intent{
            inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Update, preview}}};
    ASSERT_TRUE(Dispatch(edits, owner).IsOk());
    EXPECT_EQ(light->color, preview);
    const std::array cancel{inspector::Intent{
        inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Cancel}}};
    ASSERT_TRUE(Dispatch(cancel, owner).IsOk());
    EXPECT_EQ(light->color, (math::float3{1, 1, 1}));
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(InspectorInteractionFixture, RotationWritesQuaternionAndUndoesThroughThePropertyOwner) {
    const auto key = FindInspectorKey(projection_->Model(), "Rotation");
    ASSERT_TRUE(key.IsValid());
    const auto before = world_->TryGetComponent<scene::Transform>(entity_)->rotation;
    const auto rotation = math::Quat::FromEuler(0.4F, -0.6F, 0.2F);
    const std::array edits{
        inspector::Intent{inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Begin}},
        inspector::Intent{
            inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Update, rotation}},
        inspector::Intent{
            inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Commit}}};
    ASSERT_TRUE(Dispatch(edits, Owner(key)).IsOk());
    const auto actual = world_->TryGetComponent<scene::Transform>(entity_)->rotation;
    EXPECT_NEAR(math::Dot(actual, rotation), 1, 1e-5F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_NEAR(math::Dot(world_->TryGetComponent<scene::Transform>(entity_)->rotation, before), 1,
                1e-5F);
}

TEST_F(InspectorInteractionFixture, DegreeInputCommitsBeforeOpeningColorAndOwnerLossClosesPopup) {
    ASSERT_TRUE(world_->AddComponent<scene::DirectionalLight>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    const auto rotationKey = FindInspectorKey(projection_->Model(), "Rotation");
    const auto colorKey = FindInspectorKey(projection_->Model(), "Color");
    dgui::test::ImGuiContextGuard guard(800, 600);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    bool showRows = true;
    const auto draw = [&]() {
        coordinator_.BeginFrame();
        const auto* editing = interaction_.InspectorKey();
        const std::array rows{
            inspector::RowModel{inspector::ColorRowModel{
                .key = colorKey,
                .label = "Color",
                .value = world_->TryGetComponent<scene::DirectionalLight>(entity_)->color,
                .editing = editing && *editing == colorKey}},
            inspector::RowModel{inspector::RotationRowModel{
                .key = rotationKey,
                .label = "Rotation",
                .value = world_->TryGetComponent<scene::Transform>(entity_)->rotation,
                .editing = editing && *editing == rotationKey}}};
        const std::array sections{inspector::SectionModel{.key = UiKey{20},
                                                          .title = "LIGHT",
                                                          .expanded = showRows,
                                                          .bodySurfaceHeight = 46,
                                                          .rows = rows}};
        const inspector::Model model{
            .identity = {.name = "Light", .typeLabel = "Directional Light", .status = "Editable"},
            .sections = sections};
        auto drawn = DrawInspectorModel(runtime, support, model, {});
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        const auto dispatched = Dispatch(drawn.Unwrap().intents, drawn.Unwrap().owner);
        ASSERT_TRUE(dispatched.IsOk()) << dispatched.GetError().Message();
        ASSERT_TRUE(coordinator_.EndFrame().IsOk());
        ASSERT_TRUE(Reproject().IsOk());
    };
    draw();
    dgui::test::QueueMousePosition(145, 153);
    draw();
    dgui::test::QueueKey(ImGuiMod_Ctrl, true);
    draw();
    dgui::test::QueuePrimaryMouseButton(true);
    draw();
    dgui::test::QueuePrimaryMouseButton(false);
    draw();
    dgui::test::QueueKey(ImGuiMod_Ctrl, false);
    draw();
    ASSERT_EQ(interaction_.InspectorKey() ? *interaction_.InspectorKey() : UiKey{}, rotationKey);
    dgui::test::QueueKey(ImGuiMod_Ctrl, true);
    dgui::test::QueueKey(ImGuiKey_A, true);
    draw();
    dgui::test::QueueKey(ImGuiKey_A, false);
    dgui::test::QueueKey(ImGuiMod_Ctrl, false);
    draw();
    dgui::test::QueueText("90");
    draw();
    const auto expected = math::Quat::FromEuler(math::kPi * 0.5F, 0, 0);
    EXPECT_NEAR(
        std::abs(math::Dot(world_->TryGetComponent<scene::Transform>(entity_)->rotation, expected)),
        1, 1e-5F);

    dgui::test::QueueMousePosition(180, 130);
    draw();
    dgui::test::QueuePrimaryMouseButton(true);
    draw();
    dgui::test::QueuePrimaryMouseButton(false);
    draw();
    ASSERT_EQ(interaction_.InspectorKey() ? *interaction_.InspectorKey() : UiKey{}, colorKey);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(dgui::test::HasOpenPopup());
    const std::array update{inspector::Intent{inspector::EditPropertyIntent{
        colorKey, inspector::PropertyEditPhase::Update, math::float3{4, 2, 1}}}};
    ASSERT_TRUE(
        Dispatch(update, {.paneDrawn = true, .observedKey = colorKey, .ownsEditFocus = true})
            .IsOk());
    showRows = false;
    draw();
    EXPECT_FALSE(dgui::test::HasOpenPopup());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(world_->TryGetComponent<scene::DirectionalLight>(entity_)->color,
              (math::float3{1, 1, 1}));
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
}

TEST_F(InspectorInteractionFixture, QuickLightFieldsKeepTheirInspectorUnitsAndBounds) {
    const auto check = [&]<typename Light>(const Light& light,
                                           std::initializer_list<std::string_view> expected) {
        ASSERT_TRUE(world_->AddComponent<Light>(entity_, light).IsOk());
        ASSERT_TRUE(Reproject().IsOk());
        const auto quick = projection_->QuickProperties();
        std::vector<std::string_view> fields;
        for (const auto& property : quick)
            fields.push_back(property.name);
        EXPECT_EQ(fields, std::vector<std::string_view>(expected));
        if constexpr (std::is_same_v<Light, scene::SpotLight>) {
            const auto angle =
                std::ranges::find(quick, "outerHalfAngle", &inspector::QuickProperty::name);
            ASSERT_NE(angle, quick.end());
            const auto& field = std::get<inspector::FloatRowModel>(angle->row);
            EXPECT_EQ(field.unit, editor_widgets::NumberUnit::Radians);
            ASSERT_TRUE(field.minimum);
            EXPECT_FLOAT_EQ(*field.minimum, light.innerHalfAngle);
        } else if constexpr (std::is_same_v<Light, scene::RectangleLight>) {
            const auto luminance =
                std::ranges::find(quick, "luminance", &inspector::QuickProperty::name);
            ASSERT_NE(luminance, quick.end());
            EXPECT_EQ(std::get<inspector::FloatRowModel>(luminance->row).unit,
                      editor_widgets::NumberUnit::CandelaPerSquareMetre);
        }
        ASSERT_TRUE(world_->RemoveComponent<Light>(entity_).IsOk());
    };
    check(scene::DirectionalLight{}, {"color", "intensity"});
    check(scene::PointLight{}, {"enabled", "color", "intensity", "range"});
    check(scene::SpotLight{.innerHalfAngle = 0.45F},
          {"enabled", "color", "intensity", "outerHalfAngle"});
    check(scene::RectangleLight{}, {"enabled", "color", "luminance", "width", "height"});
}

TEST_F(InspectorInteractionFixture, MobilitySelectionIsAnUndoableSceneEdit) {
    ASSERT_TRUE(world_->AddComponent<scene::MeshRenderer>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    const auto& model = projection_->Model();
    const auto transform =
        std::ranges::find(model.sections, "Transform", &inspector::SectionModel::title);
    ASSERT_NE(transform, model.sections.end());
    const auto* mobility = std::get_if<inspector::EnumRowModel>(&transform->rows.back());
    ASSERT_NE(mobility, nullptr);
    EXPECT_EQ(mobility->label, "Mobility");
    EXPECT_EQ(mobility->presentation, inspector::EnumPresentation::Segments);
    ASSERT_EQ(mobility->options.size(), 2U);
    EXPECT_EQ(mobility->options.front().label, "Static");
    EXPECT_EQ(mobility->options.back().label, "Movable");
    const auto meshSection =
        std::ranges::find(model.sections, "Mesh Renderer", &inspector::SectionModel::title);
    ASSERT_NE(meshSection, model.sections.end());
    EXPECT_FALSE(std::ranges::any_of(meshSection->rows, [](const auto& row) {
        return std::holds_alternative<inspector::EnumRowModel>(row);
    }));
    const auto key = mobility->key;
    const std::array<inspector::Intent, 3> intents{
        inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Begin},
        inspector::EditPropertyIntent{.key = key,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = core::MakeEnumRawValue(scene::MeshMobility::Static)},
        inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Commit},
    };
    const auto edited = Dispatch(intents, Owner(key));
    ASSERT_TRUE(edited.IsOk()) << FormatError(edited.GetError());
    EXPECT_TRUE(editContext_.commandStack.IsDirty());
    const auto& mesh = world_->GetComponent<scene::MeshRenderer>(entity_).Unwrap().get();
    EXPECT_EQ(mesh.mobility, scene::MeshMobility::Static);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(mesh.mobility, scene::MeshMobility::Movable);
}

TEST_F(InspectorInteractionFixture, OceanPresetRestoresSeaStateWithOneUndo) {
    auto added = world_->AddComponent<scene::OceanComponent>(entity_);
    ASSERT_TRUE(added.IsOk());
    auto& ocean = added.Unwrap().get();
    ocean.waveScale = 1.25F;
    ocean.seaState = 3.1F;
    ocean.swellWavelength = 450.0F;
    ocean.foamEnabled = false;
    ocean.roughness = 0.2F;
    ASSERT_TRUE(Reproject().IsOk());
    for (auto name : {"Ocean", "Swell & Spectrum", "Optics", "Foam", "Simulation & LOD"}) {
        const auto sections = projection_->Model().sections;
        const auto section = std::ranges::find(sections, name, &inspector::SectionModel::title);
        ASSERT_NE(section, sections.end());
        EXPECT_EQ(section->expanded, std::string_view(name) == "Ocean");
    }
    const auto key = FindInspectorKey(projection_->Model(), "Preset");
    ASSERT_TRUE(key.IsValid());
    const std::uint64_t storm = static_cast<std::uint64_t>(scene::OceanPreset::Storm);
    const std::array<inspector::Intent, 3> change{
        inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Begin},
        inspector::EditPropertyIntent{
            .key = key, .phase = inspector::PropertyEditPhase::Update, .value = storm},
        inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Commit},
    };
    ASSERT_TRUE(Dispatch(change, Owner(key)).IsOk());
    EXPECT_EQ(ocean.preset, scene::OceanPreset::Storm);
    EXPECT_FLOAT_EQ(ocean.seaState, 7.0F);
    EXPECT_FLOAT_EQ(ocean.waveScale, 1.25F);
    EXPECT_FLOAT_EQ(ocean.swellWavelength, 450.0F);
    EXPECT_FALSE(ocean.foamEnabled);
    EXPECT_FLOAT_EQ(ocean.roughness, 0.2F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    EXPECT_EQ(ocean.preset, scene::OceanPreset::Breeze);
    EXPECT_FLOAT_EQ(ocean.seaState, 3.1F);
    EXPECT_FLOAT_EQ(ocean.waveScale, 1.25F);
    EXPECT_FLOAT_EQ(ocean.swellWavelength, 450.0F);
    EXPECT_FALSE(ocean.foamEnabled);
    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    EXPECT_EQ(ocean.preset, scene::OceanPreset::Storm);
    EXPECT_FALSE(ocean.foamEnabled);
}

TEST_F(InspectorInteractionFixture, SkyModeReplacesOnlyEnvironmentSourceRows) {
    auto added = world_->AddComponent<scene::EnvironmentComponent>(entity_);
    ASSERT_TRUE(added.IsOk());
    auto& sky = added.Unwrap().get();
    const auto find = [&](std::string_view name) -> const inspector::SectionModel& {
        const auto& sections = projection_->Model().sections;
        return *std::ranges::find(sections, name, &inspector::SectionModel::title);
    };
    const auto labels = [](const inspector::SectionModel& section) {
        std::vector<std::string> result;
        for (const auto& row : section.rows)
            std::visit(
                [&](const auto& r) {
                    if constexpr (requires { r.label; }) {
                        if (!r.label.empty())
                            result.emplace_back(r.label);
                    }
                },
                row);
        return result;
    };
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_EQ(labels(find("Environment")),
              (std::vector<std::string>{"Active", "Sky Mode", "Environment"}));
    const auto& slot = std::get<inspector::AssetChoiceRowModel>(find("Environment").rows[2]);
    ASSERT_EQ(slot.choices.size(), 1U);
    EXPECT_EQ(slot.choices.front().label, "None");
    EXPECT_TRUE(std::get<inspector::TextRowModel>(find("Environment").rows.back()).warning);
    const auto& skyMode = std::get<inspector::EnumRowModel>(find("Environment").rows[1]);
    EXPECT_EQ(skyMode.presentation, inspector::EnumPresentation::Segments);
    EXPECT_EQ(skyMode.options.front().label, "HDRI");
    const auto mode = skyMode.key;
    const auto exposure = std::get<inspector::EnumRowModel>(find("Exposure").rows[0]).key;
    sky.skyMode = scene::SkyMode::Physical;
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(labels(find("Environment")),
              (std::vector<std::string>{"Active", "Sky Mode", "Intensity", "Haze", "Ozone",
                                        "Ground Albedo", "Sun Disk", "Aerial Perspective", "Sun"}));
    EXPECT_EQ(std::get<inspector::EnumRowModel>(find("Environment").rows[1]).key, mode);
    EXPECT_EQ(std::get<inspector::EnumRowModel>(find("Exposure").rows[0]).key, exposure);
    sky.skyHaze = 5.0F;
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(find("Environment").rows.size(), 10U);
}

TEST_F(InspectorInteractionFixture, ProjectedResetRestoresTransformDefaultAndUndoRestoresValue) {
    auto& transform = world_->GetComponent<scene::Transform>(entity_).Unwrap().get();
    transform.position = {12.0F, 4.0F, -2.0F};
    const auto before = transform.position;
    ASSERT_TRUE(Reproject().IsOk());
    const auto& sections = projection_->Model().sections;
    const auto section = std::ranges::find(sections, "Transform", &inspector::SectionModel::title);
    ASSERT_NE(section, sections.end());
    const auto& position = std::get<inspector::Float3RowModel>(section->rows.front());
    ASSERT_TRUE(position.defaultValue);
    EXPECT_EQ(std::get<math::float3>(*position.defaultValue), scene::Transform{}.position);
    const auto key = position.key;
    const std::array intents{
        inspector::Intent{inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Begin}},
        inspector::Intent{inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Update,
                                                        *position.defaultValue}},
        inspector::Intent{inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Commit}},
    };
    ASSERT_TRUE(Dispatch(intents, Owner(key)).IsOk());
    EXPECT_EQ(transform.position, scene::Transform{}.position);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(transform.position, before);
}

TEST_F(InspectorInteractionFixture, InspectorLocateRoutesToTheRealAssetBrowserSelection) {
    const core::AssetId asset{1, 2};
    auto& env = world_->AddComponent<scene::EnvironmentComponent>(entity_).Unwrap().get();
    env.skyMode = scene::SkyMode::Hdri;
    env.environment.assetId = asset;
    ASSERT_TRUE(Reproject().IsOk());
    const auto section = std::ranges::find(projection_->Model().sections, "Environment",
                                           &inspector::SectionModel::title);
    ASSERT_NE(section, projection_->Model().sections.end());
    const auto* property = std::get_if<inspector::AssetChoiceRowModel>(&section->rows[2]);
    ASSERT_NE(property, nullptr);
    const asset_database::Catalog catalog{
        .projectRoot = "Project",
        .contentRoot = "Project/Content",
        .folders = {"", "Environments"},
        .assets = {{.sourcePath = "Content/Environments/Courtyard.ductenv",
                    .assetId = asset,
                    .identity = asset_database::AssetIdentityState::Valid}},
    };
    auto browser = AssetBrowserCatalog::FromCatalog(catalog);
    ASSERT_TRUE(browser.IsOk()) << browser.GetError().Message();
    ASSERT_EQ(browser.Unwrap().Assets().size(), 1U);
    const auto& record = browser.Unwrap().Assets().front();
    AssetBrowserProductState state;
    state.filter = asset_browser::Filter::Texture;
    state.search = "unrelated";
    state.collapsedFolderIds.insert(record.parentFolderId);
    AssetBrowserSession session;
    InspectorIntentDispatcher dispatcher;
    const std::array intents{inspector::Intent{inspector::LocateAssetIntent{property->key, asset}}};
    ASSERT_TRUE(RouteInspectorIntents({.dispatcher = &dispatcher,
                                       .state = &uiState_,
                                       .projection = projection_.get(),
                                       .intents = intents,
                                       .locateAsset =
                                           [&](core::AssetId id) {
                                               return session.Locate(state, browser.Unwrap(), id);
                                           }})
                    .IsOk());
    EXPECT_EQ(state.currentFolderId, record.parentFolderId);
    EXPECT_EQ(state.selectedAssetId, record.stableId);
    EXPECT_EQ(state.filter, asset_browser::Filter::All);
    EXPECT_TRUE(state.search.empty());
    EXPECT_FALSE(state.collapsedFolderIds.contains(record.parentFolderId));
    EXPECT_TRUE(state.surface.revealSelection);
}

TEST_F(InspectorInteractionFixture, HdrAssetSlotsPreserveSceneUndoAndRedo) {
    auto added = world_->AddComponent<scene::EnvironmentComponent>(entity_);
    ASSERT_TRUE(added.IsOk());
    auto& env = added.Unwrap().get();
    const core::AssetId hdr{1, 2};
    auto assigned = coordinator_.AssignEnvironmentAsset(id_, hdr, *reflection_);
    ASSERT_TRUE(assigned.IsOk()) << FormatError(assigned.GetError());
    EXPECT_EQ(env.environment.assetId, hdr);
    ASSERT_TRUE(coordinator_.AssignEnvironmentAsset(id_, {}, *reflection_).IsOk());
    EXPECT_TRUE(env.environment.IsNull());
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(env.environment.assetId, hdr);
    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    EXPECT_TRUE(env.environment.IsNull());
}

TEST_F(InspectorInteractionFixture, FogCardKeepsIndependentValidationAndStableControls) {
    auto& env = world_->AddComponent<scene::EnvironmentComponent>(entity_).Unwrap().get();
    env.skyMode = scene::SkyMode::Physical;
    const auto card = [&](std::string_view name) -> const inspector::SectionModel& {
        const auto& sections = projection_->Model().sections;
        return *std::ranges::find(sections, name, &inspector::SectionModel::title);
    };
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_EQ(card("Fog").rows.size(), 1U);
    const auto toggle = std::get<inspector::BoolRowModel>(card("Fog").rows[0]).key;
    const auto exposure = std::get<inspector::EnumRowModel>(card("Exposure").rows[0]).key;
    const auto& sun = std::get<inspector::TextRowModel>(card("Environment").rows.back());
    EXPECT_EQ(sun.label, "Sun");
    EXPECT_EQ(sun.value, "Default (60° · add Directional Light)");
    env.fogEnabled = true;
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_EQ(card("Fog").rows.size(), 9U);
    EXPECT_EQ(std::get<inspector::BoolRowModel>(card("Fog").rows[0]).key, toggle);
    EXPECT_EQ(std::get<inspector::EnumRowModel>(card("Exposure").rows[0]).key, exposure);
    EXPECT_EQ(std::get<inspector::FloatRowModel>(card("Fog").rows[1]).label, "Density");
    EXPECT_EQ(std::get<inspector::ColorRowModel>(card("Fog").rows[6]).label, "Color");
    env.fogDensity = 2.F;
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(card("Environment").rows.size(), 9U);
    EXPECT_TRUE(std::get<inspector::TextRowModel>(card("Fog").rows.back()).warning);
    env.fogDensity = .005F;
    env.skyHaze = 10.F;
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(card("Fog").rows.size(), 9U);
    EXPECT_TRUE(std::get<inspector::TextRowModel>(card("Environment").rows.back()).warning);
    EXPECT_EQ(std::get<inspector::BoolRowModel>(card("Fog").rows.back()).label, "Volumetric");
    env.fogVolumetric = true;
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_EQ(card("Fog").rows.size(), 12U);
    constexpr std::array labels{"View Distance", "Anisotropy", "Extinction Scale"};
    for (std::size_t i = 0; i < labels.size(); ++i)
        EXPECT_EQ(std::get<inspector::FloatRowModel>(card("Fog").rows[9 + i]).label, labels[i]);
}

TEST_F(InspectorInteractionFixture, ExposureModeProjectsOnlyRelevantFieldsAndKeepsHiddenValues) {
    auto added = world_->AddComponent<scene::EnvironmentComponent>(
        entity_, scene::EnvironmentComponent{.manualEV = 2.0F,
                                             .minEV = -4.0F,
                                             .maxEV = 5.0F,
                                             .lowPercent = 10.0F,
                                             .highPercent = 80.0F});
    ASSERT_TRUE(added.IsOk());
    auto& settings = added.Unwrap().get();
    const auto section = [&] {
        const auto sections = projection_->Model().sections;
        return std::ranges::find(sections, "Exposure", &inspector::SectionModel::title);
    };
    ASSERT_TRUE(Reproject().IsOk());
    const auto exposure = section();
    ASSERT_NE(exposure, projection_->Model().sections.end());
    ASSERT_EQ(exposure->rows.size(), 3U);
    EXPECT_EQ(std::get<inspector::FloatRowModel>(exposure->rows[1]).label, "Compensation");
    EXPECT_EQ(std::get<inspector::FloatRowModel>(exposure->rows[2]).label, "Manual EV");
    const auto* mode = std::get_if<inspector::EnumRowModel>(&exposure->rows[0]);
    ASSERT_NE(mode, nullptr);
    EXPECT_EQ(mode->label, "Mode");
    EXPECT_EQ(mode->presentation, inspector::EnumPresentation::Segments);
    ASSERT_EQ(mode->options.size(), 2U);
    EXPECT_EQ(mode->options[0].label, "Manual");
    EXPECT_EQ(mode->options[1].label, "Auto");
    const auto checkRange = [&](std::string_view name, float minimum, float maximum,
                                std::string_view hint) {
        for (const auto& row : section()->rows) {
            const auto* number = std::get_if<inspector::FloatRowModel>(&row);
            if (number && number->label == name) {
                EXPECT_EQ(number->minimum, minimum) << name;
                EXPECT_EQ(number->maximum, maximum) << name;
                EXPECT_EQ(number->hint, hint) << name;
                return;
            }
        }
        ADD_FAILURE() << "Missing exposure field " << name;
    };
    checkRange("Manual EV", -24.0F, 24.0F, "EV");
    checkRange("Compensation", -8.0F, 8.0F, "EV");
    const auto key = mode->key;
    const auto select = [&](scene::ExposureMode value) {
        const std::array<inspector::Intent, 3> intents{
            inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Begin},
            inspector::EditPropertyIntent{.key = key,
                                          .phase = inspector::PropertyEditPhase::Update,
                                          .value = core::MakeEnumRawValue(value)},
            inspector::EditPropertyIntent{.key = key,
                                          .phase = inspector::PropertyEditPhase::Commit},
        };
        return Dispatch(intents, Owner(key));
    };
    ASSERT_TRUE(select(scene::ExposureMode::Auto).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_EQ(section()->rows.size(), 8U);
    EXPECT_EQ(std::get<inspector::EnumRowModel>(section()->rows[0]).key, key);
    checkRange("Min EV", -24.0F, 5.0F, "EV");
    checkRange("Max EV", -4.0F, 24.0F, "EV");
    checkRange("Low Percent", 0.0F, 79.99F, "%");
    checkRange("High Percent", 10.01F, 100.0F, "%");
    checkRange("Speed Up", 0.1F, 16.0F, "1/s");
    checkRange("Speed Down", 0.1F, 16.0F, "1/s");
    EXPECT_EQ(settings.manualEV, 2.0F);
    ASSERT_TRUE(select(scene::ExposureMode::Manual).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(settings.lowPercent, 10.0F);
    EXPECT_EQ(settings.highPercent, 80.0F);
    EXPECT_TRUE(projection_->QuickProperties().empty());

    settings.manualEV = 25.0F;
    ASSERT_TRUE(Reproject().IsOk());
    const auto* warning = std::get_if<inspector::TextRowModel>(&section()->rows.back());
    ASSERT_NE(warning, nullptr);
    EXPECT_TRUE(warning->warning);
    EXPECT_NE(warning->access, inspector::PropertyAccess::Editable);
    EXPECT_NE(warning->value.find("Manual EV"), std::string_view::npos);
}

TEST_F(InspectorInteractionFixture, AmbientOcclusionToggleHidesFieldsWithoutLosingValues) {
    auto added = world_->AddComponent<scene::EnvironmentComponent>(
        entity_, scene::EnvironmentComponent{.aoRadius = 0.7F, .aoIntensity = 0.35F});
    ASSERT_TRUE(added.IsOk());
    auto& settings = added.Unwrap().get();
    const auto find = [&]<typename Row>(std::string_view label) -> const Row* {
        const auto sections = projection_->Model().sections;
        const auto section =
            std::ranges::find(sections, "Ambient Occlusion", &inspector::SectionModel::title);
        if (section != sections.end()) {
            for (const auto& row : section->rows) {
                if (const auto* value = std::get_if<Row>(&row); value && value->label == label)
                    return value;
            }
        }
        return nullptr;
    };
    const auto radius = [&] {
        return find.template operator()<inspector::FloatRowModel>("Radius");
    };
    const auto intensity = [&] {
        return find.template operator()<inspector::FloatRowModel>("Intensity");
    };
    ASSERT_TRUE(Reproject().IsOk());
    const auto* enabled = find.template operator()<inspector::BoolRowModel>("Enabled");
    ASSERT_NE(enabled, nullptr);
    EXPECT_TRUE(enabled->checked);
    ASSERT_NE(radius(), nullptr);
    ASSERT_NE(intensity(), nullptr);
    EXPECT_EQ(radius()->minimum, 0.05F);
    EXPECT_EQ(radius()->maximum, 1.0F);
    EXPECT_FLOAT_EQ(radius()->step, 0.05F);
    EXPECT_EQ(radius()->precision, 2);
    EXPECT_EQ(radius()->hint, "m");
    EXPECT_EQ(radius()->unit, editor_widgets::NumberUnit::Metres);
    EXPECT_EQ(intensity()->minimum, 0.0F);
    EXPECT_EQ(intensity()->maximum, 1.0F);
    EXPECT_FLOAT_EQ(intensity()->step, 0.05F);
    EXPECT_EQ(intensity()->precision, 2);
    const auto key = enabled->key;
    const auto radiusKey = radius()->key;
    const std::array<inspector::Intent, 3> intents{
        inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Begin},
        inspector::EditPropertyIntent{
            .key = key, .phase = inspector::PropertyEditPhase::Update, .value = false},
        inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Commit},
    };
    ASSERT_TRUE(Dispatch(intents, Owner(key)).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(radius(), nullptr);
    EXPECT_EQ(intensity(), nullptr);
    EXPECT_FALSE(settings.aoEnabled);
    EXPECT_FLOAT_EQ(settings.aoRadius, 0.7F);
    EXPECT_FLOAT_EQ(settings.aoIntensity, 0.35F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_NE(radius(), nullptr);
    ASSERT_NE(intensity(), nullptr);
    EXPECT_EQ(radius()->key, radiusKey);
    EXPECT_FLOAT_EQ(radius()->value, 0.7F);
    EXPECT_FLOAT_EQ(intensity()->value, 0.35F);
    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(radius(), nullptr);
    EXPECT_EQ(intensity(), nullptr);
    EXPECT_TRUE(projection_->QuickProperties().empty());
}

TEST_F(InspectorInteractionFixture, InvalidAmbientOcclusionProjectsAReadOnlyWarning) {
    ASSERT_TRUE(world_
                    ->AddComponent<scene::EnvironmentComponent>(
                        entity_, scene::EnvironmentComponent{.aoRadius = 0.0F})
                    .IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    const auto sections = projection_->Model().sections;
    const auto section =
        std::ranges::find(sections, "Ambient Occlusion", &inspector::SectionModel::title);
    ASSERT_NE(section, sections.end());
    const auto* warning = std::get_if<inspector::TextRowModel>(&section->rows.back());
    ASSERT_NE(warning, nullptr);
    EXPECT_TRUE(warning->warning);
    EXPECT_NE(warning->access, inspector::PropertyAccess::Editable);
    EXPECT_NE(warning->value.find("Ambient Occlusion Radius"), std::string_view::npos);
}

TEST_F(InspectorInteractionFixture, BloomVisibilityPreservesFieldKeysAndAuthoredValues) {
    auto added = world_->AddComponent<scene::EnvironmentComponent>(
        entity_, scene::EnvironmentComponent{.aoEnabled = false, .bloomFilterRadius = 1.25F});
    ASSERT_TRUE(added.IsOk());
    auto& settings = added.Unwrap().get();
    const auto section = [&]() -> const inspector::SectionModel& {
        const auto sections = projection_->Model().sections;
        return *std::ranges::find(sections, "Bloom", &inspector::SectionModel::title);
    };
    const auto radius = [&]() -> const inspector::FloatRowModel* {
        for (const auto& row : section().rows)
            if (const auto* value = std::get_if<inspector::FloatRowModel>(&row);
                value && value->label == "Filter Radius")
                return value;
        return nullptr;
    };
    ASSERT_TRUE(Reproject().IsOk());
    const auto hiddenRows = section().rows.size();
    EXPECT_EQ(radius(), nullptr);
    ASSERT_EQ(hiddenRows, 1U);
    const auto& enabledRow = std::get<inspector::BoolRowModel>(section().rows.front());
    EXPECT_EQ(enabledRow.label, "Enabled");
    const auto toggleKey = enabledRow.key;
    const auto toggle = [&](bool enabled) {
        const std::array<inspector::Intent, 3> intents{
            inspector::EditPropertyIntent{.key = toggleKey,
                                          .phase = inspector::PropertyEditPhase::Begin},
            inspector::EditPropertyIntent{
                .key = toggleKey, .phase = inspector::PropertyEditPhase::Update, .value = enabled},
            inspector::EditPropertyIntent{.key = toggleKey,
                                          .phase = inspector::PropertyEditPhase::Commit},
        };
        return Dispatch(intents, Owner(toggleKey));
    };
    ASSERT_TRUE(toggle(true).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_EQ(section().rows.size(), hiddenRows + 4);
    ASSERT_NE(radius(), nullptr);
    const auto radiusKey = radius()->key;
    EXPECT_EQ(radius()->minimum, 0.25F);
    EXPECT_EQ(radius()->maximum, 2.0F);
    EXPECT_FLOAT_EQ(radius()->value, 1.25F);
    ASSERT_TRUE(toggle(false).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(section().rows.size(), hiddenRows);
    EXPECT_EQ(radius(), nullptr);
    EXPECT_FLOAT_EQ(settings.bloomFilterRadius, 1.25F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    ASSERT_NE(radius(), nullptr);
    EXPECT_EQ(radius()->key, radiusKey);
    EXPECT_TRUE(projection_->QuickProperties().empty());
}

TEST_F(InspectorInteractionFixture, EnvironmentSectionsCollapseIndependentlyAndHaveNoProjectAaRow) {
    ASSERT_TRUE(world_->AddComponent<scene::EnvironmentComponent>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    constexpr std::array names{"Environment", "Fog", "Exposure", "Ambient Occlusion", "Bloom"};
    const auto cards = [&] {
        const auto sections = projection_->Model().sections;
        const auto first =
            std::ranges::find(sections, "Environment", &inspector::SectionModel::title);
        return sections.subspan(static_cast<std::size_t>(first - sections.begin()));
    };
    ASSERT_GE(cards().size(), names.size());
    for (std::size_t i = 0; i < names.size(); ++i) {
        EXPECT_EQ(cards()[i].title, names[i]);
        EXPECT_TRUE(cards()[i].expanded);
        for (const auto& row : cards()[i].rows)
            if (const auto* e = std::get_if<inspector::EnumRowModel>(&row))
                EXPECT_NE(e->label, "Anti-Aliasing");
    }
    ASSERT_EQ(cards()[0].rows.size(), 4U);
    EXPECT_TRUE(std::get<inspector::TextRowModel>(cards()[0].rows.back()).warning);
    EXPECT_EQ(std::get<inspector::BoolRowModel>(cards()[0].rows[0]).label, "Active");
    ASSERT_EQ(cards()[4].rows.size(), 1U);
    EXPECT_EQ(std::get<inspector::BoolRowModel>(cards()[4].rows.front()).label, "Enabled");
    InspectorIntentDispatcher dispatcher;
    for (std::size_t i = 0; i < names.size(); ++i) {
        for (const bool expanded : {false, true}) {
            const std::array<inspector::Intent, 1> intents{
                inspector::SetSectionExpandedIntent{cards()[i].key, expanded}};
            ASSERT_TRUE(dispatcher.Dispatch(uiState_, *projection_, intents).IsOk());
            ASSERT_TRUE(Reproject().IsOk());
            for (std::size_t j = 0; j < names.size(); ++j)
                EXPECT_EQ(cards()[j].expanded, j != i || expanded) << names[j];
        }
    }
    EXPECT_TRUE(projection_->QuickProperties().empty());
}

TEST_F(InspectorInteractionFixture, InvalidBloomProjectsAReadOnlyWarning) {
    ASSERT_TRUE(
        world_
            ->AddComponent<scene::EnvironmentComponent>(
                entity_, scene::EnvironmentComponent{.bloomEnabled = true, .bloomSoftKnee = 1.25F})
            .IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    const auto sections = projection_->Model().sections;
    const auto section = std::ranges::find(sections, "Bloom", &inspector::SectionModel::title);
    ASSERT_NE(section, sections.end());
    const auto* warning = std::get_if<inspector::TextRowModel>(&section->rows.back());
    ASSERT_NE(warning, nullptr);
    EXPECT_TRUE(warning->warning);
    EXPECT_NE(warning->access, inspector::PropertyAccess::Editable);
    EXPECT_NE(warning->value.find("Bloom Soft Knee"), std::string_view::npos);
}

TEST_F(InspectorInteractionFixture, QuickGroupDoesNotGuessAndPreservesTheSingleLightGroup) {
    ASSERT_TRUE(world_->AddComponent<scene::MeshRenderer>(entity_).IsOk());
    ASSERT_TRUE(world_->AddComponent<scene::ReflectionProbe>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_TRUE(projection_->QuickProperties().empty());

    ASSERT_TRUE(world_->AddComponent<scene::PointLight>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    EXPECT_EQ(projection_->QuickPropertiesIcon(), ui_theme::EditorIconRole::EditorPointLight);
    EXPECT_EQ(projection_->QuickProperties().size(), 4U);
}

TEST_F(InspectorInteractionFixture, QuickProbeBlendRetainsTheInspectorBoundsAndUnit) {
    ASSERT_TRUE(world_->AddComponent<scene::ReflectionProbe>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    const auto fields = projection_->QuickProperties();
    ASSERT_EQ(fields.size(), 2U);
    EXPECT_EQ(fields[0].shortLabel, "Pri");
    EXPECT_TRUE(std::holds_alternative<inspector::IntegerRowModel>(fields[0].row));
    EXPECT_EQ(fields[1].shortLabel, "Blend");
    const auto* blend = std::get_if<inspector::FloatRowModel>(&fields[1].row);
    ASSERT_NE(blend, nullptr);
    EXPECT_EQ(blend->unit, editor_widgets::NumberUnit::Metres);
    ASSERT_TRUE(blend->minimum);
    EXPECT_FLOAT_EQ(*blend->minimum, 0.0F);
}

TEST_F(InspectorInteractionFixture, QuickVolumeReadoutTracksPreviewAndInspectorLimit) {
    ASSERT_TRUE(world_->AddComponent<scene::IrradianceVolume>(entity_).IsOk());
    ASSERT_TRUE(sceneWorld_->SetTransform(entity_, {.scale = {20, 12, 8}}).IsOk());
    scene::ComputeWorldTransforms(*world_).OnUpdate();
    ASSERT_TRUE(Reproject().IsOk());
    const auto fields = projection_->QuickProperties();
    ASSERT_EQ(fields.size(), 2U);
    const auto* spacing = std::get_if<inspector::FloatRowModel>(&fields.front().row);
    ASSERT_NE(spacing, nullptr);
    const auto key = spacing->key;
    EXPECT_EQ(spacing->unit, editor_widgets::NumberUnit::Metres);
    const auto checkEstimate = [&](std::string_view text, bool error) {
        auto quick = projection_->QuickProperties();
        ASSERT_EQ(quick.size(), 2U);
        const auto* readout = std::get_if<inspector::TextRowModel>(&quick.back().row);
        ASSERT_NE(readout, nullptr);
        EXPECT_EQ(readout->value, text);
        EXPECT_EQ(readout->error, error);
        EXPECT_FALSE(readout->key.IsValid());
        const auto& model = projection_->Model();
        const auto section =
            std::ranges::find(model.sections, "Irradiance Volume", &inspector::SectionModel::title);
        ASSERT_NE(section, model.sections.end());
        for (const auto& row : section->rows) {
            const auto* probes = std::get_if<inspector::TextRowModel>(&row);
            if (probes && probes->label == "Probes") {
                EXPECT_EQ(probes->error, error);
                if (error)
                    EXPECT_EQ(probes->diagnostic, readout->diagnostic);
                return;
            }
        }
        ADD_FAILURE() << "The Inspector Probes row is missing";
    };
    checkEstimate("240 probes", false);
    using inspector::EditPropertyIntent;
    using inspector::Intent;
    using inspector::PropertyEditPhase;
    const std::array preview{Intent{EditPropertyIntent{key, PropertyEditPhase::Begin}},
                             Intent{EditPropertyIntent{key, PropertyEditPhase::Update, 0.25F}}};
    ASSERT_TRUE(Dispatch(preview, Owner(key)).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    checkEstimate("122,880 probes", true);

    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::Escape).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    checkEstimate("240 probes", false);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 0U);
}

TEST_F(InspectorInteractionFixture, QuickAndPaneFinishOldPropertyBeforeBeginningTheOther) {
    ASSERT_TRUE(world_->AddComponent<scene::RectangleLight>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    using inspector::EditPropertyIntent;
    using inspector::Intent;
    using inspector::PropertyEditPhase;
    const auto quick = projection_->QuickProperties();
    const auto width = std::ranges::find(quick, "width", &inspector::QuickProperty::name);
    ASSERT_NE(width, quick.end());
    const auto upper = std::get<inspector::FloatRowModel>(width->row).key;
    const auto lower = FindInspectorKey(projection_->Model(), "Width");
    ASSERT_NE(upper, lower);
    EXPECT_EQ(projection_->ResolveProperty(upper).Unwrap(),
              projection_->ResolveProperty(lower).Unwrap());
    const auto* light = world_->TryGetComponent<scene::RectangleLight>(entity_);
    const float initial = light->width;

    InspectorIntentDispatcher dispatcher;
    for (const bool startInQuick : {false, true}) {
        const auto oldKey = startInQuick ? upper : lower;
        const auto newKey = startInQuick ? lower : upper;
        const std::array begin{Intent{EditPropertyIntent{oldKey, PropertyEditPhase::Begin}}};
        ASSERT_TRUE(Dispatch(begin, Owner(oldKey)).IsOk());
        const auto before = light->width;
        const std::array finish{
            Intent{EditPropertyIntent{oldKey, PropertyEditPhase::Update, before + 1.0F}},
            Intent{EditPropertyIntent{oldKey, PropertyEditPhase::Commit}}};
        const std::array replace{Intent{EditPropertyIntent{newKey, PropertyEditPhase::Begin}}};
        const auto active = inspector::OwnerObservation{
            .paneDrawn = true, .observedKey = newKey, .ownsEditFocus = true};
        coordinator_.BeginFrame();
        auto routed =
            RouteInspectorIntents({.dispatcher = &dispatcher,
                                   .state = &uiState_,
                                   .projection = projection_.get(),
                                   .sceneEdit = &coordinator_,
                                   .intents = startInQuick ? std::span<const Intent>{replace}
                                                           : std::span<const Intent>{finish},
                                   .owner = startInQuick ? &active : nullptr,
                                   .quickIntents = startInQuick ? std::span<const Intent>{finish}
                                                                : std::span<const Intent>{replace},
                                   .quickOwner = startInQuick ? nullptr : &active,
                                   .reflection = reflection_.get()});
        ASSERT_TRUE(routed.IsOk()) << routed.GetError().Message();
        ASSERT_TRUE(coordinator_.EndFrame().IsOk());
        ASSERT_NE(coordinator_.ActiveInspectorKey(), nullptr);
        EXPECT_EQ(*coordinator_.ActiveInspectorKey(), newKey);
        EXPECT_FLOAT_EQ(light->width, before + 1);
        ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::Escape).IsOk());
    }
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 2U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(light->width, initial);
}

TEST_F(InspectorInteractionFixture, RotationDragRetainsOtherEulerAxesUntilEditEnds) {
    const auto key = FindInspectorKey(projection_->Model(), "Rotation");
    auto& rotation = world_->TryGetComponent<scene::Transform>(entity_)->rotation;
    const auto initial = math::float3{89, 85, 17} * (math::kPi / 180.0F);
    rotation = math::Quat::FromEuler(initial.x, initial.y, initial.z);
    const auto before = rotation;
    dgui::test::ImGuiContextGuard guard(800, 600);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto draw = [&]() {
        coordinator_.BeginFrame();
        const auto* editing = interaction_.InspectorKey();
        const std::array rows{inspector::RowModel{
            inspector::RotationRowModel{.key = key,
                                        .label = "Rotation",
                                        .value = rotation,
                                        .editing = editing && *editing == key}}};
        const std::array sections{inspector::SectionModel{
            .key = UiKey{20}, .title = "TRANSFORM", .bodySurfaceHeight = 23, .rows = rows}};
        const inspector::Model model{
            .identity = {.name = "Light", .typeLabel = "Scene Entity", .status = "Editable"},
            .sections = sections};
        auto drawn = DrawInspectorModel(runtime, support, model);
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
        ASSERT_TRUE(Dispatch(drawn.Unwrap().intents, drawn.Unwrap().owner).IsOk());
        ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    };
    draw();
    dgui::test::QueueMousePosition(220, 130);
    draw();
    dgui::test::QueuePrimaryMouseButton(true);
    draw();
    ASSERT_TRUE(coordinator_.HasActiveInteraction());
    const auto displayed = support.rotationEdit.degrees;
    EXPECT_NEAR(displayed.x, 89, 0.001F);
    EXPECT_NEAR(displayed.z, 17, 0.001F);
    for (const float x : {240.0F, 260.0F, 280.0F}) {
        dgui::test::QueueMousePosition(x, 130);
        draw();
        EXPECT_FLOAT_EQ(support.rotationEdit.degrees.x, displayed.x);
        EXPECT_FLOAT_EQ(support.rotationEdit.degrees.z, displayed.z);
        const auto radians = support.rotationEdit.degrees * (math::kPi / 180.0F);
        EXPECT_NEAR(
            std::abs(math::Dot(rotation, math::Quat::FromEuler(radians.x, radians.y, radians.z))),
            1, 1e-5F);
    }
    EXPECT_GT(support.rotationEdit.degrees.y, 90);
    dgui::test::QueuePrimaryMouseButton(false);
    draw();
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    draw();
    math::float3 decomposed;
    math::ToEuler(rotation, decomposed.x, decomposed.y, decomposed.z);
    EXPECT_NEAR(support.rotationEdit.degrees.x, decomposed.x * 180 / math::kPi, 0.001F);
    EXPECT_NEAR(support.rotationEdit.degrees.z, decomposed.z * 180 / math::kPi, 0.001F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_NEAR(std::abs(math::Dot(rotation, before)), 1, 1e-5F);
}

class InspectorPropertySwitchTest : public InspectorInteractionFixture,
                                    public ::testing::WithParamInterface<std::tuple<bool, bool>> {};

TEST_P(InspectorPropertySwitchTest, TextCommitPrecedesPressOnAnotherProperty) {
    const auto [rotationFirst, scalar] = GetParam();
    ASSERT_TRUE(world_->AddComponent<scene::DirectionalLight>(entity_).IsOk());
    ASSERT_TRUE(Reproject().IsOk());
    const auto rotationKey = FindInspectorKey(projection_->Model(), "Rotation");
    const auto targetKey =
        scalar ? FindInspectorKey(projection_->Model(), "Intensity") : positionKey_;
    dgui::test::ImGuiContextGuard guard(800, 600);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto draw = [&]() {
        coordinator_.BeginFrame();
        const auto* editing = interaction_.InspectorKey();
        auto& transform = *world_->TryGetComponent<scene::Transform>(entity_);
        auto& light = *world_->TryGetComponent<scene::DirectionalLight>(entity_);
        const inspector::RowModel rotation =
            inspector::RotationRowModel{.key = rotationKey,
                                        .label = "Rotation",
                                        .value = transform.rotation,
                                        .editing = editing && *editing == rotationKey};
        const inspector::RowModel target =
            scalar ? inspector::RowModel{inspector::FloatRowModel{.key = targetKey,
                                                                  .label = "Intensity",
                                                                  .value = light.intensity,
                                                                  .editing = editing &&
                                                                             *editing == targetKey}}
                   : inspector::RowModel{
                         inspector::Float3RowModel{.key = targetKey,
                                                   .label = "Position",
                                                   .value = transform.position,
                                                   .editing = editing && *editing == targetKey}};
        const std::array rows{rotationFirst ? rotation : target, rotationFirst ? target : rotation};
        const std::array sections{inspector::SectionModel{
            .key = UiKey{20}, .title = "LIGHT", .bodySurfaceHeight = 46, .rows = rows}};
        const inspector::Model model{
            .identity = {.name = "Light", .typeLabel = "Directional Light", .status = "Editable"},
            .sections = sections};
        auto drawn = DrawInspectorModel(runtime, support, model);
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
        const auto dispatched = Dispatch(drawn.Unwrap().intents, drawn.Unwrap().owner);
        ASSERT_TRUE(dispatched.IsOk()) << FormatError(dispatched.GetError());
        ASSERT_TRUE(coordinator_.EndFrame().IsOk());
        ASSERT_TRUE(Reproject().IsOk());
    };
    const float rotationY = rotationFirst ? 130.0F : 153.0F;
    const float targetY = rotationFirst ? 153.0F : 130.0F;
    draw();
    dgui::test::QueueMousePosition(145, rotationY);
    draw();
    dgui::test::QueueKey(ImGuiMod_Ctrl, true);
    draw();
    dgui::test::QueuePrimaryMouseButton(true);
    draw();
    dgui::test::QueuePrimaryMouseButton(false);
    draw();
    dgui::test::QueueKey(ImGuiMod_Ctrl, false);
    draw();
    dgui::test::QueueKey(ImGuiMod_Ctrl, true);
    dgui::test::QueueKey(ImGuiKey_A, true);
    draw();
    dgui::test::QueueKey(ImGuiKey_A, false);
    dgui::test::QueueKey(ImGuiMod_Ctrl, false);
    draw();
    dgui::test::QueueText("17");
    draw();
    draw(); // InputText allows overlap on this idle frame, before the next field's press.
    const auto expected = math::Quat::FromAxisAngle({1, 0, 0}, 17 * math::kPi / 180);
    EXPECT_NEAR(
        std::abs(math::Dot(world_->TryGetComponent<scene::Transform>(entity_)->rotation, expected)),
        1, 1e-5F);
    dgui::test::QueueMousePosition(145, targetY);
    draw();
    dgui::test::QueuePrimaryMouseButton(true);
    draw();
    ASSERT_NE(interaction_.InspectorKey(), nullptr);
    EXPECT_EQ(*interaction_.InspectorKey(), targetKey);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    dgui::test::QueueMousePosition(165, targetY);
    draw();
    dgui::test::QueuePrimaryMouseButton(false);
    draw();
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 2U);
    EXPECT_NEAR(
        std::abs(math::Dot(world_->TryGetComponent<scene::Transform>(entity_)->rotation, expected)),
        1, 1e-5F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(world_->TryGetComponent<scene::Transform>(entity_)->position, beforePosition_);
    EXPECT_FLOAT_EQ(world_->TryGetComponent<scene::DirectionalLight>(entity_)->intensity, 1);
    EXPECT_NEAR(
        std::abs(math::Dot(world_->TryGetComponent<scene::Transform>(entity_)->rotation, expected)),
        1, 1e-5F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_NEAR(std::abs(math::Dot(world_->TryGetComponent<scene::Transform>(entity_)->rotation,
                                   math::Quat{})),
                1, 1e-5F);
}

INSTANTIATE_TEST_SUITE_P(DrawOrderAndTarget, InspectorPropertySwitchTest,
                         ::testing::Combine(::testing::Bool(), ::testing::Bool()));

class InspectorRotationPoleTest : public InspectorInteractionFixture,
                                  public ::testing::WithParamInterface<float> {};

TEST_P(InspectorRotationPoleTest, RestartingDragAtPoleOnlyAppliesRequestedLocalRotation) {
    const auto key = FindInspectorKey(projection_->Model(), "Rotation");
    auto& rotation = world_->TryGetComponent<scene::Transform>(entity_)->rotation;
    rotation = math::Quat::FromEuler(0.7F, GetParam(), 0.3F);
    const auto initial = rotation;
    dgui::test::ImGuiContextGuard guard(800, 600);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto draw = [&]() {
        coordinator_.BeginFrame();
        const auto* editing = interaction_.InspectorKey();
        const std::array rows{inspector::RowModel{
            inspector::RotationRowModel{.key = key,
                                        .label = "Rotation",
                                        .value = rotation,
                                        .editing = editing && *editing == key}}};
        const std::array sections{inspector::SectionModel{
            .key = UiKey{20}, .title = "TRANSFORM", .bodySurfaceHeight = 23, .rows = rows}};
        const inspector::Model model{
            .identity = {.name = "Light", .typeLabel = "Scene Entity", .status = "Editable"},
            .sections = sections};
        auto drawn = DrawInspectorModel(runtime, support, model);
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
        ASSERT_TRUE(Dispatch(drawn.Unwrap().intents, drawn.Unwrap().owner).IsOk());
        ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    };
    draw();
    for (int gesture = 0; gesture < 2; ++gesture) {
        const float startX = 145.0F + gesture * 20.0F;
        dgui::test::QueueMousePosition(startX, 130);
        draw();
        dgui::test::QueuePrimaryMouseButton(true);
        draw();
        const auto before = rotation;
        const float beforeX = support.rotationEdit.degrees.x;
        dgui::test::QueueMousePosition(startX + 10, 130);
        draw();
        const float delta = (support.rotationEdit.degrees.x - beforeX) * math::kPi / 180;
        ASSERT_GT(std::abs(delta), 0.001F);
        const auto expected = before * math::Quat::FromAxisAngle({1, 0, 0}, delta);
        for (const auto basis :
             {math::float3{1, 0, 0}, math::float3{0, 1, 0}, math::float3{0, 0, 1}}) {
            const auto actualAxis = rotation.RotateVector(basis);
            const auto expectedAxis = expected.RotateVector(basis);
            EXPECT_NEAR(actualAxis.x, expectedAxis.x, 2e-5F);
            EXPECT_NEAR(actualAxis.y, expectedAxis.y, 2e-5F);
            EXPECT_NEAR(actualAxis.z, expectedAxis.z, 2e-5F);
        }
        dgui::test::QueuePrimaryMouseButton(false);
        draw();
        EXPECT_FALSE(coordinator_.HasActiveInteraction());
        draw();
    }
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 2U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_NEAR(std::abs(math::Dot(rotation, initial)), 1, 1e-5F);
}

INSTANTIATE_TEST_SUITE_P(YawPoles, InspectorRotationPoleTest,
                         ::testing::Values(math::kHalfPi, -math::kHalfPi));

TEST_F(InspectorInteractionFixture, PaletteClicksDoNotStartEditsOnCoveredScalarOrVectorRows) {
    ASSERT_TRUE(world_->AddComponent<scene::DirectionalLight>(entity_).IsOk());
    world_->TryGetComponent<scene::DirectionalLight>(entity_)->color = {1, 0.5F, 0};
    ASSERT_TRUE(Reproject().IsOk());
    positionKey_ = FindInspectorKey(projection_->Model(), "Position");
    const auto colorKey = FindInspectorKey(projection_->Model(), "Color");
    const auto intensityKey = FindInspectorKey(projection_->Model(), "Intensity");
    dgui::test::ImGuiContextGuard guard(800, 600);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto draw = [&]() {
        coordinator_.BeginFrame();
        const auto* editing = interaction_.InspectorKey();
        const auto& light = *world_->TryGetComponent<scene::DirectionalLight>(entity_);
        const std::array rows{inspector::RowModel{inspector::ColorRowModel{
                                  .key = colorKey,
                                  .label = "Color",
                                  .value = light.color,
                                  .editing = editing && *editing == colorKey}},
                              inspector::RowModel{inspector::FloatRowModel{
                                  .key = intensityKey,
                                  .label = "Intensity",
                                  .value = light.intensity,
                                  .editing = editing && *editing == intensityKey}},
                              inspector::RowModel{inspector::Float3RowModel{
                                  .key = positionKey_,
                                  .label = "Position",
                                  .value = beforePosition_,
                                  .editing = editing && *editing == positionKey_}}};
        const std::array sections{inspector::SectionModel{
            .key = UiKey{20}, .title = "LIGHT", .bodySurfaceHeight = 180, .rows = rows}};
        const inspector::Model model{
            .identity = {.name = "Light", .typeLabel = "Directional Light", .status = "Editable"},
            .sections = sections};
        auto drawn = DrawInspectorModel(runtime, support, model);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        for (const auto& intent : drawn.Unwrap().intents) {
            EXPECT_FALSE(std::holds_alternative<inspector::SetScrollIntent>(intent));
            if (const auto* property = std::get_if<inspector::EditPropertyIntent>(&intent)) {
                EXPECT_EQ(property->key, colorKey);
            }
        }
        const auto dispatched = Dispatch(drawn.Unwrap().intents, drawn.Unwrap().owner);
        ASSERT_TRUE(dispatched.IsOk()) << dispatched.GetError().Message();
        ASSERT_TRUE(coordinator_.EndFrame().IsOk());
        ASSERT_TRUE(Reproject().IsOk());
    };
    const auto click = [&](float x, float y) {
        dgui::test::QueueMousePosition(x, y);
        draw();
        dgui::test::QueuePrimaryMouseButton(true);
        draw();
        dgui::test::QueuePrimaryMouseButton(false);
        draw();
    };
    draw();
    click(180, 130);
    const auto popup = dgui::test::OpenPopupRect();
    ASSERT_TRUE(popup.has_value());
    // Blank palette chrome covers Intensity; the top of the hue ring covers Position.
    click(popup->min.x + 30, popup->min.y + 8);
    ASSERT_TRUE(dgui::test::HasOpenPopup());
    ASSERT_EQ(interaction_.InspectorKey() ? *interaction_.InspectorKey() : UiKey{}, colorKey);
    dgui::test::QueueMouseWheel(-1);
    draw();
    ASSERT_TRUE(dgui::test::HasOpenPopup());
    click(popup->min.x + 92, popup->min.y + 41);
    ASSERT_TRUE(dgui::test::HasOpenPopup());
    ASSERT_EQ(interaction_.InspectorKey() ? *interaction_.InspectorKey() : UiKey{}, colorKey);
    EXPECT_NE(world_->TryGetComponent<scene::DirectionalLight>(entity_)->color,
              (math::float3{1, 0.5F, 0}));
    EXPECT_FLOAT_EQ(world_->TryGetComponent<scene::DirectionalLight>(entity_)->intensity, 1);
    EXPECT_EQ(world_->TryGetComponent<scene::Transform>(entity_)->position, beforePosition_);
    click(popup->min.x + 300, popup->min.y + 226);
    EXPECT_FALSE(dgui::test::HasOpenPopup());
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(world_->TryGetComponent<scene::DirectionalLight>(entity_)->color,
              (math::float3{1, 0.5F, 0}));
}

TEST_F(InspectorInteractionFixture, LightScalarDragsRespectMinimaAndCanMoveBackIntoRange) {
    ASSERT_TRUE(world_->AddComponent<scene::DirectionalLight>(entity_).IsOk());
    auto& light = *world_->TryGetComponent<scene::DirectionalLight>(entity_);
    light.castsShadow = true;
    light.shadowDistance = 1;
    dgui::test::ImGuiContextGuard guard(800, 600);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    for (const auto label : {"Shadow Depth Bias", "Shadow Normal Offset", "Shadow Distance",
                             "Intensity", "Ambient Strength"}) {
        SCOPED_TRACE(label);
        ASSERT_TRUE(Reproject().IsOk());
        const auto key = FindInspectorKey(projection_->Model(), label);
        ASSERT_TRUE(key.IsValid());
        const auto draw = [&]() {
            coordinator_.BeginFrame();
            std::vector<inspector::RowModel> rows;
            for (const auto& section : projection_->Model().sections)
                for (const auto& row : section.rows)
                    if (const auto* scalar = std::get_if<inspector::FloatRowModel>(&row);
                        scalar && scalar->key == key)
                        rows.push_back(*scalar);
            ASSERT_EQ(rows.size(), 1U);
            const std::array sections{inspector::SectionModel{
                .key = UiKey{20}, .title = "LIGHT", .bodySurfaceHeight = 23, .rows = rows}};
            const inspector::Model model{.identity = {.name = "Light",
                                                      .typeLabel = "Directional Light",
                                                      .status = "Editable"},
                                         .sections = sections};
            auto drawn = DrawInspectorModel(runtime, support, model);
            ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
            const auto dispatched = Dispatch(drawn.Unwrap().intents, drawn.Unwrap().owner);
            ASSERT_TRUE(dispatched.IsOk()) << dispatched.GetError().Message();
            ASSERT_TRUE(coordinator_.EndFrame().IsOk());
            ASSERT_TRUE(Reproject().IsOk());
        };
        const auto value = [&]() {
            if (std::string_view(label) == "Shadow Depth Bias")
                return light.shadowDepthBias;
            if (std::string_view(label) == "Shadow Normal Offset")
                return light.shadowNormalOffset;
            if (std::string_view(label) == "Shadow Distance")
                return light.shadowDistance;
            if (std::string_view(label) == "Intensity")
                return light.intensity;
            return light.ambientStrength;
        };
        draw();
        dgui::test::QueueMousePosition(155, 130);
        draw();
        dgui::test::QueuePrimaryMouseButton(true);
        draw();
        dgui::test::QueueMousePosition(-220, 130);
        draw();
        EXPECT_FLOAT_EQ(value(), std::string_view(label) == "Shadow Distance" ? 0.01F : 0.0F);
        dgui::test::QueueMousePosition(240, 130);
        draw();
        EXPECT_GT(value(), 0);
        dgui::test::QueuePrimaryMouseButton(false);
        draw();
        EXPECT_FALSE(coordinator_.HasActiveInteraction());
    }
}

TEST_F(InspectorInteractionFixture, Float3SurfaceReleaseRoutesSingleCommit) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto drawAndRoute = [&] { return DrawPositionInspector(runtime, support); };
    ASSERT_TRUE(drawAndRoute().IsOk());
    dgui::test::QueueMousePosition(155, 134);
    ASSERT_TRUE(drawAndRoute().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(drawAndRoute().IsOk());
    dgui::test::QueueMousePosition(175, 134);
    ASSERT_TRUE(drawAndRoute().IsOk());
    const auto preview = world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position;
    EXPECT_GT(preview.x, beforePosition_.x);
    dgui::test::QueuePrimaryMouseButton(false);
    auto drawn = drawAndRoute();
    ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
    EXPECT_TRUE(drawn.Unwrap().owner.pointerInsideControl);
    EXPECT_EQ(CountPropertyPhase(drawn.Unwrap().intents, inspector::PropertyEditPhase::Commit), 1U);
    EXPECT_EQ(CountPropertyPhase(drawn.Unwrap().intents, inspector::PropertyEditPhase::Cancel), 0U);
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FALSE(editContext_.commandStack.IsMergeGestureActive());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position, preview);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
}

enum class NumberCancellation { Escape, RightButton, ReturnToStart, InvalidText, UnchangedText };
class InspectorNumberCancellationTest : public InspectorInteractionFixture,
                                        public ::testing::WithParamInterface<NumberCancellation> {};

TEST_P(InspectorNumberCancellationTest, RestoresOriginalWithoutAnUndoRecord) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto draw = [&] {
        const auto result = DrawPositionInspector(runtime, support);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    };
    draw();
    dgui::test::QueueMousePosition(155, 134);
    draw();
    dgui::test::QueuePrimaryMouseButton(true);
    draw();
    if (GetParam() == NumberCancellation::InvalidText ||
        GetParam() == NumberCancellation::UnchangedText) {
        dgui::test::QueuePrimaryMouseButton(false);
        draw();
        dgui::test::QueueText(GetParam() == NumberCancellation::InvalidText ? "2 + 3" : "0");
        draw();
        dgui::test::QueueKey(ImGuiKey_Enter, true);
        draw();
    } else {
        dgui::test::QueueMousePosition(175, 134);
        draw();
        EXPECT_GT(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position.x,
                  beforePosition_.x);
        if (GetParam() == NumberCancellation::Escape) {
            dgui::test::QueueKey(ImGuiKey_Escape, true);
            draw();
        } else if (GetParam() == NumberCancellation::RightButton) {
            dgui::test::QueueMouseButton(ImGuiMouseButton_Right, true);
            draw();
        } else {
            dgui::test::QueueMousePosition(155, 134);
            draw();
        }
        dgui::test::QueuePrimaryMouseButton(false);
        draw();
    }
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 0U);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
}
INSTANTIATE_TEST_SUITE_P(CancelAndNoChange, InspectorNumberCancellationTest,
                         ::testing::Values(NumberCancellation::Escape,
                                           NumberCancellation::RightButton,
                                           NumberCancellation::ReturnToStart,
                                           NumberCancellation::InvalidText,
                                           NumberCancellation::UnchangedText));

TEST_F(InspectorInteractionFixture, NumericTextCommitMakesOneUndoAndTabOpensTheNextAxis) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    dgui::test::EnableKeyboardNavigation();
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto draw = [&] {
        const auto result = DrawPositionInspector(runtime, support);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    };
    draw();
    dgui::test::QueueMousePosition(155, 134);
    draw();
    dgui::test::QueuePrimaryMouseButton(true);
    draw();
    dgui::test::QueuePrimaryMouseButton(false);
    draw();
    dgui::test::QueueText("2");
    draw();
    dgui::test::QueueText("5");
    draw();
    dgui::test::QueueKey(ImGuiKey_Tab, true);
    draw();
    dgui::test::QueueKey(ImGuiKey_Tab, false);
    draw();
    EXPECT_FLOAT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position.x, 25);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    dgui::test::QueueText("4");
    draw();
    dgui::test::QueueKey(ImGuiMod_Shift, true);
    draw();
    dgui::test::QueueKey(ImGuiKey_Tab, true);
    draw();
    dgui::test::QueueKey(ImGuiKey_Tab, false);
    draw();
    dgui::test::QueueKey(ImGuiMod_Shift, false);
    draw();
    EXPECT_FLOAT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position.x, 25);
    EXPECT_FLOAT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position.y, 4);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 2U);
    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::Escape).IsOk());
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(world_->GetComponent<scene::Transform>(entity_).Unwrap().get().position,
              beforePosition_);
}

class InspectorExternalCancelTest : public InspectorInteractionFixture,
                                    public ::testing::WithParamInterface<bool> {};

TEST_P(InspectorExternalCancelTest, WindowFocusCancellationEndsTheNativeNumberSession) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto draw = [&] { return DrawPositionInspector(runtime, support); };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(155, 134);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    if (GetParam()) {
        dgui::test::QueuePrimaryMouseButton(false);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueText("42");
    } else {
        dgui::test::QueueMousePosition(175, 134);
    }
    ASSERT_TRUE(draw().IsOk());
    ASSERT_NE(world_->TryGetComponent<scene::Transform>(entity_)->position, beforePosition_);
    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::WindowFocusLost).IsOk());
    dgui::test::QueueFocus(false);
    auto cancelled = draw();
    ASSERT_TRUE(cancelled.IsOk()) << FormatError(cancelled.GetError());
    EXPECT_EQ(CountPropertyPhase(cancelled.Unwrap().intents, inspector::PropertyEditPhase::Update),
              0U);
    EXPECT_EQ(CountPropertyPhase(cancelled.Unwrap().intents, inspector::PropertyEditPhase::Commit),
              0U);
    dgui::test::QueuePrimaryMouseButton(false);
    dgui::test::QueueFocus(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueText("7");
    auto resumed = draw();
    ASSERT_TRUE(resumed.IsOk()) << FormatError(resumed.GetError());
    EXPECT_EQ(CountPropertyPhase(resumed.Unwrap().intents, inspector::PropertyEditPhase::Update),
              0U);
    EXPECT_EQ(world_->TryGetComponent<scene::Transform>(entity_)->position, beforePosition_);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 0U);
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
}
INSTANTIATE_TEST_SUITE_P(TextAndDrag, InspectorExternalCancelTest, ::testing::Bool());

TEST_F(InspectorInteractionFixture, SelectionCancellationDoesNotReuseThePreviousEntityTextBuffer) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto draw = [&] { return DrawPositionInspector(runtime, support); };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(155, 134);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueText("42");
    ASSERT_TRUE(draw().IsOk());
    const auto previous = entity_;
    auto created = sceneWorld_->CreateEntity();
    ASSERT_TRUE(created.IsOk());
    entity_ = created.Unwrap();
    id_ = *sceneWorld_->GetSceneId(entity_);
    ASSERT_TRUE(world_->AddComponent<camera::CameraComponent>(entity_).IsOk());
    ASSERT_TRUE(coordinator_.RequestSelection({.targets = {id_}}).IsOk());
    auto switched = draw();
    ASSERT_TRUE(switched.IsOk()) << FormatError(switched.GetError());
    EXPECT_EQ(CountPropertyPhase(switched.Unwrap().intents, inspector::PropertyEditPhase::Update),
              0U);
    EXPECT_EQ(world_->TryGetComponent<scene::Transform>(previous)->position, beforePosition_);
    EXPECT_EQ(world_->TryGetComponent<scene::Transform>(entity_)->position, (math::float3{}));
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 0U);
    // A fresh click on the reused field ID must start with the new entity's value.
    dgui::test::QueueMousePosition(155, 134);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueText("7");
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueKey(ImGuiKey_Enter, true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueKey(ImGuiKey_Enter, false);
    ASSERT_TRUE(draw().IsOk());
    EXPECT_FLOAT_EQ(world_->TryGetComponent<scene::Transform>(entity_)->position.x, 7);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
}

TEST_F(InspectorInteractionFixture, InvalidRotationTextRollsBackBeforeTheNextAxisBegins) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto key = FindInspectorKey(projection_->Model(), "Rotation");
    ASSERT_TRUE(key.IsValid());
    const auto before = world_->TryGetComponent<scene::Transform>(entity_)->rotation;
    const auto draw = [&]() -> Result<inspector::DrawResult> {
        coordinator_.BeginFrame();
        DUCT_TRY(Reproject());
        const std::array rows{inspector::RowModel{inspector::RotationRowModel{
            .key = key,
            .label = "Rotation",
            .value = world_->TryGetComponent<scene::Transform>(entity_)->rotation,
            .editing = interaction_.InspectorKey() != nullptr}}};
        const std::array sections{inspector::SectionModel{
            .key = UiKey{20}, .title = "TRANSFORM", .bodySurfaceHeight = 24, .rows = rows}};
        const inspector::Model model{
            .identity = {.name = "Entity", .typeLabel = "Scene Entity", .status = "Editable"},
            .sections = sections};
        support.inputGeneration = coordinator_.InspectorInputGeneration();
        DUCT_TRY_ASSIGN(auto drawn, DrawInspectorModel(runtime, support, model));
        DUCT_TRY(Dispatch(drawn.intents, drawn.owner));
        DUCT_TRY(coordinator_.EndFrame());
        return Result<inspector::DrawResult>::Ok(std::move(drawn));
    };
    ASSERT_TRUE(draw().IsOk());
    const auto click = [&](float x) {
        dgui::test::QueueMousePosition(x, 134);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(false);
        const auto result = draw();
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    };
    click(155);
    dgui::test::QueueText("42");
    ASSERT_TRUE(draw().IsOk());
    ASSERT_NE(world_->TryGetComponent<scene::Transform>(entity_)->rotation, before);
    dgui::test::QueueText("x");
    ASSERT_TRUE(draw().IsOk());
    click(220);
    dgui::test::QueueText("15");
    auto updated = draw();
    ASSERT_TRUE(updated.IsOk()) << FormatError(updated.GetError());
    dgui::test::QueueKey(ImGuiKey_Enter, true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueKey(ImGuiKey_Enter, false);
    ASSERT_TRUE(draw().IsOk());
    const auto& rotation = world_->TryGetComponent<scene::Transform>(entity_)->rotation;
    const auto expected = math::Quat::FromEuler(0, 15 * math::kPi / 180.0F, 0);
    EXPECT_NEAR(std::abs(math::Dot(rotation, expected)), 1.0F, 1e-5F);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(world_->TryGetComponent<scene::Transform>(entity_)->rotation, before);
}

} // namespace
TEST_F(InspectorInteractionFixture, FiniteVectorAxisCanChangeWithoutReplacingDamagedAxes) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    auto& position = world_->TryGetComponent<scene::Transform>(entity_)->position;
    position.y = std::numeric_limits<float>::quiet_NaN();
    const auto draw = [&] { return DrawPositionInspector(runtime, support); };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(155, 134);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(175, 134);
    auto updated = draw();
    ASSERT_TRUE(updated.IsOk()) << FormatError(updated.GetError());
    EXPECT_NEAR(position.x, 0.2F, 1e-6F);
    EXPECT_TRUE(std::isnan(position.y));
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(position.x, 0);
    EXPECT_TRUE(std::isnan(position.y));
}

enum class NonfiniteProperty { Position, Rotation, Color };

class SpotAngleRepairTest : public InspectorInteractionFixture,
                            public ::testing::WithParamInterface<bool> {};

TEST_P(SpotAngleRepairTest, DiskValuesStayInvalidUntilBothFieldsAreRepairedAndUndoRestoresWarning) {
    const auto radians = [](float degrees) { return math::DegreesToRadians(degrees); };
    const float invalidOuter =
        GetParam() ? std::numeric_limits<float>::quiet_NaN() : radians(-1.0F);
    ecs::World source;
    scene::World author(source);
    auto written = author.CreateEntityWithId(id_);
    ASSERT_TRUE(written.IsOk());
    ASSERT_TRUE(source
                    .AddComponent<scene::SpotLight>(
                        written.Unwrap(), scene::SpotLight{.intensity = 2.0F,
                                                           .innerHalfAngle = radians(100.0F),
                                                           .outerHalfAngle = invalidOuter})
                    .IsOk());
    auto bytes = serializer_->Save(author);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    auto temp = tests::TempDir::Create("spot-angle-repair");
    ASSERT_TRUE(temp.IsOk());
    const auto path = temp.Unwrap().Path() / "BadSpot.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(path, bytes.Unwrap()).IsOk());
    auto read = ReadBinaryFile(path, kMaxSceneFileBytes);
    ASSERT_TRUE(read.IsOk());
    ASSERT_TRUE(sceneWorld_->DestroyEntity(entity_).IsOk());
    auto loaded = serializer_->LoadForEditing(*sceneWorld_, read.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    entity_ = sceneWorld_->FindBySceneId(id_).value();
    ASSERT_TRUE(coordinator_.RequestSelection({.targets = {id_}}).IsOk());
    const auto* light = world_->TryGetComponent<scene::SpotLight>(entity_);
    ASSERT_NE(light, nullptr);
    EXPECT_FLOAT_EQ(light->innerHalfAngle, radians(100.0F));
    const auto checkBadOuter = [&] {
        if (GetParam())
            EXPECT_TRUE(std::isnan(light->outerHalfAngle));
        else
            EXPECT_FLOAT_EQ(light->outerHalfAngle, invalidOuter);
    };
    checkBadOuter();
    scene_renderer::RenderLightingSystem lighting(*world_);
    const auto check = [&](bool valid) {
        ASSERT_TRUE(Reproject().IsOk());
        const auto sections = projection_->Model().sections;
        const auto spot =
            std::ranges::find(sections, "Spot Light", &inspector::SectionModel::title);
        ASSERT_NE(spot, sections.end());
        EXPECT_EQ(spot->rows.size(), valid ? 9U : 10U);
        const auto* baked = std::get_if<inspector::BoolRowModel>(&spot->rows[6]);
        ASSERT_NE(baked, nullptr);
        EXPECT_EQ(baked->label, "Bake Direct Light");
        EXPECT_FALSE(baked->checked);
        if (!valid) {
            const auto* warning = std::get_if<inspector::TextRowModel>(&spot->rows.back());
            ASSERT_NE(warning, nullptr);
            EXPECT_TRUE(warning->warning);
            EXPECT_TRUE(warning->fullWidth);
            EXPECT_EQ(warning->value, "Light not rendered. Check Intensity, Range and angles.");
        }
        lighting.OnUpdate();
        const auto data = world_->GetSingleton<scene_renderer::RenderLightingData>();
        ASSERT_TRUE(data.IsOk());
        const auto& lights = data.Unwrap().get().localLights;
        EXPECT_EQ(lights ? lights->size() : 0U, valid ? 1U : 0U);
    };
    check(false);

    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const auto edit = [&](std::string_view label, std::string_view value) {
        const auto draw = [&]() -> Result<void> {
            coordinator_.BeginFrame();
            DUCT_TRY(Reproject());
            const auto sections = projection_->Model().sections;
            const auto spot =
                std::ranges::find(sections, "Spot Light", &inspector::SectionModel::title);
            std::vector<inspector::RowModel> rows;
            for (const auto& row : spot->rows) {
                if (std::visit([&](const auto& field) { return field.label == label; }, row) ||
                    (std::holds_alternative<inspector::TextRowModel>(row) &&
                     std::get<inspector::TextRowModel>(row).warning))
                    rows.push_back(row);
            }
            const std::array group{inspector::SectionModel{
                .key = spot->key, .title = spot->title, .bodySurfaceHeight = 80, .rows = rows}};
            const inspector::Model model{.identity = projection_->Model().identity,
                                         .sections = group};
            support.inputGeneration = coordinator_.InspectorInputGeneration();
            DUCT_TRY_ASSIGN(auto result, DrawInspectorModel(runtime, support, model));
            DUCT_TRY(Dispatch(result.intents, result.owner));
            return coordinator_.EndFrame();
        };
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueMousePosition(155, 134);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(false);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueText(value);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueKey(ImGuiKey_Enter, true);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueKey(ImGuiKey_Enter, false);
        ASSERT_TRUE(draw().IsOk());
    };
    edit("Inner Half Angle", "20");
    EXPECT_FLOAT_EQ(light->innerHalfAngle, radians(20.0F));
    checkBadOuter();
    check(false);
    edit("Outer Half Angle", "30");
    EXPECT_FLOAT_EQ(light->outerHalfAngle, radians(30.0F));
    check(true);
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 2U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(light->innerHalfAngle, radians(20.0F));
    checkBadOuter();
    check(false);
}

INSTANTIATE_TEST_SUITE_P(InvalidPairs, SpotAngleRepairTest, ::testing::Bool(),
                         [](const auto& info) {
                             return info.param ? "NaNOuter" : "OutOfDomainOnBothSides";
                         });

class InspectorNonfiniteTest : public InspectorInteractionFixture,
                               public ::testing::WithParamInterface<NonfiniteProperty> {};

TEST_P(InspectorNonfiniteTest, DisplaysWarningAndTextRepairCanBeUndone) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorDrawSupport support;
    ASSERT_TRUE(support.Initialize().IsOk());
    dgui::Runtime runtime;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    auto& transform = *world_->TryGetComponent<scene::Transform>(entity_);
    std::string_view label;
    if (GetParam() == NonfiniteProperty::Position) {
        transform.position.y = nan;
        label = "Position";
    } else if (GetParam() == NonfiniteProperty::Rotation) {
        transform.rotation.x = std::numeric_limits<float>::infinity();
        label = "Rotation";
    } else {
        ASSERT_TRUE(world_->AddComponent<scene::DirectionalLight>(entity_).IsOk());
        world_->TryGetComponent<scene::DirectionalLight>(entity_)->color = {nan, 1, 1};
        label = "Color";
    }
    const auto draw = [&]() -> Result<inspector::DrawResult> {
        coordinator_.BeginFrame();
        DUCT_TRY(Reproject());
        // Draw the actual projected property, then route its native UI intents to the real owner.
        const auto key = FindInspectorKey(projection_->Model(), label);
        std::vector<inspector::RowModel> rows;
        for (const auto& section : projection_->Model().sections)
            for (const auto& row : section.rows)
                if (std::visit([&](const auto& typed) { return typed.label == label; }, row))
                    rows.push_back(row);
        if (rows.size() != 1 || !key.IsValid())
            return Result<inspector::DrawResult>::Err(
                ErrorCode::InvalidState, "Missing projected property", ErrorSubsystem::Editor);
        const std::array sections{inspector::SectionModel{
            .key = UiKey{20}, .title = "Component", .bodySurfaceHeight = 24, .rows = rows}};
        const inspector::Model model{
            .identity = {.name = "Entity", .typeLabel = "Scene Entity", .status = "Editable"},
            .sections = sections};
        support.inputGeneration = coordinator_.InspectorInputGeneration();
        DUCT_TRY_ASSIGN(auto drawn, DrawInspectorModel(runtime, support, model));
        DUCT_TRY(Dispatch(drawn.intents, drawn.owner));
        DUCT_TRY(coordinator_.EndFrame());
        return Result<inspector::DrawResult>::Ok(std::move(drawn));
    };
    ASSERT_TRUE(draw().IsOk());
    const bool color = GetParam() == NonfiniteProperty::Color;
    const auto records = dgui::test::RecordWindowLabelDrawCommands(
        color ? "Invalid" : "NaN", support.fonts.body.sizePx, "inspector");
    EXPECT_EQ(records.size(), GetParam() == NonfiniteProperty::Rotation ? 3U : 1U);
    const auto warning = dgui::PackColor(
        support.theme.Current()->colors[static_cast<std::size_t>(ui_theme::ColorRole::Warning)]);
    for (const auto& record : records)
        EXPECT_EQ(record.textColor, warning);
    const auto click = [&](float x, float y) {
        dgui::test::QueueMousePosition(x, y);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(false);
        auto result = draw();
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    };
    if (color) {
        click(155, 134);
        const auto popup = dgui::test::OpenPopupRect();
        ASSERT_TRUE(popup.has_value());
        const auto origin = popup->min;
        EXPECT_EQ(support.colorPicker.original, (math::float3{0, 0, 0}));
        ASSERT_TRUE(draw().IsOk());
        click(origin.x + 220, origin.y + 99);
        dgui::test::QueueText("0.5");
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueKey(ImGuiKey_Enter, true);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueKey(ImGuiKey_Enter, false);
        ASSERT_TRUE(draw().IsOk());
        click(origin.x + 300, origin.y + 226);
        EXPECT_EQ(world_->TryGetComponent<scene::DirectionalLight>(entity_)->color,
                  (math::float3{0.5F, 0, 0}));
    } else {
        click(GetParam() == NonfiniteProperty::Position ? 220.0F : 155.0F, 134);
        dgui::test::QueueText("25");
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueKey(ImGuiKey_Enter, true);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueKey(ImGuiKey_Enter, false);
        ASSERT_TRUE(draw().IsOk());
        if (GetParam() == NonfiniteProperty::Position)
            EXPECT_EQ(transform.position, (math::float3{0, 25, 0}));
        else {
            const auto expected = math::Quat::FromEuler(25 * math::kPi / 180.0F, 0, 0);
            EXPECT_NEAR(std::abs(math::Dot(transform.rotation, expected)), 1.0F, 1e-5F);
        }
    }
    EXPECT_EQ(editContext_.commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    if (color)
        EXPECT_TRUE(std::isnan(world_->TryGetComponent<scene::DirectionalLight>(entity_)->color.x));
    else if (GetParam() == NonfiniteProperty::Position)
        EXPECT_TRUE(std::isnan(transform.position.y));
    else
        EXPECT_TRUE(std::isinf(transform.rotation.x));
}
INSTANTIATE_TEST_SUITE_P(Repair, InspectorNonfiniteTest,
                         ::testing::Values(NonfiniteProperty::Position, NonfiniteProperty::Rotation,
                                           NonfiniteProperty::Color));

} // namespace duct::editor
