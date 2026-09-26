# Duct Modeling HTML · R2 修改与回归记录

## 交付

- 主文件：`duct_modeling_r2.html`，单文件，内嵌 CSS / JavaScript / SVG / 标志图像。没有 CDN、字体文件或网络运行依赖。
- 基础：本次用户上传的 Duct Editor 实际截图，以及上一轮三列建模工具箱参考图。
- 本次只修改 HTML 原型；没有写入 GitHub，没有修改引擎或已锁定的设计文档。
- HTML SHA-256：`e23ea477ab79d6f4a66277992c82716887d0e1b26f1efe85a85c10a2e4e7870f`。

## 布局与图标

顶部主菜单、工作区标签、模式栏分层保留；左侧单列变换轨 + 建模面板；右侧 Hierarchy / Inspector 上下同时可见；底部 Asset Browser / Output Log / Console 横跨左栏和视口，不侵入右侧检查器。

建模动词采用三列紧凑平铺。参数固定在工具箱底部，只有工具列表滚动。底部资源区与右侧面板分隔支持拖动；空间不足时采用局部滚动，不挤出隐藏的操作按钮。

几何图标重画为灰白线框，删除原版图标的橙色 accent 路径。选中状态通过按钮细边框、克制的背景变化表达，图标自身仍是灰白色。基础 Select / Move / Rotate / Scale 的形状取自仓库现有 SVG；原有截图标志保留。场景选中边、Scene 活动标签和 Apply 主动作仍允许使用橙色。

仓库 SVG 基线：`Xanaxic/Duct-Engine @ bb48102e42b6cf6cdee7504a2d88072a05eb2ac4`。

实际读取的基础图标：

- `resources/source/design/icons/20/icon-editor-select-20-filled.svg`
- `resources/source/design/icons/20/icon-editor-move-20-filled.svg`
- `resources/source/design/icons/20/icon-editor-rotate-20-filled.svg`
- `resources/source/design/icons/20/icon-editor-scale-20-filled.svg`

## 复现后修复的问题

| 问题 | 旧版复现 | R2 复测 |
|---|---|---|
| 零距离挤出 | 盒体单面距离 0 生成 4 个零面积侧面 | 几何保持不变，零面积面 0 |
| 多条环切靠近边界 | 6 条环切、offset 0.44 出现 8 个零面积面 | 保持切线顺序与正间距，零面积面 0；另测 30 组 count/offset 组合 |
| 内插实际距离错误 | 输入 0.16 m，方形面的实际垂直边距约 0.113137 m | 实际边距约 0.160000 m；支持平面凸多边形，其他情况禁用提示 |
| 无变化操作串接历史 | 未改变 Bevel 仍指向上一条 Earlier Move 的历史 | 无变化不借用上一条历史；后续调整建立自己的记录 |
| 参数被鼠标覆盖 | 输入 Width 0.12，下一次鼠标事件改回 0.08 | 输入值保持 0.12，重置拖动基准 |
| 空选区意外编辑 | 没有选面也可挤出，代码回退到最后一个面 | 空选区禁止开始，faceScope 不再猜测选面 |

其他处理：输入框 Escape 取消预览；Tab 跳过禁用的 Profile 字段；组件选择域随历史恢复；撤销到保存状态时清除 dirty；非 X-Ray 拾取和框选检查遮挡；边/点拾取增加像素距离阈值；Linked 不再直接选择所有不相连壳体；多物体缩放使用共用中心；Modeling 全选组件修改源网格而不是偷偷变更对象变换；圆柱直径统一控制两个水平轴；过小墙体禁用 Opening；资源区拖动后仍能正确折叠。

## 测试范围

本次结果：**74 / 74 项自动化检查通过**。两组运行的未捕获页面异常均为 0。

环境为 Linux headless Chromium，Playwright 控制真实 DOM、键盘、鼠标、文件输入与导出，并直接执行几何函数和状态机断言。使用 SwiftShader；另强制关闭 WebGL 验证 Canvas 2D 回退。不是在实际 Duct C++ 编辑器中运行。

桌面视口覆盖 1920×1040、1366×768、1080×900；另外覆盖 1440×900、DPR 2。检查布局溢出、参数面板边界、资源区分隔拖动、固定参数区、SVG 引用、数字输入、焦点归属、历史、遮挡、几何退化、JSON 导出与导入。载入未产生 HTTP(S) 网络请求。

环境的浏览器策略阻止了 file:// 导航，因此自动化将**同一 HTML 文件字节**通过 Playwright set_content 载入；没有把该环境中的本地文件双击运行或 Windows / macOS / Firefox / Safari 兼容性写成已验证。交付文件本身不需要服务器或安装包。

## 保留的原型边界

这不是生产建模内核，也不声称所有操作都符合 D51 的完整拓扑不变量。没有完整流形验证、碰撞、资产 cook、网格自动修复或性能预算检查。

