---
id: weather
layer: 7
title: Weather
status: planned
group: world
cmake_targets: []
depends_on: [core, rendering-rhi, ecs, resource]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: Weather System — 天气系统

## 职责

提供动态天气模拟与渲染。管理天空大气、 volumetric 云层、降水（雨/雪/冰雹）、风场、闪电雷声、以及天气状态之间的平滑过渡。天气系统通过 ECS 组件驱动环境参数，与 Ocean（波浪高度）、Terrain（湿润度/积雪）、VFX（降水粒子）、Audio（环境音效）协作——但天气系统本身**不依赖**这些模块，它仅产出数据供它们消费。

核心设计理念：天气是**环境数据生产者**——它计算大气参数、风向量、降水强度等数据并写入 ECS 单例组件，其他系统读取这些数据来调整各自的行为。

## 依赖

- `04-ecs.md` — WeatherState 单例组件、WeatherSystem
- `02-core-foundation.md` — Math（噪声函数、曲线插值）、CVar（天气调试开关）
- `03a-rendering-rhi.md` — 天空/云渲染通过 Frame Graph Pass 集成
- `06-resource.md` — WeatherProfile 的资产句柄、加载、热重载和版本管理由 Resource System 提供；`duct_weather` 只依赖 Resource 的公开资产 API，不被 Resource 反向依赖

**不依赖**：Ocean、Terrain、VFX、Audio（天气仅产出数据，这些模块消费数据，依赖方向正确——L7 同层通过 ECS 组件解耦）。

## 核心设计原则

| 原则 | 说明 |
|------|------|
| **数据驱动** | 天气是纯数据——大气参数、风向量、降水强度。渲染和模拟分离 |
| **平滑过渡** | 所有天气参数通过曲线插值过渡，无突变。过渡时间可配置（默认 30s） |
| **确定性 + 种子** | 天气变化基于随机种子，相同种子产生相同的天气序列（用于录像回放） |
| **体积渲染可选** | 云层支持 volumetric（高端 GPU）和 2D Billboard（低端回退）两条路径 |
| **帧预算可控** | 体积云使用半分辨率 + TAA 重建，固定 GPU 预算（< 2ms @ 1080p） |

---

## 模块划分

### 1. WeatherState Component（ECS 单例）

全局唯一的 ECS 单例组件，存储当前帧的完整天气参数。所有消费模块通过 `registry.ctx().get<WeatherState>()` 只读访问。

```
Component WeatherState (Singleton):
  // 基础大气参数
  sunDirection: float3              // 太阳方向（归一化）
  sunIntensity: float               // 太阳强度 [0, 1]
  sunColor: float3                  // 太阳颜色（RGB，HDR）
  ambientLightColor: float3         // 环境光颜色
  skyTint: float3                   // 天空色调
  exposure: float                   // 自动曝光补偿（EV）

  // 云层
  cloudCoverage: float              // 云量 [0, 1]（0=晴空, 1=阴天）
  cloudAltitude: float2             // 云底高度、云顶高度（米）
  cloudDensity: float               // 云密度 [0, 1]
  cloudScattering: float3           // 云散射颜色
  cloudShadowIntensity: float       // 云在地面的阴影强度 [0, 1]

  // 风
  windDirection: float3             // 主导风向（归一化）
  windSpeed: float                  // 风速（m/s）
  windGustiness: float              // 阵风强度 [0, 1]
  windTurbulence: float             // 湍流系数 [0, 1]

  // 降水
  precipitationType: PrecipitationType  // None / Rain / Snow / Hail
  precipitationIntensity: float     // 降水强度 [0, 1]
  precipitationDropSize: float      // 雨滴/雪花大小（mm，影响下落速度与外观）

  // 雷暴
  lightningFrequency: float         // 闪电频率（次/分钟，0 = 无闪电）
  lightningIntensity: float         // 闪电亮度 [0, 1]

  // 雾
  fogDensity: float                 // 雾密度 [0, 1]
  fogColor: float3                  // 雾颜色（RGB）
  fogStartDistance: float           // 雾起始距离（米）
  fogMaxDistance: float             // 雾最大距离（米）

  // 地面响应（由 Terrain 系统读取，天气不直接修改）
  groundWetness: float              // 地面湿润度 [0, 1]（由降水累积）
  groundSnowCoverage: float         // 积雪覆盖 [0, 1]（由降雪累积）

  // 时间
  timeOfDay: float                  // 当日时间 [0, 24)（小时）
  dayProgress: float                // 当日进度 [0, 1]

enum PrecipitationType:
  None                              // 无降水
  Rain                              // 雨
  Snow                              // 雪
  Hail                              // 冰雹
  Drizzle                           // 毛毛雨
```

