---
id: audio
layer: 7
title: Audio
status: planned
group: runtime
cmake_targets: []
depends_on: [ecs, resource, scene]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: Audio

## 职责

提供 3D 空间音频、音效播放和背景音乐流式播放。轻量化设计——不追求音频中间件级别的复杂度，满足通用 3D 游戏需求。

核心能力：
- **3D 空间化**：HRTF / Panning 双模式，距离衰减、多普勒效应、声源扩散角
- **DSP 效果链**：基于 Audio Bus 架构的插入式效果器（滤波器、混响、延迟、合唱、失真、压缩器）
- **混音器层级**：Master → SFX/Music/Voice → 子总线，独立音量/静音/独奏，RMS/Peak 计量
- **音频遮挡**：射线检测驱动的声学遮挡与阻碍，自动 muffling
- **混响区域**：Box/Sphere 空间混响体，Listener 进入时平滑过渡混响参数
- **优先级与 Voice 管理**：四级优先级系统，距离自适应，Voice 窃取与淡出
- **流式架构**：双缓冲环形缓冲区，独立解码线程，VFS 集成，Seek 支持
- **资产管线**：多格式导入 → Cook 编码 → Bundle 打包，运行时最优格式
- **调试工具**：控制台命令、Debug Draw、性能分析器

## 依赖

- `04-ecs.md` — AudioSource Component、AudioListener Component
- `06-resource.md` — 音频资源加载
- `05-scene-world.md` — 空间音频依赖 Transform（位置/朝向）

---

## 后端选择

**miniaudio**（单一头文件、MIT、跨平台、支持 3D 空间化）。

备选：SoLoud（功能更丰富但重量）。当前阶段 miniaudio 足够。

### miniaudio 能力映射

| miniaudio 特性 | Duct Audio 使用方式 |
|---------------|-------------------|
| `ma_engine` | AudioManager 底层引擎实例 |
| `ma_sound` | AudioSource 播放实例 — 每个 Playing 状态的 AudioSource 对应一个 `ma_sound` |
| `ma_spatializer` | 3D 空间化 — miniaudio 内置 HRTF / Panning 双模式 |
| `ma_engine_listener` | AudioListener — 每帧同步 Camera Transform |
| `ma_data_source` | 流式解码 — 自定义 VFS-backed data source 实现 |
| `ma_decoder` | 文件解码 — WAV/OGG/MP3/FLAC 支持 |
| `ma_device` | 平台音频输出设备 — 通过 miniaudio 自动选择 WASAPI/PulseAudio/ALSA/CoreAudio |
| `ma_node_graph` | DSP 效果链 — 在 Audio Bus 上插入效果节点 |

---

## Component 定义

### AudioListener

```
Component AudioListener (Singleton — 通常挂 Camera Entity):
  volume: float (0-1)
  hrtfEnabled: bool (默认 true)
  occlusionEnabled: bool (默认 true)
```

每帧从 Camera Entity 的位置/朝向推导 Listener 姿态。

**Listener 姿态推导**：

```
ListenerPose:
  position: float3          // 来自 Transform.worldPosition
  forward: float3           // 来自 Transform 前向（Camera forward）
  up: float3                // 来自 Transform 上向（Camera up）
  velocity: float3          // 帧间位置差 / deltaTime（多普勒效应用）

推导时机: UpdateAudio System 第一步
```

### AudioSource

```
Component AudioSource:
  clip: ResourceHandle<AudioClip>
  volume: float (0-1)
  pitch: float (默认 1.0)
  spatialBlend: float (0=2D, 1=3D)
  minDistance: float
  maxDistance: float
  rolloff: Logarithmic | Linear | None
  loop: bool
  playOnAwake: bool
  state: Stopped | Playing | Paused
```

**空间音频参数**：
- `spatialBlend = 1.0`：完全 3D，距离衰减 + 声像
- `spatialBlend = 0.0`：完全 2D（如 UI 音效）
- `minDistance`：音量开始衰减的距离
- `maxDistance`：音量衰减到 0 的距离

#### AudioSource 扩展属性

以下属性用于高级音频控制，Phase 0 先定义接口，Phase 1+ 完整实现：

```
Component AudioSource (扩展):
  // 优先级与 Voice 管理
  priority: AudioPriority = Normal   // Critical | High | Normal | Low
  maxInstances: uint32 = 0           // 0 = 无限制；同一 Clip 的最大同时播放数

  // 遮挡
  occlusionEnabled: bool = true      // 是否参与声学遮挡检测
  occlusionRatio: float (只读)       // 0.0=无遮挡, 1.0=完全遮挡（由 System 更新）

  // 空间化扩展
  spread: float = 0.0                // 声源扩散角（0=点声源, 180=全向）
  dopplerScale: float = 1.0          // 多普勒效应强度倍率（0=禁用）

  // DSP
  lowPassCutoff: float = 22000.0     // 低通滤波器截止频率（Hz）
  highPassCutoff: float = 20.0       // 高通滤波器截止频率（Hz）

  // 播放控制
  fadeInDuration: float = 0.0        // 淡入时间（秒）
  fadeOutDuration: float = 0.0       // 淡出时间（秒）
  timeOffset: float = 0.0            // 起始播放位置（秒），用于从中间开始播放
```

### AudioBus（音频总线）

Bus 是音频处理管线的节点——每个 AudioSource 归属于一个 Bus，Bus 可串联 DSP 效果器并路由到父 Bus：

```
Component AudioBus:
  name: string                      // 总线名称
  parent: ResourceHandle<AudioBus>  // 父总线（null = Master）
  volume: float (0-1)
  muted: bool
  solo: bool                        // Solo 模式下仅此 Bus 及其子级发声

  // DSP 效果链（按顺序插入）
  effects: AudioEffect[]            // 效果器列表（见 DSP 效果链章节）

  // 计量（每帧更新，只读）
  rmsLevel: float                   // RMS 电平 (0-1)
  peakLevel: float                  // 峰值电平 (0-1)

  // 子总线列表（由 System 维护，只读）
  children: AudioBus[]
```

### AudioReverbZone（混响区域）

定义空间中的一个区域，当 Listener 进入时改变混响参数：

```
Component AudioReverbZone:
  shape: Box | Sphere
  // Box
  center: float3
  halfExtents: float3
  // Sphere
  center: float3
  radius: float

  // 混响预设
  preset: ReverbPreset             // Hall | Room | Chamber | Cave | Arena | Plate | Spring | Off

  // 或手动参数（preset = Off 时生效）
  roomSize: float (0-1)            // 房间大小感知
  damping: float (0-1)             // 高频阻尼
  width: float (0-1)               // 立体声宽度
  wetLevel: float (0-1)            // 湿信号电平（dB，转换自 0-1）
  dryLevel: float (0-1)            // 干信号电平
  preDelay: float (ms)
  lateReverbDelay: float (ms)
  diffusion: float (0-1)

  // 过渡
  transitionTime: float (秒)        // 进入/离开时的过渡平滑时间
  priority: int (0=最低)            // 重叠区域的优先级（高值优先）
```