Hollow / Clip / Spin / Bridge / Sew / Merge / Dissolve 等未实现工具仍保留位置、禁用并提示。Bevel 仅普通盒体全边演示，Profile 不可编辑。Extrude / Inset 是单面或逐面演示，不是多个相邻面的完整区域算法。Opening 是组合原型表面，不是通用布尔。Loop / Ring 是有限四边拓扑演示。

自由变换拖动采用屏幕平面移动、共用中心缩放与世界 Z 旋转演示。轴图形是方向提示，不是独立轴手柄。World / Local 用于挤出轴约束。材质当前按对象分配，未实现逐面材质槽。Mesh Health 只提示未验证状态。Player 尺度是先前提案值，未改成引擎默认值，未做角色碰撞测试。

## 自动化检查明细

| 检查项 | 结果 |
|---|---|
| `zero_extrude_no_degenerate_faces` | PASS |
| `zero_extrude_unchanged` | PASS |
| `loopcut_all_offsets_6_counts` | PASS |
| `inset_perpendicular_distance_0.16` | PASS |
| `inset_distance_rectangular_face` | PASS |
| `zero_inset_unchanged` | PASS |
| `inset_clamp_valid_geometry` | PASS |
| `empty_selection_extrude_rejected` | PASS |
| `empty_selection_inset_rejected` | PASS |
| `empty_selection_does_not_fallback` | PASS |
| `preview_cancel_snapshot_restored` | PASS |
| `commit_is_one_history_step` | PASS |
| `last_operation_amends_same_step` | PASS |
| `undo_redo_exact_round_trip` | PASS |
| `no_op_history_not_earlier_entry` | PASS |
| `no_op_amend_does_not_corrupt_earlier_entry` | PASS |
| `numeric_mouse_anchor_preserved` | PASS |
| `bevel_width_matches_clamped_geometry` | PASS |
| `cylinder_diameter_both_axes` | PASS |
| `linked_keeps_disconnected_shell_unselected` | PASS |
| `inverse_transform_round_trip` | PASS |
| `modeling_all_components_changes_source_not_object_transform` | PASS |
| `multiobject_scale_uses_common_center` | PASS |
| `undo_restores_component_domain` | PASS |
| `dirty_matches_saved_geometry_after_undo` | PASS |
| `F_Tab_Focus_independent` | PASS |
| `snapshot_round_trip_with_light` | PASS |
| `malformed_snapshot_rejected_atomically` | PASS |
| `all_enabled_primitive_factories_finite` | PASS |
| `zero_height_block_single_face` | PASS |
| `native_shell_panels_simultaneously_visible` | PASS |
| `asset_dock_spans_left_and_viewport` | PASS |
| `no_duplicate_dom_ids` | PASS |
| `all_svg_references_resolve` | PASS |
| `tool_icons_do_not_embed_orange` | PASS |
| `escape_inside_numeric_field_cancels` | PASS |
| `field_enter_then_enter_commits` | PASS |
| `redo_shortcut_after_toolbar_undo` | PASS |
| `E_still_rotate` | PASS |
| `R_still_scale` | PASS |
| `Tab_during_operation_does_not_change_mode` | PASS |
| `Tab_skips_disabled_profile` | PASS |
| `search_field_owns_ctrl_a` | PASS |
| `Ctrl_A_excludes_hidden_objects` | PASS |
| `typed_block_dimensions_commit` | PASS |
| `cancel_button_restores_creation` | PASS |
| `last_operation_real_input_amends_history` | PASS |
| `player_menu_opens` | PASS |
| `player_menu_escape_restores_view_focus` | PASS |
| `materials_shortcut_opens_native_dock` | PASS |
| `asset_filter_changes_results` | PASS |
| `icon_review_has_all_tools` | PASS |
| `asset_dock_drag_resize` | PASS |
| `asset_dock_collapse` | PASS |
| `layout_no_document_overflow_1920x1040` | PASS |
| `operation_panel_inside_viewport_1920x1040` | PASS |
| `layout_no_document_overflow_1366x768` | PASS |
| `operation_panel_inside_viewport_1366x768` | PASS |
| `layout_no_document_overflow_1080x900` | PASS |
| `operation_panel_inside_viewport_1080x900` | PASS |
| `uncaught_page_errors` | PASS |
| `self_contained_zero_network_requests` | PASS |
| `snapshot_download_valid_json` | PASS |
| `snapshot_file_input_restores_objects` | PASS |
| `asset_folder_double_click` | PASS |
| `opening_too_small_wall_rejected` | PASS |
| `vertex_pick_rejects_face_center` | PASS |
| `edge_pick_rejects_face_center` | PASS |
| `back_vertices_occluded_without_xray` | PASS |
| `last_operation_fixed_during_palette_scroll` | PASS |
| `DPR2_canvas_resolution_matches_css` | PASS |
| `canvas_2d_fallback_initialized` | PASS |
| `canvas_2d_fallback_edit_cancel` | PASS |
| `supplementary_page_errors` | PASS |