### 2. WeatherProfile Asset（天气配置文件）

定义一种天气类型的完整参数集合，作为 Resource 资产。多个 WeatherProfile 之间通过 WeatherSystem 进行平滑过渡。

```
struct WeatherProfileDesc:
  // 标识
  name: string                      // "Clear", "Overcast", "Thunderstorm", "Blizzard"
  category: WeatherCategory         // 天气类别

  // 大气
  sunIntensity: float = 1.0
  sunColor: float3 = (1.0, 0.95, 0.85)
  ambientLightColor: float3 = (0.3, 0.35, 0.5)
  skyTint: float3 = (0.5, 0.7, 1.0)
  exposure: float = 0.0

  // 云层
  cloudCoverage: float = 0.3
  cloudAltitude: float2 = (1500.0, 4000.0)
  cloudDensity: float = 0.5
  cloudScattering: float3 = (1.0, 1.0, 1.0)
  cloudShadowIntensity: float = 0.3

  // 风
  windDirection: float3 = (1.0, 0.0, 0.0)
  windSpeed: float = 5.0
  windGustiness: float = 0.2
  windTurbulence: float = 0.1

  // 降水
  precipitationType: PrecipitationType = PrecipitationType::None
  precipitationIntensity: float = 0.0
  precipitationDropSize: float = 1.0

  // 雷暴
  lightningFrequency: float = 0.0
  lightningIntensity: float = 1.0

  // 雾
  fogDensity: float = 0.0
  fogColor: float3 = (0.7, 0.75, 0.8)
  fogStartDistance: float = 100.0
  fogMaxDistance: float = 5000.0

enum WeatherCategory:
  Clear                             // 晴天 / 少云
  Cloudy                            // 多云 / 阴天
  Rain                              // 雨天
  Storm                             // 暴风雨（雷暴）
  Snow                              // 雪天
  Fog                               // 雾天
  Custom                            // 自定义
```

### 3. WeatherSystem（ECS System）

每帧执行的 System，负责：
1. 从当前 WeatherProfile 向目标 WeatherProfile 插值过渡
2. 基于时间推进天气变化（风场演化、云层漂移）
3. 写入 WeatherState 单例组件
4. 处理天气事件（闪电触发、降水开始/结束）

```
SYSTEM_DECL(WeatherSystem)
    .Stage(Stages::PreUpdate)        // 在其他系统读取天气数据之前执行
    .Writes<WeatherState>()          // 唯一写入者
    .Reads<Time>()                   // 读取时间

WeatherSystem 内部逻辑:
  1. transitionTimer += dt
  2. 若 transitionTimer < transitionDuration:
       t = transitionTimer / transitionDuration
       t = EaseInOutCubic(t)         // 平滑曲线
       WeatherState = Lerp(fromProfile, toProfile, t)
  3. 否则:
       WeatherState = toProfile
  4. 风场演化:
       windDirection = RotateTowards(windDirection, targetWindDir, dt * 0.1)
       windGustiness += Perlin3D(time * 0.5, 0, 0) * dt
  5. 闪电:
       若 lightningFrequency > 0 且 Random() < lightningFrequency * dt / 60:
         触发 LightningEvent（写入瞬态组件）
  6. 地面累积:
       若 precipitationType == Rain:
         groundWetness = min(1.0, groundWetness + precipitationIntensity * dt * 0.1)
         若 groundWetness > 0.8: groundWetness 停滞（地表饱和）
       否则:
         groundWetness = max(0.0, groundWetness - dt * 0.02)  // 自然干燥

       若 precipitationType == Snow:
         groundSnowCoverage = min(1.0, groundSnowCoverage + precipitationIntensity * dt * 0.05)
         // 温度高于 0°C 时积雪融化
         若 temperature > 0.0:
           groundSnowCoverage = max(0.0, groundSnowCoverage - dt * 0.1)
       否则:
         groundSnowCoverage = max(0.0, groundSnowCoverage - dt * 0.01)
```

