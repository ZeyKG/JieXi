# 界隙 · Between Worlds

**[下载《界隙》1.0 正式 APK（727 MB）](https://github.com/ZeyKG/JieXi-Download/releases/download/v1.0/VRPico-Android-Shipping-arm64.apk)**　·　[1.0 校验文件](https://github.com/ZeyKG/JieXi-Download/releases/download/v1.0/SHA256SUMS.txt)

**[更新包 · 下载《界隙》1.1 签名 APK（715 MB）](https://github.com/ZeyKG/JieXi-Download/releases/download/v1.1/VRPico-Android-Shipping-arm64.apk)**　·　[安装步骤、体验指引与模拟器排查](https://github.com/ZeyKG/JieXi-Download)　·　[SHA-256 校验文件](https://github.com/ZeyKG/JieXi-Download/releases/download/v1.1/SHA256SUMS.txt)

1.1 安装包可免登录下载，游戏资源已内置。Vibe Lab 初次提交的 1.0 对应的[参赛源码快照](https://github.com/ZeyKG/JieXi/tree/31f650d4d8a82d14d8c482d2494696142829129d)保持不变。

【PICO Space Program 参赛作品】伸出手，顺时针转动眼前的黑洞。第一拳落下，房间的墙壁沿着裂纹碎开，脚下仍是熟悉的地板，墙外却悬着一座倒立的城市。

《界隙》是一款用双手游玩的 MR 音乐战斗游戏。看准内外圈重合的瞬间，挥拳、双拳重击，或抬起双手挡住迎面而来的攻击。连续打出 PERFECT，让连击数字随节奏绽开色散。

在倒悬之城迎击飞车，在天体回廊挑战双枪守卫，或走进脉冲深庭，选择喜欢的音乐。普通与困难两种谱面之外，还可以为双手装备不同的元素印记，打出自己的节奏。

## 体验版本

| 参赛项 | 内容 |
| --- | --- |
| 赛道 | 沉浸式内容创作 |
| 版本 | 1.1 · Android versionCode 11 · arm64-v8a · ASTC · Shipping |
| 包名 | com.betweenworlds.jiexi |
| 开发环境 | Unreal Engine 5.8、C++、PICO OpenXR 6.1.4、Niagara、HLSL |
| 交互 | 头显、空间透视、手势追踪，单人原地体验，内置曲目无需游戏账号 |
| 内容 | 三个场景、五首预设曲、普通与困难共十份移动端谱面 |

先阅读[体验说明](PLAY.md)。在左腕设置中可切换「流畅」「推荐」「清晰」三档。初次启动使用推荐画质，战斗时由系统根据负载调整场景分辨率。判定圈和文字使用独立图层。

三关 BOSS 战放宽出拳方向判定，降低护盾遮挡，调整场景渲染并更新中文字体。五首曲目与十份参赛谱面保持不变。

1.1 发行包已在 PICO 官方模拟器由 1.0 覆盖升级，验证了冷启动、片头和「顺时针旋转黑洞」提示。PICO Space Pro 的目标为 72 FPS，实际帧率和清晰度待真机验证。

## 仓库范围

这里保留 1.1 的两份工程描述、游戏及空间交互模块、项目着色器、脱敏配置、移动端谱面和打包工具。原始音乐、模型、贴图、字体、场景和第三方插件留在受控工程内。此快照不能单独构建出完整游戏。请在获得相应素材和插件授权后按[构建与维护说明](BUILD.md)恢复依赖。

| 功能 | 代码入口 |
| --- | --- |
| 关卡流程、音乐时钟与结算 | [JXWallConcert.cpp](Source/VR/Private/JXWallConcert.cpp) |
| 黑洞旋转与选关 | [JXRiftSelect.cpp](Source/VR/Private/JXRiftSelect.cpp) |
| 手部追踪与防守姿势 | [JXGloveTracking.cpp](Source/VR/Private/JXGloveTracking.cpp) |
| 谱面与自动识曲 | [JXMusicChart.cpp](Source/VR/Private/JXMusicChart.cpp) · [JXMusicAnalysis.cpp](Source/VR/Private/JXMusicAnalysis.cpp) |
| PICO 空间适配 | [JXPicoScene](Source/JXPicoScene) · [JXMobileRoom.cpp](Source/VR/Private/JXMobileRoom.cpp) |
| 参赛谱面 | [CompetitionCharts](Tools/PICO/CompetitionCharts) |

## 创作过程与状态

创作者负责玩法、美术方向、曲目安排、逐拍调整和头显体验反馈。OpenAI Codex 辅助 C++ 开发、移植、自动测试和性能分析。PICO CLI 用于模拟器及发布准备。源码仓库保持私有。1.1 安装包可公开下载，Vibe Lab 审核结果以平台为准。