**混响预设参考值**：

| 预设 | roomSize | damping | wetLevel | preDelay (ms) | 典型场景 |
|------|----------|---------|----------|---------------|----------|
| Hall | 0.9 | 0.4 | 0.4 | 20 | 音乐厅、大教堂 |
| Room | 0.4 | 0.6 | 0.3 | 5 | 小型房间、办公室 |
| Chamber | 0.6 | 0.5 | 0.35 | 10 | 中等房间、录音室 |
| Cave | 0.95 | 0.2 | 0.5 | 30 | 洞穴、地下空间 |
| Arena | 0.85 | 0.3 | 0.45 | 15 | 体育馆、竞技场 |
| Plate | 0.7 | 0.3 | 0.3 | 1 | 人声、鼓组（经典录音室） |
| Spring | 0.5 | 0.7 | 0.25 | 0 | 复古弹簧混响（吉他音箱） |

### AudioMixer

```
Component AudioMixer (Singleton):
  masterVolume: float (0-1)
  masterBus: ResourceHandle<AudioBus>   // 根总线
  groupVolumes: map<string, float>  // "SFX", "Music", "Voice"
```

---

## 总线/混音器系统（Bus/Mixer）

### 层级总线架构

Audio Bus 系统采用树形路由结构，所有音源最终汇聚到硬件输出：

```
                         ┌─────────────┐
                         │   Master    │ (volume, mute, DSP chain, metering)
                         └──────┬──────┘
                    ┌───────────┼───────────┐
              ┌─────┴─────┐ ┌──┴───┐ ┌─────┴─────┐
              │    SFX    │ │Music │ │   Voice   │  ← 顶层分组总线
              └─────┬─────┘ └──┬───┘ └─────┬─────┘
          ┌─────────┼───────┐  │           │
    ┌─────┴─────┐ ┌─┴───┐ ┌─┴──┐  ┌──────┴──────┐
    │World SFX  │ │UISFX│ │Amb │  │Player Voice │  ← 子总线（可继续嵌套）
    └─────┬─────┘ └──┬──┘ └─┬──┘  └──────┬──────┘
     ┌────┴────┐     │      │           │
  [Source] [Source] [Btn] [Wind]    [Dialogue]
```

**路由规则**：
- 每个 AudioSource 可以指定所属 Bus（默认 "SFX"）
- 每层 Bus 的音量是其自身音量和父 Bus 音量的乘积（级联衰减）
- Solo 模式：设置某 Bus 为 Solo → 仅该 Bus 及其子孙节点发声，其他 Bus 静音
- Mute 的优先级高于 Solo（被 Mute 的 Bus 即使祖先 Solo 也不发声）

### Bus 音量级联计算

```
// 遍历路径上的所有 Bus，计算最终增益
ComputeBusVolume(sourceBus):
  gain = 1.0
  bus = sourceBus
  while bus != null:
    gain *= bus.volume
    if bus.muted: return 0.0
    bus = bus.parent
  // 检查 Solo 状态（遍历所有 Bus 的兄弟节点）
  if anySiblingSolo(sourceBus):
    if !isInSoloChain(sourceBus): return 0.0
  return gain
```

### Bus 计量（Metering）

每帧更新每个 Bus 的 RMS 和 Peak 电平，用于：
- 编辑器 Mixer 面板的 VU 表显示
- 音频调试（检测削波）
- CVar `audio.show_metering` 显示实时电平条

```
AudioMetering:
  rmsWindow: float = 0.1        // RMS 窗口时间（100ms）
  peakHold: float = 2.0          // 峰值保持时间（秒）

  计算方式（audio callback 线程）:
    // 对 Bus 内所有活跃 Source 的混合输出采样
    // RMS: sqrt(mean(samples^2)) over rmsWindow
    // Peak: max(abs(samples)) with hold time
```

---

## System 设计

### UpdateAudio

```
Stage: Update (每帧末尾)

逻辑:
  1. 读取 AudioListener 位置和速度
  2. 设置 miniaudio engine listener 参数
  3. 遍历所有 AudioReverbZone，计算 Listener 所在区域 → 混合混响参数
  4. 遍历所有 Playing 状态的 AudioSource:
     a. 计算与 Listener 的距离和方向
     b. 执行声学遮挡检测（raycast）→ 更新 occlusionRatio
     c. 应用距离衰减（rolloff 曲线）
     d. 计算多普勒频移 → 更新 pitch
     e. 空间化处理（pan + 音量 + HRTF）
     f. 更新对应 miniaudio SoundInstance 参数
  5. 执行 Voice 优先级管理：若活跃 Voice > maxVoices，淘汰低优先级 Voice
  6. 回收已完成的 AudioSource（loop=false 且播放完毕）
  7. 更新所有 Bus 的计量数据（RMS/Peak）
```

### AudioListenerSystem（前置 System）

```
Stage: PreUpdate

逻辑:
  1. 查找含有 AudioListener + Transform 的 Entity
  2. 计算 ListenerPose（位置、前向、上向、速度）
  3. 若本帧 Listener 位置为空（无 Camera Entity），使用上一帧的 Listener 状态（或引擎原点）
  4. 写回 AudioListener Component 的速度字段
```

---

## 音频资源

### AudioClip

```
AudioClip = 资源:
  format: WAV | OGG | MP3 | FLAC
  sampleRate: uint32
  channels: uint32
  duration: float (秒)
  data: 平台原生编码或 PCM
  compressed: bool              // true = 保持编码状态流式播放；false = 已解码为 PCM
  streamBufferSize: uint32      // 流式缓冲大小（0 = 非流式，完整加载）
```

短音效（< 5s）加载为 PCM 完整缓冲，长音乐流式加载。

### 流式播放

```
AudioStream:
  source: VFS Stream Handle
  bufferSize: uint32 (如 16KB 环形缓冲)
  decodeCallback: 每 N 毫秒解码一帧数据补充缓冲
```

#### 流式架构详解

流式播放采用**双缓冲环形缓冲区 + 独立解码线程**架构：

