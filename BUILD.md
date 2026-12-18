# 1.0 构建与维护

本次发布目标是 VRPico，入口地图为 /Game/BetweenWorlds/Maps/L_JX_WallRoom。发行包使用 Vulkan、Android ARM64、ASTC 和 PicoRoom 配置。开发包记录性能日志，发行包关闭开发用模拟输入。

## 恢复受控资源

从版本对应的受控工程恢复 Content、Build/Android、Plugins 及项目本地的工具链。插件包括 PICOOpenXR 6.1.4、B1DualGun、HissFX、MageMotionStudio、PortalRuntime 与 SplineRoadSurface。使用 UE 5.8 对应的引擎内置插件。需另外提供授权的五首音乐、音效、美术资源和片头。禁止从头显存档覆盖本仓库的十份比赛谱。核对 Tools/PICO/CompetitionCharts/sha256.txt。

1. 配置 UE 5.8、Android SDK 36、构建工具 36.0.0、NDK 27.2.12479018 和相应 JDK。脚本期望工程根目录下的 .pico-tools/jdk 和 .pico-tools/android-sdk。
2. 将获授权的固定关卡音源放入 Saved/JXV7Music/Playback。文件名见 Tools/PICO/Stage-Music.ps1。恢复其余配套资源。确认 VRPico.uproject 和 VR.uproject 均可找到依赖模块。
3. 关闭本工程的编辑器前先停止 Play 并保存。用匹配的引擎构建 VREditor Win64 Development。用普通编辑器检查开场房间、手势、选曲和关卡，退出编辑器后再构建 Android。
4. 在本机配置发行签名，保持与已发布版本一致。签名文件、密码、个人信息、日志和音频原件均不得提交到仓库。调试文件服务的 SecurityToken 已移除。Android 发布前核对包名、商店版本、显示名和插件配置。
5. 在工程根目录运行 PowerShell。将引擎路径替换成本机路径。

```powershell
.\Tools\PICO\Build-Android.ps1 -EngineRoot 'D:\UE_5.8' -Distribution -SkipEditorBuild -OutputDirectory "$PWD\Builds\JieXi_1.0_Competition\Pico"
```

主安装包为 VRPico-Android-Shipping-arm64.apk。AFS 前缀文件只与开发工具相关。用 Android 构建工具的 aapt2 dump badging 和 apksigner verify --verbose --print-certs 验证。安装目标须具备对应运行时与手势能力。测试签名与发行签名不可直接互相覆盖，切换时先独立备份存档。

## 验证范围

桌面验证包括视口、四种拳套、顺时针入口与难度界面。移植阶段在官方模拟器以双手水元素跑完倒悬之城困难模式，在 PICO 4 Ultra 上采样开发版。提交前还需单独核查发行包冷启动、退出与恢复、全部三关及结算、持续运行、手势与权限、存档、设备兼容性、素材授权及性能。本仓库不包含设备序列号或个人成绩。
