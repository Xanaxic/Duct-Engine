# L7: Audio

## 职责

提供 3D 空间音频、音效播放和背景音乐流式播放。轻量化设计——不追求音频中间件级别的复杂度，满足通用 3D 游戏需求。

## 依赖

- `04-ecs.md` — AudioSource Component、AudioListener Component
- `06-resource.md` — 音频资源加载
- `05-scene-world.md` — 空间音频依赖 Transform（位置/朝向）

---

## 后端选择

**miniaudio**（单一头文件、MIT、跨平台、支持 3D 空间化）。

备选：SoLoud（功能更丰富但重量）。当前阶段 miniaudio 足够。

---

## Component 定义

### AudioListener

```
Component AudioListener (Singleton — 通常挂 Camera Entity):
  volume: float (0-1)
```

每帧从 Camera Entity 的位置/朝向推导 Listener 姿态。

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

### AudioMixer

```
Component AudioMixer (Singleton):
  masterVolume: float (0-1)
  groupVolumes: map<string, float>  // "SFX", "Music", "Voice"
```

---

## System 设计

### UpdateAudio

```
Stage: Update (每帧末尾)

逻辑:
  1. 读取 AudioListener 位置
  2. 遍历所有 AudioSource (state = Playing):
     a. 计算与 Listener 的距离和方向
     b. 应用距离衰减（rolloff 曲线）
     c. 空间化处理（pan + 音量）
     d. 更新对应音频引擎 SoundInstance
  3. 回收已完成的 AudioSource（loop=false 且播放完毕）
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
```

短音效（< 5s）加载为 PCM 完整缓冲，长音乐流式加载。

### 流式播放

```
AudioStream:
  source: VFS Stream Handle
  bufferSize: uint32 (如 16KB 环形缓冲)
  decodeCallback: 每 N 毫秒解码一帧数据补充缓冲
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

---

## 设计决策

| 决策 | 理由 |
|------|------|
| miniaudio 后端 | 极轻量、MIT、支持 3D 空间化、跨平台 |
| ECS Component 驱动而非单独管理器 | 统一数据模型、序列化、编辑器整合 |
| 短音效完整缓冲 + 长音乐流式 | 内存可控，播放延迟低 |
| AudioMixer 分组 | 用户可独立控制音效/音乐/语音音量 |

---

## 被依赖

- `10-scripting.md` — 脚本播放音效
- `11-editor.md` — 编辑器音频预览
