# 1.2 构建与维护

本次发布目标是 VRPico，入口地图为 /Game/BetweenWorlds/Maps/L_JX_WallRoom。发行包使用 Vulkan、Android ARM64、ASTC 和 PicoRoom 配置。开发包记录性能日志，发行包关闭开发用模拟输入。

## 恢复受控资源

从版本对应的受控工程恢复 Content、Build/Android、Plugins 及项目本地的工具链。插件包括 PICOOpenXR 6.1.4、B1DualGun、HissFX、MageMotionStudio、PortalRuntime 与 SplineRoadSurface。使用 UE 5.8 对应的引擎内置插件。需另外提供授权的五首音乐、音效、美术资源和片头。禁止从头显存档覆盖本仓库的十份比赛谱。核对 Tools/PICO/CompetitionCharts/sha256.txt。

1. 配置 UE 5.8、Android SDK 36、构建工具 36.0.0、NDK 27.2.12479018 和相应 JDK。脚本期望工程根目录下的 .pico-tools/jdk 和 .pico-tools/android-sdk。
2. 将获授权的固定关卡音源放入 Saved/JXV7Music/Playback。文件名见 Tools/PICO/Stage-Music.ps1。恢复其余配套资源。确认 VRPico.uproject 和 VR.uproject 均可找到依赖模块。
3. 关闭本工程的编辑器前先停止 Play 并保存。用匹配的引擎构建 VREditor Win64 Development。用普通编辑器检查开场房间、手势、选曲和关卡，退出编辑器后再构建 Android。
4. 在本机配置发行签名，保持与已发布版本一致。签名文件、密码、个人信息、日志和音频原件均不得提交到仓库。调试文件服务的 SecurityToken 已移除。Android 发布前核对包名、商店版本、显示名和插件配置。
5. 在工程根目录运行 PowerShell。先将环境变量 UE_ENGINE_ROOT 设为本机 UE 5.8 的安装根目录。

```powershell
.\Tools\PICO\Build-Android.ps1 -EngineRoot $env:UE_ENGINE_ROOT -Distribution -SkipEditorBuild -OutputDirectory "$PWD\Builds\JieXi_1.2_VibeLab\Pico"
```

主安装包为 VRPico-Android-Shipping-arm64.apk。AFS 前缀文件只与开发工具相关。用 Android 构建工具的 aapt2 dump badging 和 apksigner verify --verbose --print-certs 验证。安装目标须具备对应运行时与手势能力。测试签名与发行签名不可直接互相覆盖，切换时先独立备份存档。


## 1.2 运行配置

发行包使用 PicoRoom。请恢复与 1.2 对应的 PICOOpenXR 适配、字体、卡牌、移动场景和 MobileGeometry 中的网格。发布时使用 Android ARM64 Shipping，正式版本号 1.2，versionCode 12。PicoTrial 和开发期测试资源需单独管理。

相对于 1.1，推荐档的基础密度参数为 0.80，Space Pro 的配置参数为 0.90。运行时的实际渲染分辨率和帧率还取决于场景负载和设备策略。建议逐关核对破墙、界面交互、双手追踪、音画同步及 BOSS 战。请先备份设备存档，使用独立测试设备或模拟器验证升级流程。