```
┌────────────────────────────────────────────────────────┐
│                   Main Thread                          │
│  AudioStream::Update() — 每帧检查缓冲水位               │
│    if (buffer.availableRead < streamThreshold):        │
│        唤醒 Decoder Thread                              │
│    if (seekRequested):                                  │
│        flush buffer, signal decoder to seek            │
└───────────────────────┬────────────────────────────────┘
                        │ 原子信号
┌───────────────────────┴────────────────────────────────┐
│                  Decoder Thread                         │
│  while (streaming):                                     │
│    wait(signal)                                         │
│    while (buffer.availableWrite >= decodeChunkSize):   │
│      frames = decoder.read(decodeChunkSize)             │
│      buffer.write(frames)                               │
│    if (eof && loop): decoder.seek(0)                    │
└───────────────────────┬────────────────────────────────┘
                        │ 共享环形缓冲 (lock-free SPSC)
┌───────────────────────┴────────────────────────────────┐
│              Ring Buffer (lock-free SPSC)                │
│  capacity: 64KB — 256KB（可配置）                        │
│  writeCursor: atomic<uint32> (decoder thread writes)    │
│  readCursor: atomic<uint32>  (audio callback reads)     │
│  data: uint8[capacity]                                  │
└───────────────────────┬────────────────────────────────┘
                        │
┌───────────────────────┴────────────────────────────────┐
│              Audio Callback Thread                       │
│  ma_device_callback_proc():                             │
│    framesToRead = device.bufferSize                     │
│    while (framesToRead > 0):                            │
│      available = buffer.availableRead()                 │
│      readFrames = min(framesToRead, available)          │
│      buffer.read(outputBuffer, readFrames)              │
│      if (readFrames == 0): output silence (underrun)    │
│      framesToRead -= readFrames                         │
└────────────────────────────────────────────────────────┘
```

**缓冲大小策略**：

| 资源类型 | 缓冲大小 | 阈值（唤醒解码线程） | 说明 |
|---------|---------|-------------------|------|
| 短音效 (< 5s) | 0（完整加载到内存） | N/A | 非流式 |
| 音乐 (> 30s) | 256KB | 25% 剩余 | 充分预缓冲 |
| 语音对话 | 128KB | 50% 剩余 | 对话长度中等，低延迟启动 |
| 环境音 | 64KB | 12.5% 剩余 | 通常短循环，快速响应 |

**Seek 操作流程**：

```
AudioStream::Seek(timeSeconds):
  1. 设置 seekRequested = true, seekTarget = timeSeconds
  2. 清空环形缓冲区（readCursor = writeCursor = 0）
  3. 解码线程检测到 seekRequested:
     a. decoder.seek(timeSeconds)  // 跳转到目标 PCM 帧位置
     b. seekRequested = false
     c. 重新填充缓冲区
```

**内存预算**（可配置 CVar）：

| CVar | 默认值 | 说明 |
|------|-------|------|
| `audio.stream_buffer_size` | 262144 (256KB) | 每个流默认缓冲大小 |
| `audio.max_stream_count` | 4 | 同时活跃的最大流数量 |
| `audio.stream_memory_budget` | 4194304 (4MB) | 所有流的总内存上限 |
| `audio.stream_prefill_frames` | 4096 | 初始预填充帧数（减少启动延迟） |

---

## DSP 效果链

### 架构概览

DSP 效果链构建在 Audio Bus 之上——每个 Bus 拥有一个按顺序处理的插入式效果器列表。miniaudio 的 `ma_node_graph` 提供底层节点图能力，Duct Audio 在其上构建类型安全的效果器层。

```
AudioBus DSP 流程:

  Input (子 Bus 混合 + 直接挂载的 Source)
     │
     ▼
  ┌──────────┐
  │ Effect 1 │  (如 LowPassFilter: cutoff=8000Hz, resonance=0.5)
  └────┬─────┘
       │
       ▼
  ┌──────────┐
  │ Effect 2 │  (如 Compressor: threshold=-20dB, ratio=4:1)
  └────┬─────┘
       │
       ▼
  ┌──────────┐
  │ Effect 3 │  (如 Reverb: wet=-12dB, roomSize=0.6)
  └────┬─────┘
       │
       ▼
  Output → 父 Bus 或 Master（硬件设备）
```

### 效果器类型

#### 1. 滤波器（Filter）

```
AudioEffectLowPass:
  cutoff: float (Hz, 默认 22000.0)      // 截止频率
  resonance: float (0-1, 默认 0.0)      // 谐振（Q 值）
  filterType: Butterworth2 | Chebyshev   // 滤波器类型

AudioEffectHighPass:
  cutoff: float (Hz, 默认 20.0)
  resonance: float (0-1, 默认 0.0)

用途:
  - 遮挡模拟：被墙壁遮挡时自动降低低通截止频率（muffling）
  - 水下效果：低通 + 调制 cutoff
  - 距离感：远处声音降低低通（大气衰减模拟）
  - 电话/无线电语音：高通 + 低通 组合 = 带通效果
```

#### 2. 混响（Reverb）

```
AudioEffectReverb:
  roomSize: float (0-1)             // 房间大小感知
  damping: float (0-1)              // 高频阻尼（模拟吸音材料）
  width: float (0-1)                // 立体声宽度
  wetDryMix: float (0-1)            // 湿/干信号比例
  preDelay: float (ms)              // 早反射前延迟
  lateDelay: float (ms)             // 晚期反射延迟
  diffusion: float (0-1)            // 扩散度

实现:
  - 基于 FreeVerb / Schroeder 混响算法（miniaudio 内置或自定义 node）
  - 多个 Comb Filter + All-pass Filter 级联
  - 低 CPU 开销（~2-3% per instance on modern CPU）
```

#### 3. 延迟/回声（Delay/Echo）

```
AudioEffectDelay:
  delayTime: float (ms, 默认 250.0)    // 延迟时间
  feedback: float (0-1, 默认 0.3)      // 反馈量（回声次数）
  wetDryMix: float (0-1)               // 湿/干比例
  pingPong: bool (默认 false)          // 乒乓延迟（左右交替）

用途:
  - 弹幕射击音效的衰减回声
  - 地下空间/洞穴的环境回声
  - 音乐/语音的创意效果
```

#### 4. 合唱（Chorus）

```
AudioEffectChorus:
  rate: float (Hz, 默认 1.0)           // LFO 调制速率
  depth: float (0-1, 默认 0.5)         // 调制深度
  voices: uint32 (默认 3)              // 合唱声部数
  wetDryMix: float (0-1)

用途:
  - 增厚单声道音效（如激光、引擎轰鸣）
  - 创造"群感"（多个略微失谐的副本叠加）
```

#### 5. 失真（Distortion）

```
AudioEffectDistortion:
  drive: float (0-1, 默认 0.0)         // 驱动量（增益前）
  type: SoftClip | HardClip | Tube | BitCrush
  tone: float (0-1, 默认 0.5)          // 音色（失真后滤波）
  wetDryMix: float (0-1)

用途:
  - 无线电/对讲机语音
  - 机械/科幻音效
  - 音乐创意效果
```

#### 6. 压缩器（Compressor）

```
AudioEffectCompressor:
  threshold: float (dB, 默认 -20.0)    // 阈值
  ratio: float (默认 4.0)              // 压缩比（4:1）
  attack: float (ms, 默认 5.0)         // 起音时间
  release: float (ms, 默认 50.0)        // 释音时间
  makeupGain: float (dB, 默认 0.0)     // 补偿增益
  knee: float (dB, 默认 2.0)           // 软拐点宽度

用途:
  - Master Bus 动态范围控制
  - Voice Bus 对白响度统一
  - 防止 SFX Bus 的瞬态叠加削波
```

