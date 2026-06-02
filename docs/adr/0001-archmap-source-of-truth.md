# 0001 ArchMap Source Of Truth

## Status

accepted

## Context

Duct Engine 的架构文档数量已经较多，但模块之间的依赖、层级和工业化标准主要散落在散文中。
Agent 开发时容易只读局部文档，为短期目标绕开稳定身份、持久格式、层级边界等长期约束。

## Decision

ArchMap 以每个模块文档顶部 YAML front-matter 作为模块事实源，以 `docs/standards/` 作为标准账本。
`MAP.md`、`architecture.json` 和 `module-registry.md` 作为生成产物，不手写维护。

## Consequences

架构依赖、标准声明和生成索引可以进入 CI 校验。任何延后或妥协必须写成 `defers#ticket`，进入 review 视野。

代价是每个模块文档需要维护 front-matter，并在依赖变化后重新生成地图。

## Related standards & modules

- standards: stable-guid-identity, layer-discipline
- modules: tooling, architecture docs