### 4. Sky & Atmosphere Rendering（天空渲染）

#### 4.1 天空模型

采用 **Precomputed Atmospheric Scattering**（Bruneton 模型或 Hillaire 改进版）：

- **Rayleigh Scattering**：短波长散射（蓝色天空）
- **Mie Scattering**：大粒子散射（日落橙色、雾）
- **Ozone Absorption**：臭氧层吸收

预计算 LUT：
- **Transmittance LUT**：32×64 (viewZenith × altitude)，RGBA16F
- **Sky-View LUT**：192×108 (viewZenith × viewAzimuth)，RGBA16F
- **Aerial Perspective LUT**：32×32×32 (viewZenith × viewAzimuth × distance)，RGBA16F

#### 4.2 天空渲染 Pass

Frame Graph Pass：`SkyPass`
- 输入：WeatherState 单例（sunDirection, sunIntensity, skyTint, fog）
- 输出：HDR Sky Color → SceneColor
- 集成方式：在 GBuffer Pass 之后、Transparent Pass 之前
- 开销：< 0.3ms @ 1080p（仅 LUT 查找 + 简单计算）

### 5. Cloud Rendering（云渲染）

#### 5.1 体积云（Tier 1 — 高端 GPU）

基于 **Froxel Volumetric Raymarching**：

```
VolumetricCloudPass:
  输入:
    - WeatherState.cloudCoverage, .cloudAltitude, .cloudDensity
    - WeatherState.windDirection（云层漂移偏移）
    - Depth Buffer（用于 Early Out）

  参数:
    - 分辨率: 半分辨率（960×540 @ 1080p）+ TAA 重建
    - 步进: 64-128 steps, 自适应步长
    - 噪声: Blue Noise dithering（消除步进伪影）
    - 光照: Beer's Law（吸收）+ Henyey-Greenstein（散射相位函数）

  输出:
    - Cloud Transmittance + Cloud Scattering → 合成到 SceneColor

  GPU 预算: < 2ms @ 1080p (RTX 2060)
```

#### 5.2 Billboard 云（Tier 0 — 低端回退）

```
BillboardCloudPass:
  - 使用静态 Cloud Billboard 纹理图集
  - 根据 WeatherState.cloudCoverage 混合多个云层
  - 根据 windDirection 偏移 UV
  - 输出: Cloud Color → 直接混合到 SceneColor
  GPU 预算: < 0.2ms
```

### 6. 降水渲染

降水粒子由 **VFX 模块**（`vfx-particles.md`）的 GPU Particle System 渲染，天气系统仅提供参数：

```
天气 → VFX 数据流:
  WeatherSystem 写入 WeatherState 单例
    → VFXPrecipitationSystem 读取 WeatherState
      → 创建/更新 RainEmitter / SnowEmitter（ParticleEmitter Component）
        → VFX GPU Compute Pass 模拟 + 渲染粒子
```

**降水粒子参数**：
- 雨：粒子数 = `precipitationIntensity * 50000`，速度 = `dropSize * 9.8m/s`（终端速度），拉伸 Billboard
- 雪：粒子数 = `precipitationIntensity * 20000`，速度 = `dropSize * 1.5m/s`，旋转 + 飘动噪声
- 冰雹：粒子数 = `precipitationIntensity * 5000`，速度 = `dropSize * 20m/s`，Mesh 粒子（小 icosphere）

### 7. 风场系统

风场是 3D 向量场，影响粒子运动、植被动画、海洋波浪、音频传播。

```
风场计算:
  baseWind = windDirection * windSpeed
  gustWind = baseWind * (1.0 + sin(time * gustFrequency) * windGustiness)
  turbulenceWind = CurlNoise3D(worldPosition * turbulenceScale) * windTurbulence
  finalWind = gustWind + turbulenceWind

查询接口:
  WeatherSystem::GetWindAt(worldPosition: float3) → float3
  WeatherSystem::GetWindGustAt(worldPosition: float3, time: float) → float3
```

**消费方**：
- **Ocean**：风速 → Tessendorf 波高、泡沫强度、白帽
- **Terrain**：风蚀、植被 LOD 摆动
- **VFX**：降水粒子水平漂移、落叶/沙尘
- **Audio**：风声强度、风声方向性

### 8. 天气过渡与调度