### 效果器执行模型

所有效果器在**音频回调线程**中同步执行——必须满足实时约束（无系统调用、无内存分配、无锁等待）：

```
Audio Callback 线程中的效果处理 (每个 Bus):

processBusEffects(bus, inputFrames, sampleRate):
  output = inputFrames
  for effect in bus.effects:
    if (!effect.enabled) continue
    switch effect.type:
      LowPass:    output = applyLowPass(output, effect.params, sampleRate)
      HighPass:   output = applyHighPass(output, effect.params, sampleRate)
      Reverb:     output = applyReverb(output, effect.params, sampleRate)
      Delay:      output = applyDelay(output, effect.params, sampleRate)
      Chorus:     output = applyChorus(output, effect.params, sampleRate)
      Distortion: output = applyDistortion(output, effect.params, sampleRate)
      Compressor: output = applyCompressor(output, effect.params, sampleRate)
  return output

// 所有效果器内部仅使用栈分配和预分配的延迟线 buffer
// 无 malloc、无 I/O、无锁
```

### 效果器参数修改（线程安全）

效果器参数（如 cutoff、roomSize）由主线程修改，音频回调线程读取。采用**双缓冲参数块**避免数据竞争：

```
EffectParamsBuffer<T>:
  front: T           // 音频线程读取（无锁）
  back: T            // 主线程写入
  dirty: atomic<bool>

  Main thread:
    params = buffer.back()     // 获取可写副本
    修改 params...
    buffer.swap()              // atomic swap → dirty = true

  Audio thread (回调开始):
    if buffer.dirty:
      buffer.sync()            // copy back → front, dirty = false
    params = buffer.front()    // 读取最新参数
```

---

## 空间化详解

### miniaudio 空间化内部

miniaudio 通过 `ma_spatializer` 提供两种空间化模式：

**模式对比**：

| 维度 | HRTF 模式 | Panning 模式 |
|------|----------|-------------|
| 原理 | 基于头部传递函数的 3D 声场重建 | 基于声道音量的简单声像定位 |
| 声道 | 立体声输出（支持虚拟环绕） | 立体声 / 多声道 |
| CPU | 中等（约 2-3%） | 极低（< 0.5%） |
| 前后区分 | 能（耳廓滤波效应） | 不能 |
| 上下区分 | 能（肩部反射） | 不能 |
| 适用 | 耳机（VR/沉浸式体验） | 扬声器 / 低配设备 |
| CVar | `audio.hrtf_enabled = true` | `audio.hrtf_enabled = false` |

**HRTF 数据**：miniaudio 使用 MIT KEMAR 测量 HRTF 数据集（44.1kHz, 16bit），引擎通过 `ma_engine_init()` 自动加载。

### 距离衰减曲线

衰减曲线控制音量随距离减弱的方式。在 miniaudio 中通过 `ma_sound_set_attenuation_model()` 配置：

```
衰减类型:
  None:        volume = 1.0 (minDistance 内)；0.0 (超出 maxDistance)
  Linear:      volume = 1 - clamped01((d - minDist) / (maxDist - minDist))
  Logarithmic: volume = minDist / (minDist + clampedPositive(d - minDist))
  Exponential: volume = pow(0.5, clampedPositive(d - minDist) / halfDistance)
  Inverse:     volume = minDist / (minDist + clampedPositive(d - minDist))
                (与 Logarithmic 相同 — miniaudio 默认)
```

**自定义衰减曲线**（Phase 1 扩展）：

```
// 通过 Animation Curve 资源定义任意衰减形状
AudioSource:
  attenuationCurve: ResourceHandle<Curve>  // null = 使用 rolloff 枚举

Curve 资源:
  // 横轴：归一化距离 (0 = minDistance, 1 = maxDistance)
  // 纵轴：衰减因子 (0-1)
  keyframes: [{ t: 0.0, v: 1.0 }, { t: 0.2, v: 1.0 }, { t: 0.8, v: 0.1 }, { t: 1.0, v: 0.0 }]
```

### 多普勒效应

当声源和 Listener 之间存在相对运动时，频率感知发生变化：

```
计算公式:
  f_observer = f_source * (c_sound ± v_listener) / (c_sound ± v_source)

其中:
  c_sound = 343 m/s（标准条件，可配置）
  v_listener = Listener 在声源方向上的速度分量
  v_source = 声源在 Listener 方向上的速度分量

简化实现 (miniaudio built-in):
  ma_sound_set_doppler_factor(sound, dopplerScale)
  // miniaudio 内部根据 listener velocity 和 sound position 变化计算

Pitch 限制（CVar）:
  audio.doppler_pitch_min = 0.5   // 最小 pitch 倍率（远离时）
  audio.doppler_pitch_max = 2.0   // 最大 pitch 倍率（接近时）
```

### 扩散角（Spread）

非点声源（如瀑布、人群、大型机械）应具有宽度感：

```
AudioSource.spread:
  0.0  = 点声源  → 精确 3D 定位，Panning 明确
  45.0 = 窄扩散  → 声像略微展宽
  90.0 = 半空间  → 声音充满前方半球
  180.0= 全向    → 不进行方向性空间化（等同 2D 音效在 3D 空间中）

实现:
  - HRTF 模式：通过多个虚拟声源在指定角度范围内分布
  - Panning 模式：减少左右声道差异（spread 越大差异越小）
```

---

## 音频遮挡与阻碍（Occlusion & Obstruction）

### 概念区分

| 概念 | 定义 | 感知效果 | 检测方式 |
|------|------|---------|---------|
| **Occlusion（遮挡）** | 声源与 Listener 之间有固体障碍物（如墙壁） | 音量显著降低 + 高频衰减（muffled） | 射线检测 + 材质过滤 |
| **Obstruction（阻碍）** | 声源与 Listener 之间有部分障碍物（如柱子） | 音量部分降低，无明显 muffling | 射线检测（部分命中） |

### 遮挡检测算法

```
UpdateAudio System 中的遮挡检测（每帧）:

for each AudioSource (occlusionEnabled=true && state=Playing):
  1. 从 AudioSource 位置向 AudioListener 位置发射射线

  2. 若射线命中碰撞体（非声源/Listener 自身）:
     // 全遮挡
     occlusionRatio = 1.0

     或分级检测（多射线）:
     // 从 Listener 到声源周围多个采样点发射射线
     occlusionRatio = 命中射线数 / 总射线数

  3. 若射线未命中但距离路径很近:
     // 部分阻碍（射线旁有障碍物）
     obstructionRatio = clamp(1 - (closestObstacleDist / threshold), 0, 1)

  4. 应用遮挡效果:
     volumeScaling = 1.0 - occlusionRatio * occlusionVolumeFactor
     lowPassCutoff = max(200.0, defaultCutoff * (1.0 - occlusionRatio))
       // 完全遮挡时 cutoff 降至 200Hz，重度 muffling

  5. 更新 AudioSource.occlusionRatio（只读字段）
```

