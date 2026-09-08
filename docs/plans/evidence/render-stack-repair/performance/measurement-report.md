# CPU 分配与阶段时间测量

已完成原父版本与最终版对照，也保留新 Scene/View 架构在 FIX-5 优化前后的独立对照。原始数据共 264 行，见 measurements.json 与对应日志。

同一台机器、MSVC Debug、相同 preview mesh/material、同相机/候选数、2 个 job worker；每种场景预热 5 帧、记录 20 帧。最终四轮测量没有与其他构建或测试并行。父版本 engine 的 945 个文件与 edde63b8 的 git archive 全部一致。

## 最终无插桩时间（毫秒/帧）

|候选数|场景|父版本 Tick|最终 Capture|最终 Mock GPU prepare|最终两个受测阶段合计|
|---:|---|---:|---:|---:|---:|
|0|static|0.097|0.048|0.038|0.086|
|0|moving|0.097|0.047|0.032|0.079|
|0|invisible|0.097|0.047|0.032|0.079|
|0|remove_add|0.097|0.047|0.032|0.078|
|100|static|3.358|1.787|1.075|2.862|
|100|moving|3.808|1.860|1.136|2.996|
|100|invisible|0.976|0.797|0.055|0.852|
|100|remove_add|3.806|1.736|1.142|2.878|
|10000|static|312.010|135.061|99.339|234.400|
|10000|moving|312.170|132.482|98.896|231.378|
|10000|invisible|76.058|65.912|0.079|65.991|
|10000|remove_add|311.305|133.586|97.897|231.483|

父版本 Tick 包含 CPU 提取与 Mock GPU 准备；最终版按两个入口分别计时。Begin/End/Invalidate、独立剔除测量所需 candidate 构造不在受测区间内，因此上表不是完整帧成本，也不是 FPS 结论。Capture 已包含剔除，不能再加独立 culling 时间。

## 分配结果

新架构 FIX-5 前后，10,000/static Capture 的 allocations 从 10166 降至 49，bytes 从 28,255,358 降至 181,127；独立 culling 从 10019 降至 9 次、833,189 降至 180,431 bytes。最终测量再次得到 Capture 49 次、独立 culling 9 次。

同输入父版本 combined Tick 为 131 次、3,738,855 bytes；最终 Capture 为 49 次、181,127 bytes，Mock prepare 为 46 次、2,561,071 bytes。两套入口的分配范围不同于完整帧，未计外部辅助容器、Begin/End，不能直接将其包装为完整帧节省比例。

Windows 采用 Debug CRT normal/client allocation hook，包含 malloc。关闭插桩的 allocation 字段在 JSON 中为 null，日志的 0 不代表零分配。peak_live_bytes 包括已经存活的 CRT 块和探针辅助容器；父版本 Tick peak 20,920,764 bytes，最终 Mock prepare peak 23,809,454 bytes，不能据此断言整个引擎内存预算升降。

## 限制与保留风险

- 独立 culling 的父版本路径包含 ECS bounds/visibility 读写；最终版从预组装 candidate 开始，不能只对这两列算加速比。
- 小场景 job 调度抖动明显，20 帧样本不足以建立延迟分位数或性能预算。
- 未执行 Release 性能预算或真实 GPU 时间/FPS 基准；本批没有设定这些预算，不宣称已满足。
- 本次有限优化消除了逐实体 map 节点与可复用 batch/candidate storage 的重建；没有恢复 ECS 临时 RenderVisibility。冻结帧生命周期另由单测验证，四张产品图仍与 RA-0 字节相同。
