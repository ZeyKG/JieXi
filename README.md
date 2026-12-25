# 界隙 · Between Worlds 1.2

**赛后更新**　[下载 1.2 签名 APK](https://github.com/ZeyKG/JieXi-Download/releases/download/v1.2/VRPico-Android-Shipping-arm64.apk) · [核对 SHA-256](release/artifact.sha256) · [体验说明](PLAY.md)

本分支单独保存 1.2 的源码快照。比赛提交及历史包入口保持原样。[原参赛下载页](https://github.com/ZeyKG/JieXi-Download) · [1.1 原包](https://github.com/ZeyKG/JieXi-Download/releases/tag/v1.1) · [1.0 原包](https://github.com/ZeyKG/JieXi-Download/releases/tag/v1.0)

伸手转动黑洞，跟着节拍隔空挥拳，打开房间里的另一重世界。脚下还是熟悉的地板，墙外却悬着一座倒立的城市。

《界隙》是一款用双手游玩的 MR 音乐战斗游戏。等内外圈重合，单拳出击、左右连打，或抬起双手格挡。去倒悬之城迎击飞车，在天体回廊挑战双枪守卫，也可以在自由选曲里挑一首歌，走进脉冲深庭。三个场景、五首预设曲，每首都有普通和困难两种难度。

## 版本变化

1. 选关和谱面调整支持空间触控，左右手都能拿起元素卡牌。
2. 每次开局显示节奏规则，调整判定圈与目标的对齐方式。
3. 双手握拳、拳心向内格挡。水球可直接推掌发射，增加前推幅度以减少误触。
4. 调整破墙后的场景朝向，优化倒悬之城的模型并保留车辆和楼梯轮廓。

## 运行与构建

PICO 头显，Android ARM64，Vulkan，ASTC。1.2 使用正式包名 `com.betweenworlds.jiexi`，versionCode 为 12。安装前请备份玩家存档。安装到已装同签名正式版的设备时会更新设备上的应用。

此仓库提供项目代码、着色器、配置、移动端谱面与[构建说明](BUILD.md)。美术、音乐、第三方插件及签名材料需另行提供。体验游戏可直接安装已签名的 APK。

创作者负责玩法、美术方向、曲目安排、逐拍调整与头显体验反馈。OpenAI Codex 辅助 C++ 开发、移植、自动测试和性能分析。