**多射线采样模式**（更准确但更昂贵）：

```
MultiRayOcclusion（可选，由 CVar audio.occlusion_rays 控制）:
  // 在声源周围采样 N 个点（圆形分布或球形采样）
  samplePoints = sampleOnSphere(sourcePosition, spreadAngle, numRays)
  for each samplePoint:
    ray = Ray(listenerPosition, samplePoint - listenerPosition)
    if hit: hitCount++
  occlusionRatio = hitCount / numRays

  CVar 配置:
    audio.occlusion_rays = 1   // 1=单射线（默认）, 3=三射线, 5=五射线
    audio.occlusion_radius = 0.5  // 采样球半径（米）
```

### 遮挡材质映射

物理材质的声学属性影响遮挡效果：

```
PhysicsMaterial (扩展):
  soundAbsorption: float (0-1)  // 声音吸收率（1 = 完全吸音/消声室）

遮挡计算时:
  if (rayHit.material.soundAbsorption > 0.8):
    occlusionRatio = min(1.0, occlusionRatio * 1.5)  // 比默认遮挡更强
  if (rayHit.material.soundAbsorption < 0.2):
    occlusionRatio = occlusionRatio * 0.5  // 仅部分遮挡（薄玻璃/木板）
```

### 遮挡平滑

为避免遮挡状态突变导致的音频爆音，使用参数平滑：

```
// 每帧平滑过渡（指数移动平均）
currentOcclusion = lerp(currentOcclusion, targetOcclusion, smoothSpeed * deltaTime)
// smoothSpeed 默认 10.0 — 约 0.1 秒过渡
// CVar: audio.occlusion_smooth_speed = 10.0
```

---

## 混响区域（Reverb Zones）

### 区域类型

混响区域定义空间中的一个体积，当 Listener 进入时改变全局混响参数：

```
ReverbZoneShape:
  Box:    由 center + halfExtents 定义的轴对齐长方体
  Sphere: 由 center + radius 定义的球体

AudioReverbZone 示例配置:

  // 洞穴区域
  ReverbZone {
    shape: Sphere { center: (100, -20, 50), radius: 30 }
    preset: Cave
    transitionTime: 1.5
    priority: 5
  }

  // 室内区域
  ReverbZone {
    shape: Box { center: (0, 0, 0), halfExtents: (5, 3, 8) }
    preset: Room
    transitionTime: 0.3
    priority: 3
  }
```

### 区域重叠与优先级

当 Listener 同时处于多个混响区域时：

```
区域混合算法:

  1. 收集 Listener 所在的所有 ReverbZone
  2. 按 priority 降序排序
  3. 若 priority 不同：仅取最高优先级的区域
  4. 若 priority 相同：按"最深处"判断 → 选 Listener 离表面最远的区域

  特殊情况 — 过渡区域（allowOverlap = true）:
    若 CVar audio.reverb_overlap = true:
      对最高两个 priority 的区域做基于距离的加权混合
      blend = distanceToZone1Edge / (distanceToZone1Edge + distanceToZone2Edge)

  过渡处理:
    当进入新区域时：
      targetReverb = zone.GetReverbParams()
      transitionTimer = zone.transitionTime
      每帧线性插值：currentReverb = lerp(prevReverb, targetReverb, t / transitionTime)

    当离开区域（无任何区域覆盖）时：
      targetReverb = ReverbPreset::Off（无混响）
      transitionTimer = lastZone.transitionTime
```

### 混响过渡曲线

不使用简单线性插值，而用缓入缓出曲线避免听觉不适：

```
ReverbTransitionCurve:
  t = clamp(elapsed / transitionTime, 0, 1)
  // 使用 ease-in-out (hermite smoothstep)
  blend = t * t * (3.0 - 2.0 * t)

  // 参数混合
  roomSize = lerp(from.roomSize, to.roomSize, blend)
  damping = lerp(from.damping, to.damping, blend)
  wetLevel = lerp(from.wetLevel, to.wetLevel, blend)
  preDelay = lerp(from.preDelay, to.preDelay, blend)
  // ... 所有混响参数
```

---

## 音频优先级与 Voice 管理

### 优先级体系

当同时播放的音源超过硬件/引擎限制时，系统必须决定哪些声音被忽略或终止：

```
AudioPriority 枚举:
  Critical:  0  // 不可被窃取、不可被静音（UI 关键提示、任务对话）
  High:      1  // 游戏关键音效（武器开火、脚步、玩家受伤）
  Normal:    2  // 普通音效（环境、物体碰撞）[默认]
  Low:       3  // 可丢弃音效（远处环境、装饰性声音）
```

### 距离自适应优先级

声源优先级随距离动态调整——远处的 Critical 音效可能比近处的 Normal 音效更不重要：

```
动态优先级计算:

effectivePriority = basePriority + distancePriorityOffset

distancePriorityOffset:
  if distance < attentionDistance:        offset = 0   // 近距离，保持原优先级
  if distance < 2 * attentionDistance:    offset = 1   // 降一档
  if distance < 4 * attentionDistance:    offset = 2   // 降两档
  else:                                   offset = 3   // 降到最低

attentionDistance 默认 = maxDistance * 0.5（可配置）

// 示例：
//   Normal(2) base, 距离很近 → effective = 2 (Normal)
//   Normal(2) base, 距离很远 → effective = 5 (低于 Low)
//   Critical(0) base, 距离很远 → effective = 3 (Low 级别)
```

### Voice 上限与窃取

```
Voice 管理配置:

  CVar audio.max_voices = 64        // 引擎最大活跃 Voice 数
  CVar audio.max_per_source = 4     // 同一 AudioClip 的最大同时播放数

Voice 窃取算法（当需要新 Voice 但已达 max_voices）:

  1. 按 effectivePriority 排序所有活跃 Voice
  2. 寻找最低优先级的 Voice 作为"窃取候选"
  3. 若新 Voice 的优先级更高（数值更大）→ 放弃播放新 Voice
  4. 若新 Voice 的优先级 ≤ 候选 Voice:
     a. 对候选 Voice 执行 50ms 快速淡出（避免爆音）
     b. 回收候选 Voice 资源
     c. 分配新 Voice

Voice 回收优先级（优先级相同时）:
  1. 最远的（距离 Listener 最远）优先被回收
  2. 最老的（开始播放最早）优先被回收
  3. volume 最低的优先被回收
```

### Voice 限制矩阵

不同优先级之间的 Voice 窃取规则：

