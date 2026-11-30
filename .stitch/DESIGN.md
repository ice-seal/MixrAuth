# MixrAuth × Naive UI × 宋韵影青 (Yingqing Celadon) 设计系统规范

## 1. 视觉哲学与色彩系统
严格遵循 **Naive UI 官方极简克制美学** 与宋代影青（青白瓷）配色体系，彻底移除 Tailwind CSS，全站由纯 Naive UI + ECharts 构成：

| 语义角色 | 亮色模式（宋韵影青） | 暗色模式（月映影青） |
| --- | --- | --- |
| **画布背景 (`bodyColor`)** | `#F5F7F8`（薄釉影青雾灰） | `#101014`（Naive UI 官方暗底） |
| **侧栏 / 顶栏 / 卡片 (`cardColor`)** | `#FFFFFF`（白瓷表面） | `#151519` / `#18181C` |
| **边框 (`borderColor`)** | `#E5ECEF`（`1px` 细发丝瓷边） | `rgba(255, 255, 255, 0.09)` |
| **品牌主色 (`primaryColor`)** | `#2B7A8C`（悬停 `#3A8E9F` / 按下 `#216372`） | `#5BB8C9`（悬停 `#70C7D6` / 按下 `#45A0B1`） |
| **状态色（锁定全站唯一语义）** | `success #18A058` · `info #2B7A8C` · `warning #D97706` · `error #D03050` | `success #63E2B7` · `info #5BB8C9` · `warning #F2C97D` · `error #E88080` |

## 2. 控件高度、卡片骨架与 24 列栅格标尺
- **3 档控件高度**：`28px` Small（行内操作 / 分页） / `34px` Medium（工具栏与表单默认，严禁同栏错位） / `40px` Large（登录与安装向导）。
- **圆角体系**：控件 `4px`、状态标签 `4px`（高度 `22px` 无边框柔底）、卡片与弹窗 `8px`。
- **一屏应用框架（App-Frame）**：外层 `NLayout position="absolute"` 锁死 `100dvh` 零外层原生滚动条；侧栏 `220px ↔ 64px` 可折叠持久化；列表页主表卡片采用 `flex: 1` + `<n-data-table flex-height>` 实现表头吸顶、底部分页贴底、数据行卡片内顺滑滚动。
- **卡片与双栏规范**：KPI 指标卡严格 `6+6+6+6` 等高 `112px`；图表双栏 `16+8` 等高 `286px`；业务与工作台双栏 `14+10` / 实体双列 `12+12` 均采用 `48px` Header / `flex: 1` Body / `44px` Footer 三段式等高对齐。
- **浮层宽度标尺**：确认 `NDialog 420px` · 表单 `NModal 520px` · 复杂 `NModal 680px` · 详情 `NDrawer 500px`。

## 3. 排版与工程约定
- 中文原生优先字体栈（`PingFang SC / HarmonyOS Sans SC / Microsoft YaHei`）+ 本地打包 `@fontsource-variable/jetbrains-mono` 等宽卡密/数字/代码（零外部 CDN 请求）。
- 全局接入 `zhCN` / `dateZhCN`、`NGlobalStyle`、`<head>` 首屏暗色防闪白脚本、路由顶部 `NLoadingBar` 以及 `ResizeObserver` 自适应 ECharts 图表。