#### 8.1 天气过渡

```
WeatherSystem::TransitionTo(targetProfile: WeatherProfileHandle, duration: float):
  1. fromProfile = currentProfile（当前完全应用的 profile）
  2. toProfile = targetProfile
  3. transitionDuration = duration（默认 30s，极端天气 60s）
  4. transitionTimer = 0.0

过渡曲线: EaseInOutCubic
  - 开始缓慢（避免突变）
  - 中间快速（大部分参数在此阶段切换）
  - 结束缓慢（精细调整到目标值）
```

#### 8.2 天气调度（Weather Scheduler）

支持三种调度模式：

| 模式 | 说明 | 适用场景 |
|------|------|---------|
| **Fixed** | 固定单一天气，不变化 | 竞技游戏、测试场景 |
| **Sequenced** | 按预设时间线顺序切换天气 | 线性关卡、过场动画 |
| **Procedural** | 基于规则 + 概率的天气生成 | 开放世界、生存游戏 |

```
Procedural 调度规则（示例）:
  当前 = Clear:
    → 70% 保持 Clear（持续 2-8 小时）
    → 20% 过渡为 Cloudy（持续 1-4 小时）
    → 8% 过渡为 Rain（持续 0.5-2 小时）
    → 2% 过渡为 Storm（持续 0.5-1 小时）

  当前 = Rain:
    → 50% 保持 Rain（持续 0.5-2 小时）
    → 30% 过渡为 Cloudy（持续 1-3 小时）
    → 15% 过渡为 Storm（持续 0.5-1 小时）
    → 5% 过渡为 Clear（持续 2-6 小时）

  温度影响:
    temperature < 0°C → Rain 替换为 Snow

  所有概率受 CVar 控制，支持运行时调整
```

### 9. 天空/天气数据流

```
WeatherProfile Asset (Resource L4)
  ↓ 加载
WeatherSystem (L7 system scheduled by ECS)
  ↓ 写入
WeatherState (Singleton Component)
  ↓ 只读消费
  ├── SkyPass (RHI L2a) → HDR Sky → SceneColor
  ├── VolumetricCloudPass (RHI L2a) → Cloud → SceneColor
  ├── Ocean System (L7) → 波高、泡沫、反射颜色
  ├── Terrain System (L7) → 湿润度、积雪、植被风动
  ├── VFX System (L5) → 降水粒子、闪电
  └── Audio System (L7) → 环境风声、雨声、雷声
```

---

## 接口