| 新 Voice \ 候选 | Critical | High | Normal | Low |
|-----------------|----------|------|--------|-----|
| **Critical** | 不窃取（分配新 Voice 或静默失败） | 不窃取 | 不窃取 | 不窃取 |
| **High** | 不可窃取 | 窃取（同优先级可窃取最远的） | 窃取 | 窃取 |
| **Normal** | 不可窃取 | 不可窃取 | 窃取 | 窃取 |
| **Low** | 不可窃取 | 不可窃取 | 不可窃取 | 窃取 |

> 注: Critical 永远不会被窃取。当 max_voices 已满且全为 Critical 时，新 Voice 静默失败。

---

## 音频资产管线（Audio Asset Pipeline）

### 导入格式支持

| 格式 | 扩展名 | 编码 | 推荐用途 | 导入行为 |
|------|-------|------|---------|---------|
| WAV | `.wav` | PCM / ADPCM | 短音效（< 5s） | 直接加载或转码 |
| OGG Vorbis | `.ogg` | 有损压缩 | 音乐、环境音 | 保持编码（流式） |
| MP3 | `.mp3` | 有损压缩 | 音乐、对话 | 保持编码（流式） |
| FLAC | `.flac` | 无损压缩 | 需要无损品质的短音效 | 保持编码 或 解码为 PCM |
| OPUS | `.opus` | 有损压缩（高效） | 对话、长时间语音 | 保持编码（流式） |

### Cook 流程

资产导入后，Cook 阶段将源格式转换为运行时最优格式：

```
Cook 流程:

  1. 分析源文件:
     - 采样率、声道数、时长
     - 峰值/响度分析（用于标准化）

  2. 根据用途选择目标格式:
     如果是短音效（< 5s 或标记为 "sound_effect"）:
       → 解码为 PCM 16-bit / 44.1kHz
       → 若立体声但 spatialBlend=1.0 → 可选降混为单声道（3D 音效推荐单声道）

     如果是长音频（音乐/对话）:
       → 保持 OGG Vorbis 编码（质量级别 q=6, ~192kbps）
       → 可选：转码为 OPUS（更低比特率，更好质量）

     如果是高保真音乐:
       → 保持 FLAC 或 高码率 OGG

  3. 标准化（可选，由 asset 标记控制）:
     normalizing_target: float (dB, 默认 -1.0 dBTP)
     // 将所有 Cooked 资产的响度标准化到目标值

  4. 写入 cooked 数据:
     AudioClip (cooked):
       header: { format, sampleRate, channels, duration, compressed, ... }
       data: 编码数据 或 PCM 数据
```

### Bundle 集成

Cooked 音频资产被打包到资源 Bundle 中：

```
Bundle 中的音频资产:

  audio/
    sfx/
      explosion.wav.duct_audio       // PCM 数据
      footsteps.wav.duct_audio       // PCM 数据
    music/
      main_theme.ogg.duct_audio      // OGG Vorbis 编码（流式）
      combat_loop.ogg.duct_audio     // OGG Vorbis 编码（流式）
    voice/
      dialogue_en/                    // 本地化语音
        quest_001.opus.duct_audio    // OPUS 编码（流式）
```

### 质量设置（预设）

| 预设 | SFX 格式 | 音乐格式 | 对话格式 | 采样率 | 用途 |
|------|---------|---------|---------|-------|------|
| **High** | PCM 16-bit | OGG q=8 (256kbps) | OPUS 64kbps | 48kHz | PC/主机 |
| **Medium** | PCM 16-bit | OGG q=5 (160kbps) | OPUS 48kbps | 44.1kHz | 默认 |
| **Low** | ADPCM | OGG q=3 (112kbps) | OPUS 32kbps | 32kHz | 移动/低内存 |
| **Minimal** | ADPCM | OGG q=1 (80kbps) | OPUS 24kbps | 22.05kHz | Web/极低带宽 |

---

## 音频调试

### 控制台命令

```
audio.list:
  列出所有活跃 AudioSource: Entity ID | Clip 名 | State | Volume | Distance | Priority | Occlusion

audio.stats:
  活跃 Voice 数 / max_voices
  流式缓冲区总使用量 / stream_memory_budget
  音频回调 CPU 时间（ms）
  当前混响区域
  DSP 效果器实例数

audio.bus_tree:
  打印 Bus 层级树，每个节点显示: 名称 | Volume | Mute | Solo | 活跃 Source 数 | RMS | Peak

audio.bus <name>:
  显示指定 Bus 的详细信息: DSP 链、子 Bus、计量数据

audio.play <clip_path> [volume] [pitch]:
  直接从文件播放音效（测试用）

audio.stop_all:
  立即停止所有活跃 AudioSource（fadeOut 0.0 秒）

audio.set_volume <group> <value>:
  设置混音器分组音量（0.0 - 1.0）

audio.profile <duration_seconds>:
  启动音频性能分析，在指定时长内记录回调 CPU 时间（生成报告到日志）
```

### Debug Draw

```
音频 Debug Draw 可视化（编辑器 Play 模式）:

  // 由 CVar audio.debug_draw 控制
  audio.debug_draw = 0   // 关闭
  audio.debug_draw = 1   // 显示 AudioSource 球体
  audio.debug_draw = 2   // 显示 AudioSource + ReverbZone
  audio.debug_draw = 3   // 显示全部 + 遮挡射线

  绘制元素:
    AudioSource 球体:
      颜色: 按优先级 (Critical=红, High=橙, Normal=黄, Low=灰)
      半径: minDistance（内圈）/ maxDistance（外圈）
      透明度: 按遮挡比例（完全遮挡时显示虚线）

    ReverbZone 线框:
      颜色: 蓝色（Box）/ 绿色（Sphere）
      透明度: 按混响过渡混合比例

    遮挡射线:
      Listener → AudioSource: 绿色（无遮挡）/ 红色（遮挡命中）
      命中点显示小球
```

### 音频性能分析器

```
AudioProfiler（集成到 Tracy）:

  指标:
    - Voice Count: 当前活跃 Voice 数（目标 < max_voices * 0.75）
    - Callback CPU: 音频回调线程 CPU 时间（目标 < 2ms per callback）
    - DSP CPU: 效果器处理总 CPU 时间
    - Stream Buffer Underruns: 缓冲区下溢次数（应为 0）
    - Decoder Thread Wakeups: 解码线程唤醒频率
    - Ring Buffer Contention: SPSC 争用计数（应为 0，lock-free 设计）

  Tracy 标记:
    - "Audio/Callback": 音频回调总耗时
    - "Audio/DSP": 效果链处理
    - "Audio/Spatialize": 空间化计算
    - "Audio/Mix": 混音/总线处理
    - "Audio/Decode": 流式解码（解码线程）
```

---

## 线程安全架构

### 线程模型概览

```
┌──────────────────────────────────────────────────────────┐
│                     Main Thread                           │
│                                                          │
│  UpdateAudio System:                                      │
│    - 遍历 AudioSource、更新位置/衰减参数                    │
│    - 执行遮挡射线检测                                      │
│    - 管理 Voice 生命周期（创建/销毁/优先级）                │
│    - 更新 Bus 参数（Volume/Mute/Solo）                     │
│    - 修改效果器参数（通过双缓冲）                           │
│    - 更新 Listener 位置                                     │
│                                                          │
│  所有操作通过 无锁原子变量 或 双缓冲 与音频线程通信        │
└─────────────────────┬────────────────────────────────────┘
                      │ SPSC Ring Buffer（命令队列）
                      │ 双缓冲参数块
                      │ atomic 标志
┌─────────────────────┴────────────────────────────────────┐
│                 Audio Callback Thread                      │
│                                                            │
│  ma_device_callback_proc():                                │
│    1. 读取最新 Listener 位置                                │
│    2. 对每个活跃 Sound:                                    │
│       a. 读取双缓冲参数块（位置、衰减、pitch 等）            │
│       b. 应用空间化（HRTF/Panning）                         │
│       c. 应用到 ma_sound                                   │
│    3. 处理 Bus 层级:                                       │
│       - 混合 Source → 归属 Bus                              │
│       - 每个 Bus 执行 DSP 效果链                             │
│       - 级联混合 Bus → 父 Bus → Master                      │
│    4. 输出到硬件设备                                        │
│                                                            │
│  严格约束:                                                  │
│    - 无内存分配 (malloc/free/new/delete)                    │
│    - 无系统调用 (I/O, Sleep, 等)                            │
│    - 无锁 (no mutex, no spinlock)                          │
│    - 无虚拟函数调用（热路径）                                │
│    - 确定性执行时间                                         │
└──────────────────────────────────────────────────────────┘
```

### 锁无关环形缓冲区（SPSC Ring Buffer）

用于主线程向音频回调线程传递命令：

```
AudioCommandQueue (lock-free SPSC):

  capacity: 256（2 的幂，使用位掩码代替取模）
  commands: AudioCommand[capacity]
  writeIndex: atomic<uint32>    // 主线程递增
  readIndexCache: uint32        // 主线程缓存的 readIndex
  readIndex: atomic<uint32>     // 音频线程递增
  writeIndexCache: uint32       // 音频线程缓存的 writeIndex

  主线程写入 (Push):
    if (writeIndex - readIndexCache >= capacity):
      readIndexCache = readIndex.load(acquire)  // 刷新缓存
      if (writeIndex - readIndexCache >= capacity):
        return Result<void>::Err(AudioCommandQueueFull)  // 队列满（丢帧时丢弃非关键命令）
    commands[writeIndex % capacity] = cmd
    writeIndex.fetch_add(1, release)
    return Result<void>::Ok()

  音频线程读取 (TryPop):
    if (writeIndexCache == readIndex):
      writeIndexCache = writeIndex.load(acquire)  // 刷新缓存
      if (writeIndexCache == readIndex):
        return std::nullopt  // 队列空，不是错误
    cmd = commands[readIndex % capacity]
    readIndex.fetch_add(1, release)
    return cmd
```

**命令类型**：

```
AudioCommand 变体:
  PlaySound { entity, clip, volume, pitch, ... }
  StopSound { entity, fadeOutDuration }
  PauseSound { entity }
  ResumeSound { entity }
  SetVolume { entity, volume }
  SetPitch { entity, pitch }
  SetPosition { entity, position }
  UpdateReverb { params }
  UpdateBus { bus, volume, muted, ... }
```

### 双缓冲参数块（效果器参数）

已在 DSP 效果链章节详述。核心机制：
- 主线程写入 `back` → atomic swap
- 音频线程在回调开始时 `sync()` → 复制到 `front`
- 整个回调期间读取 `front`（一致性保证）

### 内存分配约束

音频回调线程中的"零分配"保证：

```
禁止的操作 (在 ma_device_callback_proc 中):
  - 任何形式的堆分配（malloc、new、std::vector::push_back 等）
  - 系统调用（文件 I/O、线程同步、Sleep）
  - 抛出异常
  - 获取任何互斥锁
  - 调用虚函数（vtables 可能触发 page fault）

允许的操作:
  - 栈分配（固定大小数组）
  - 原子操作
  - 预分配的延迟线缓冲区读写
  - 数学运算（sin/cos/sqrt 等 — 使用近似函数或 LUT）
  - 条件分支（但避免不可预测的分支）

预分配策略:
  - 所有 DSP 效果器的延迟线/历史缓冲区在效果器创建时分配
  - 空间化器的 HRTF 历史缓冲区由 miniaudio 在 ma_sound_init 时分配
  - 环形缓冲区在 AudioStream 创建时分配
```

---

## API 接口

```
// 播放
Audio.Play(clip, volume, pitch)
Audio.PlayAtPosition(clip, position, volume)   // 一次性 3D 音效
Audio.PlayOnEntity(entity, clip)               // 创建 AudioSource Component

// 控制
Audio.Pause(entity)
Audio.Resume(entity)
Audio.Stop(entity)

// Mixer
Audio.SetGroupVolume("SFX", 0.8)
Audio.SetMasterVolume(0.9)

// 音乐
Audio.PlayMusic(clip, fadeInTime)
Audio.StopMusic(fadeOutTime)
```

### 扩展 API

```
// ═══════════════════════════════════════════
// Bus 管理
// ═══════════════════════════════════════════

Audio.CreateBus(name, parentName) → Result<AudioBus>
Audio.RemoveBus(name)
Audio.GetBus(name) → AudioBus
Audio.SetBusVolume(name, volume)
Audio.SetBusMute(name, muted: bool)
Audio.SetBusSolo(name, solo: bool)
Audio.AddEffectToBus(busName, effect) → Result<uint32>  // 返回 effect index
Audio.RemoveEffectFromBus(busName, effectIndex)
Audio.SetEffectParam(busName, effectIndex, param, value)

// ═══════════════════════════════════════════
// 高级播放控制
// ═══════════════════════════════════════════

Audio.PlayWithPriority(clip, position, volume, priority) → Entity
Audio.PlayOnBus(entity, busName)                           // 指定音源路由到哪个 Bus
Audio.Seek(entity, timeSeconds)                            // 流式音频跳转
Audio.SetPriority(entity, priority)
Audio.SetOcclusionEnabled(entity, enabled: bool)
Audio.SetSpread(entity, spreadAngle: float)
Audio.SetDopplerScale(entity, scale: float)
Audio.SetAttenuationCurve(entity, curve)

// ═══════════════════════════════════════════
// 混响区域
// ═══════════════════════════════════════════

Audio.CreateReverbZone(desc) → Entity
Audio.RemoveReverbZone(entity)
Audio.SetReverbPreset(entity, preset)
Audio.SetReverbParam(entity, param, value)

// ═══════════════════════════════════════════
// 查询与统计
// ═══════════════════════════════════════════

Audio.GetActiveVoiceCount() → uint32
Audio.GetMaxVoices() → uint32
Audio.GetStreamMemoryUsage() → uint64        // 字节
Audio.GetCallbackCPUTime() → float           // 最近回调耗时（ms）
Audio.GetSourceOcclusion(entity) → float     // 0-1
Audio.IsPlaying(entity) → bool

// ═══════════════════════════════════════════
// 全局控制
// ═══════════════════════════════════════════

Audio.SetHRTFEnabled(enabled: bool)
Audio.SetGlobalDopplerScale(scale: float)
Audio.PauseAll(fadeOut: float)
Audio.ResumeAll(fadeIn: float)
Audio.StopAll(fadeOut: float)
```