```cpp
namespace duct::weather {

// ═══════════════════════════════════════════
// 天气系统生命周期
// ═══════════════════════════════════════════

class WeatherSystem {
public:
    // 初始化（注册 ECS System、加载默认 WeatherProfile）
    static auto Init(ecs::World& world) -> Result<WeatherSystem>;

    // 每帧更新（由 ECS System DAG 自动调度，Stage::PreUpdate）
    // 外部通常不需要手动调用
    void Update(float dt);

    // ═══════════════════════════════════════════
    // 天气控制 API
    // ═══════════════════════════════════════════

    // 立即切换到指定天气（无过渡）
    auto SetWeather(ResourceHandle<WeatherProfile> profile) -> void;

    // 平滑过渡到指定天气
    auto TransitionToWeather(ResourceHandle<WeatherProfile> profile,
                             float durationSeconds = 30.0f) -> void;

    // 获取当前目标天气
    auto GetTargetWeather() -> ResourceHandle<WeatherProfile>;

    // 获取当前过渡进度 [0, 1]（0=未开始, 1=完成）
    auto GetTransitionProgress() -> float;

    // 设置天气调度模式
    auto SetSchedulerMode(WeatherSchedulerMode mode) -> void;
    // 设置程序化调度的随机种子
    auto SetSchedulerSeed(uint32_t seed) -> void;

    // ═══════════════════════════════════════════
    // 风场查询
    // ═══════════════════════════════════════════

    // 获取指定世界位置的风向量（含湍流和阵风）
    auto GetWindAt(const float3& worldPosition) -> float3;

    // 获取指定世界位置和时间偏移的阵风向量
    auto GetWindGustAt(const float3& worldPosition, float time) -> float3;

    // ═══════════════════════════════════════════
    // 天空参数查询（供调试/编辑器使用）
    // ═══════════════════════════════════════════

    // 获取当前帧的天气状态（只读）
    auto GetWeatherState() -> const WeatherState&;

    // 根据阳光方向计算太阳颜色（考虑大气散射）
    auto EvaluateSunColor(const float3& sunDir) -> float3;

    // 计算指定方向的大气透射率（用于 Aerial Perspective）
    auto EvaluateAtmosphereTransmittance(const float3& viewDir,
                                          float distance) -> float3;
};

// ═══════════════════════════════════════════
// 天气调度器类型
// ═══════════════════════════════════════════

enum class WeatherSchedulerMode : uint8_t {
    Fixed,        // 固定天气
    Sequenced,    // 预设序列
    Procedural,   // 程序化生成
};

// ═══════════════════════════════════════════
// 天气事件（ECS 瞬态组件，一帧后自动清除）
// ═══════════════════════════════════════════

struct LightningEvent {
    float3 position;        // 闪电击中位置（世界坐标）
    float intensity;        // 亮度 [0, 1]
    float duration;         // 持续时间（秒，通常 0.1-0.3）
};

struct PrecipitationEvent {
    PrecipitationType oldType;
    PrecipitationType newType;
    float transitionProgress;  // [0, 1]
};

} // namespace duct::weather
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| **天气是纯数据生产者** | 天气系统写入 WeatherState，不直接控制渲染/音频/VFX。避免 Weather 反向调用消费者模块；消费方通过 ECS 单例组件或上层调度传入的环境参数解耦 |
| **ECS 单例存储天气状态** | WeatherState 作为 Singleton Component，消费方通过 `ctx().get<WeatherState>()` 零开销访问，无需遍历 Query |
| **WeatherProfile 作为 Resource 资产** | 可版本管理、热重载、编辑器可视化编辑。艺术家可创建天气预设库 |
| **体积云 + Billboard 双路径** | 高端 GPU 享受 volumetric 视觉效果，低端/CI 有功能回退。与 gpu-feature-profile.md 的 Tier 体系一致 |
| **Bruneton 预计算大气散射** | 物理正确、性能可预测（固定 LUT 开销）。比实时积分快 100× |
| **天气过渡用 EaseInOutCubic** | 避免线性过渡的"机械感"，开始和结束平缓，中间快速切换——符合自然天气变化感知 |
| **风场用 Curl Noise** | 无散度向量场，物理上合理（质量守恒）。比纯 Perlin 更自然，适合粒子/植被运动 |
| **程序化天气基于马尔可夫链** | 简单、可控、可重现（基于种子）。比复杂的物理气象模型更适合游戏 |
| **地面响应作为派生数据** | groundWetness/groundSnowCoverage 由天气系统累积计算，Terrain 只读取。避免循环依赖 |
| **不实现完整季节系统（Phase 0-6）** | 季节涉及植被资产变体、水体冰冻/解冻、动物行为——范围过大。天气系统预留 season 字段，Phase 7+ 扩展 |

---

## 被依赖 / 消费者

以下条目表示读取天气数据或通过上层调度接收天气参数的集成点，不等同于所有模块都直接链接 `duct_weather`。低层模块不得为了读取 WeatherState 反向依赖 L7 Weather；需要跨层共享的数据应下沉到 ECS/Scene/Resource 等更低层公共类型。

- `03c-rendering-scene.md` — SkyPass、VolumetricCloudPass 通过 Frame Graph 集成，接收天气/大气参数
- `vfx-particles.md` — 降水粒子系统读取 WeatherState 确定粒子类型/强度/风
- `18-ocean.md` — 风速 → Tessendorf 波高参数、泡沫强度；天空颜色 → 海水反射
- `17-terrain.md` — 地面湿润度 → 材质湿润效果；积雪覆盖 → 雪地渲染；风 → 植被动画
- `09-audio.md` — 风声强度/方向性、雨声/雷声触发、环境氛围
- `11-editor.md` — Weather Editor 面板（天气预设编辑、实时预览、时间滑块）
- `24-camera.md` — 天空曝光影响相机自动曝光（EV 补偿）
- `16-post-processing.md` — 雾密度/颜色 → 大气透视后处理；闪电强度 → Bloom 阈值
- `10-scripting.md` — Lua API：`Weather.TransitionTo("Storm", 10.0)`, `Weather.GetWindAt(pos)` 等