---

## 配置参考（CVar）

| CVar | 默认值 | 类型 | 说明 |
|------|-------|------|------|
| `audio.master_volume` | 1.0 | float (0-1) | 主音量 |
| `audio.max_voices` | 64 | int | 最大活跃 Voice 数 |
| `audio.hrtf_enabled` | true | bool | 启用 HRTF 空间化 |
| `audio.doppler_pitch_min` | 0.5 | float | 多普勒最低 pitch 倍率 |
| `audio.doppler_pitch_max` | 2.0 | float | 多普勒最高 pitch 倍率 |
| `audio.speed_of_sound` | 343.0 | float (m/s) | 声速 |
| `audio.stream_buffer_size` | 262144 | int (bytes) | 每个 Stream 的环形缓冲大小 |
| `audio.max_stream_count` | 4 | int | 同时活跃的最大流数量 |
| `audio.stream_memory_budget` | 4194304 | int (bytes) | 所有流的总内存上限 |
| `audio.stream_prefill_frames` | 4096 | int | 初始预填充帧数 |
| `audio.occlusion_enabled` | true | bool | 全局启用遮挡检测 |
| `audio.occlusion_rays` | 1 | int (1/3/5) | 遮挡检测射线数 |
| `audio.occlusion_volume_factor` | 0.6 | float (0-1) | 完全遮挡时的音量衰减因子 |
| `audio.occlusion_smooth_speed` | 10.0 | float | 遮挡参数平滑速度 |
| `audio.reverb_overlap` | false | bool | 重叠混响区域混合 |
| `audio.debug_draw` | 0 | int (0-3) | 音频 Debug Draw 级别 |
| `audio.show_metering` | false | bool | 显示 Bus 电平表 |

---

## 设计决策

| 决策 | 理由 |
|------|------|
| miniaudio 后端 | 极轻量、MIT、支持 3D 空间化、跨平台 |
| ECS Component 驱动而非单独管理器 | 统一数据模型、序列化、编辑器整合 |
| 短音效完整缓冲 + 长音乐流式 | 内存可控，播放延迟低 |
| AudioMixer 分组 | 用户可独立控制音效/音乐/语音音量 |

### 扩展设计决策

| 决策 | 理由 |
|------|------|
| Bus-based DSP 而非 Per-Source DSP | 总线架构减少效果器实例数；Sound 归属 Bus，效果共享，内存和 CPU 可控；编辑器 Mixer 面板直观 |
| 双缓冲参数块而非锁 | 音频回调线程绝对不可阻塞；双缓冲提供无等待的参数同步；实现简单，调试容易 |
| SPSC 环形缓冲命令队列 | Lock-free，零阻塞；容量固定（256 命令），内存预算确定；主线程写入，音频线程读取，天然 SPSC |
| 优先级窃取而非简单丢弃 | 保证关键声音始终播放；距离自适应避免远处关键音效占用 Voice；淡出回收避免爆音 |
| 射线遮挡而非物理材质声学模拟 | 工程可行性：射线检测已在引擎中存在（Physics 层）；逐帧对 1-5 条射线检测开销可忽略（< 0.1ms）；真实声学模拟（波动方程）成本不可接受 |
| ReverbZone 而非 Per-Source Reverb | 混响是环境属性，不是声源属性；Zone 模型直观（类似 UE4 AudioVolume）；自动区域检测 + 平滑过渡，无需手写逻辑 |
| 流式缓冲区用环形缓冲 + 独立解码线程 | 解码（Vorbis/MP3 解压）在非实时线程执行；音频回调仅读取 PCM 数据，无阻塞风险；环形缓冲天然 SPSC，无需锁 |
| Cook Pipeline 而非运行时解码多格式 | 运行时仅处理 1-2 种内部格式，降低复杂度；Cook 阶段可做响度标准化、采样率转换等优化；减少运行时加载延迟 |
| 效果器在回调线程执行 | 避免跨线程数据传递延迟；效果器是确定性 DSP（纯数学运算），天然适合实时线程；零分配约束下完全可行 |
| 不实现 Ambisonics / 高阶空间音频（Phase 0） | 复杂度高、需求有限；HRTF 立体声对耳机场景足够；保留接口（AudioSource 扩展字段），Phase 2+ 可添加 |
| 不实现音频的 Job System 并行化（Phase 0） | miniaudio 内部已做基本的并行友好设计；音频回调的串行处理开销在目标范围内（< 2ms）；过度并行化引入同步复杂度 |
| AudioMixer 作为 Singleton Component | 单个实例符合"一个音频设备输出"的物理现实；通过 Bus 层级路由实现逻辑分离；简化 API（无需传递 Mixer 引用） |
| 音频资产通过 Resource 系统加载 | 统一资源生命周期管理（引用计数、Bundle 集成）；支持异步加载（与纹理/Mesh 一致）；编辑器可预览、拖拽使用 |

---

## 被依赖

- `10-scripting.md` — 脚本播放音效
- `11-editor.md` — 编辑器音频预览

### 扩展被依赖

- `05-scene-world.md` — 场景中放置 AudioSource Entity、AudioReverbZone Entity，通过空间查询获取 Listener 附近的声源
- `06-resource.md` — AudioClip / AudioStream 通过 Resource 系统加载、引用计数、Bundle 打包
- `07-physics.md` — 音频遮挡检测使用 Physics 层的射线检测（`PhysicsWorld::Raycast`）
- `11-editor.md` — 编辑器 Mixer 面板（Bus 层级可视化、电平表）、AudioSource 属性面板、ReverbZone 编辑 Gizmo、音频资产预览
- `10-scripting.md` — Lua API：`Audio.Play()`, `Audio.SetBusVolume()`, `Audio.CreateReverbZone()` 等
- `13-runtime-ui.md` — UI 音效（按钮点击、菜单切换）通过 2D AudioSource（spatialBlend=0）播放
- `30-debugging.md` — 音频 Console 命令、Debug Draw 集成
- `02-core-foundation.md` — Tracy Profiler 集成（音频回调时间标记）、VFS 流式读取。注：Core Foundation 是 Audio 的依赖（见上方），此处列出说明 Audio 通过 Profiler/VFS 回调与 Core 集成
