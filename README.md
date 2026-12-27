<div align="center">

# ParticleSim

**基于 C++23 和 SDL3 的无边界落沙与元素反应沙盒 · Vulkan 桌面版 / WebAssembly 网页版**

<p>
  <img src="https://img.shields.io/github/contributors/yinghaidada/ParticleSim?color=0088ff&style=for-the-badge&logo=github" alt="Contributors">
  <img src="https://img.shields.io/github/issues/yinghaidada/ParticleSim?color=4682f2&style=for-the-badge&logo=github" alt="Issues">
  <img src="https://img.shields.io/github/stars/yinghaidada/ParticleSim?color=f7bb05&style=for-the-badge&logo=github" alt="Stars">
  <img src="https://komarev.com/ghpvc/?username=ParticleSim&color=22d495&label=Views&style=for-the-badge" alt="Views">
</p>

</div>

---

`ParticleSim` 是一个聚焦**物理传热、电化学反应与涌现玩法**的实时像素落沙模拟器。世界采用无边界的动态分块网格，配合 Vulkan 半分辨率泛光与冷暖双色局部光照管线，让你可以在无限画布上用画笔与几何形状搭建锅炉、电路、电解槽、玻璃窑炉与生态盆景。

## 核心特性

- **多维元素与电化学反应链**
  - **热传导与相变**：火焰、岩浆、炙热岩石与烧红的金属会向周围辐射并传导热量；沙子受热烧结成半透明玻璃（`Glass`），滚烫玻璃遇冷水骤冷碎裂回沙；金属锅可隔着锅底把水烧开，煮沸浓盐水还会析出盐晶。
  - **导电、电解与火花塞跳弧**：电脉冲带不应期余辉沿 `Metal` 高速单向推进，断口距离另一电极 2–4 格时会自动跳出电弧；纯水通电会被电解成上浮的可燃气体（`Gas`），投入食盐溶解扩散成盐水后则会导通整池电路。
  - **生态与流体循环**：蒸汽冷却后需三格聚集才凝结回一滴纯水，避免 1:1 永动泛滥；植物（`Plant`）仅吸收根系周围的淡水向上随机分叉生长、外侧长叶、内部木质化，树干烧断后树冠随之散落。
  - **火药冲击波**：爆炸会震碎邻近玻璃，并将周围流体与粉末沿射线猛烈掀飞。
- **无限分块世界与高性能调度**
  - 世界按 `64×64` 区块按需分配（`std::unordered_map` 稀疏存储），开场以一圈正方形石框作为初始舞台并自动播放 `particleSim` 点火开场秀（点击鼠标立即接管）。
  - 内置**静止区块休眠**、**视口邻域外自动冻结**、**无支撑远端自由落体回收**与 `O(1)` 占用计数，CPU 开销只随视野内活跃反应规模变化。
  - 木头/油/水的 13×13 热源邻域查询不再逐格做区块哈希查找：窗口内的至多 2×2 个区块一次解析（`HeatReader`），每个区块维护 `hasHeat` 摘要标志（所有可能产生热源的写入路径都会置位，`step()` 末尾精确重扫清除），没有火/岩浆/余烬/烧红物体时整窗查询 O(1) 早退。
- **固定时间步长、变速与单步**
  - 模拟时钟固定为 60Hz，采用累加器 + 大帧钳制（单帧最多计入 0.25s，每次 update 最多 8 步）；补帧循环带 **12ms 墙钟时间盒**：正常负载下低帧率（如 30fps）可每帧补到 2 步保持实时，支持 `0.25× / 0.5× / 1× / 2× / 4×` 五档速度与暂停时单步执行；而当单个模拟步本身已耗时过长（重场景 ≥ 约 16.7ms/步）时自动退化为每帧只跑 1 步并丢弃积压，避免固定步长的“死亡螺旋”。
- **存档、读档与撤销重做**
  - 版本化二进制快照（`PSIM` **v2**）：只为非空区块写入；头部字段全部按小端显式序列化，单元格按字段位打包为 7 字节（55 bit：id 5 / shade 8 / life 8 / heat 8 / charge 8 / updated 1 / oilFlame 1 / waterSoak 4 / oilSoak 4 / burn 8），区块内对打包后的单元格做变长长度 RLE，键按坐标排序，字节序与编译器无关、可字节级复现；仍可读取旧版 v1（raw 8 字节 `Cell`）存档并在保存时自动升级为 v2；损坏/截断/非法版本会被拒绝且不破坏当前世界。
  - `F5` 快速存档、`F9` 快速读档；桌面版存到 `SDL_GetPrefPath("ParticleSim","ParticleSim")/quick.psim`，网页版存到 IndexedDB（IDBFS 挂载的 `/data/quick.psim`），刷新页面后仍可读回；每次落笔、形状提交、清空与读档前自动保存快照，支持 32 步撤销/重做（快照同时恢复 RNG 与模拟时钟）。
- **画布导出**
  - `F6` 把当前世界区域导出为无损 PNG（RGBA 8-bit、保留透明背景，默认窗口下为 511×402、随启动窗口像素尺寸而定，由内置无依赖编码器生成）；`F7` 开始/再按一次停止录制 **30 fps** 的动态 GIF（**每帧独立的 256 色中位切分局部调色板**，经 5-5-5 直方图量化 + 最近色缓存映射，LZW 压缩；每帧延时按真实间隔写入 3–4 cs 并携带小数余量，长时播放速度准确；上限 1800 帧约 60 秒）；`F8` 开始/停止录制 WebM（网页版用浏览器 `MediaRecorder` 录制整张渲染画布，含 HUD 与泛光；桌面版把画布区域送入系统 `ffmpeg` 编码为 VP9，缺失时给出 `webm needs ffmpeg` 提示并回退尝试 VP8）。
  - 录制反馈：录制期间画布右上角显示**闪烁红点 + `REC` 徽标**；开始录制、停止保存成功或失败都会在画布顶部弹出约 3 秒的提示条（`GIF RECORDING - F7 STOPS`、`GIF SAVED`、`WEBM EXPORTING...` → `WEBM SAVED`、`WEBM NEEDS FFMPEG` 等，失败为红色），标题栏同步显示 `exported particlesim.xxx`。红点与提示只画在屏幕像素上：GIF 与桌面 WebM 只编码世界画布（不含徽标/提示）；网页版 WebM 用 MediaRecorder 录制整张渲染画布，会把这些界面元素一并录进去。
  - 导出位置：桌面端写入 `SDL_GetPrefPath("ParticleSim","ParticleSim")/`，文件名固定为 `particlesim.png` / `particlesim.gif` / `particlesim.webm`（重复导出会覆盖）——macOS 为 `~/Library/Application Support/ParticleSim/ParticleSim/`，Linux 为 `~/.local/share/ParticleSim/ParticleSim/`，Windows 为 `%APPDATA%\ParticleSim\ParticleSim\`；桌面端保存成功后日志会打印完整路径（`exported /.../particlesim.gif`）。网页版不会落盘到 IndexedDB，而是触发浏览器下载到**默认下载目录**（同名文件由浏览器自动加序号）。GIF 上限 900 帧（10 fps 下约 90 秒），单次只允许录制一种格式。
- **无头测试与性能观测**
  - 模拟内核拆为独立 `particlesim_core` 静态库（不依赖 SDL/Vulkan），材料行为集中在 `MaterialInfo` 表（`materialTable()` / `infoOf()`），`react()` 按材料分派到 `kReactHandlers` 处理器表，`Export.h/cpp` 提供零依赖的 PNG/GIF 编码器；内置 CTest 回归测试（18 组 / 382 checks）：材料表一致性、处理器覆盖、固定时间步长、重力、火花烧结玻璃、玻璃遇冷水淬裂、岩浆汽化、PNG/GIF 往返解码（GIF 含逐帧调色板色差 ≤2、渐变帧色差 ≤24、逐帧延时）、存档往返与确定性、v2 金样字节哈希、v1 旧档读取升级、损坏输入拒绝、随机编辑与逐材料绘制下区块计数不变量。
  - `F3` 显示 `STEP / PUB / CH / CELLS` 性能叠层；暂停且无输入时跳过整帧像素重算，`step()` 复用临时容器。
- **桌面与网页后期管线、整数倍像素缩放**
  - Vulkan（桌面）和 WebGL2（网页）共用 CPU 像素缓冲，分别以输出宽高的 `1/8` 和 `1/16` 生成冷暖光照与泛光。火焰、岩浆发暖光，电弧、通电导线发冷光。
  - 支持 `1/5` 至 `16X` 整数倍像素对齐缩放（顶栏实时显示倍率），放大保持锐利正方形像素，缩小时整块采样不丢失单像素粒子。
- **画布创作工具栏**
  - 左侧常驻材料调色盘，顶部工具栏提供 **画笔（`DRAW`）**、**手型拖拽缩放（`HAND`）** 与 **形状工具（`SHAPE`）**，支持矩形/圆形、实心填充（`FILL`）/笔刷宽度描边（`STROKE`）及拖拽实时半透明预览。

---

## 环境依赖与构建指南

### 网页版（WebAssembly + WebGL2）

安装 [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html)、CMake 3.21+ 和 Ninja。启用 emsdk 环境后，进入 ParticleSim 仓库运行（已用 Emscripten 4.0.8 验证）：

```bash
# macOS / Linux：在终端加载 emsdk（Windows 使用 emsdk_env.bat）
source /path/to/emsdk/emsdk_env.sh
emcmake cmake --preset web-release
cmake --build --preset web-release
python3 -m http.server 8000 --bind 127.0.0.1 --directory output/web-release
```

（等价的显式命令：`emcmake cmake -S . -B output/web-release -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build output/web-release --parallel`。）

用支持 WebGL2 的浏览器打开 [http://127.0.0.1:8000/ParticleSim.html](http://127.0.0.1:8000/ParticleSim.html)。点击画布聚焦后即可使用鼠标、滚轮和下方列出的快捷键。网页版使用单线程，无需 Vulkan SDK 或跨源隔离配置。

部署时把 `output/web-release/` 下构建生成的 `ParticleSim.html`、`ParticleSim.js` 和 `ParticleSim.wasm` 放进同一个静态网站目录，通过 HTTP(S) 访问。服务器应以 `application/wasm` 提供 `.wasm`；直接双击 HTML 不能加载 WASM。若页面提示 WebGL2 不可用，请检查浏览器的图形加速设置。

### 桌面版（Vulkan）

项目使用 **CMake (>= 3.21)** 构建，`SDL3` 与 `spdlog` 会在首次配置时通过 CMake `FetchContent` 自动拉取并静态编译，无需手动安装；只需准备 **C++23 编译器**与 **Vulkan SDK（含 `glslangValidator` 或 `glslc`）**。

#### 1. 安装前置依赖

<details open>
<summary><b>macOS (Apple Silicon / Intel)</b></summary>

确保已安装 Xcode Command Line Tools（`xcode-select --install`），然后任选以下一种方式安装 Vulkan（通过 MoltenVK 运行于 Metal 之上）：

- **方式 A（Homebrew，轻量快捷）**：
  ```bash
  brew install cmake ninja vulkan-headers vulkan-loader molten-vk glslang
  ```
- **方式 B（LunarG 官方安装包）**：
  前往 [LunarG Vulkan SDK](https://vulkan.lunarg.com/sdk/home) 下载安装到默认的 `~/VulkanSDK/<版本>/macOS`（构建脚本与 CMake 会自动探测路径，无需手写硬编码配置）。

</details>

<details>
<summary><b>Linux (Ubuntu / Debian / Arch)</b></summary>

- **Ubuntu / Debian**：
  ```bash
  sudo apt update
  sudo apt install build-essential cmake ninja-build git pkg-config \
                   libvulkan-dev vulkan-tools glslang-tools \
                   libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libwayland-dev libxkbcommon-dev
  ```
- **Arch Linux**：
  ```bash
  sudo pacman -S base-devel cmake ninja git vulkan-icd-loader vulkan-headers glslang
  ```

</details>

<details>
<summary><b>Windows (Visual Studio / Ninja / MinGW)</b></summary>

1. 安装 [Visual Studio 2022](https://visualstudio.microsoft.com/)（勾选「使用 C++ 的桌面开发」）或支持 C++23 的 MinGW/LLVM 工具链，以及 [CMake](https://cmake.org/)。
2. 安装 [LunarG Vulkan SDK](https://vulkan.lunarg.com/sdk/home)（安装程序会自动设置 `VULKAN_SDK` 环境变量并附带 `glslangValidator`）。

</details>

---

#### 2. 克隆与编译运行

```bash
git clone https://github.com/yinghaidada/ParticleSim.git
cd ParticleSim
```

##### macOS / Linux 一键脚本
```bash
# 编译并直接启动（默认 Debug 配置，模拟热循环已启用 -O2 保持 60fps）
./build.sh --run

# 构建 Release 版本
./build.sh --release

# 清理构建缓存但保留已下载的第三方源码 (_deps)
./build.sh --clean
```

##### 通用跨平台 CMake 命令（macOS / Linux / Windows PowerShell）
```bash
cmake -S . -B output/desktop-release -DCMAKE_BUILD_TYPE=Release
cmake --build output/desktop-release --config Release --parallel
```
或使用仓库自带的 `CMakePresets.json`（需安装 `Ninja`，预设的构建目录统一为 `output/<预设名>`）：
```bash
# 桌面预设: macOS-debug / macOS-release / linux-debug / linux-release / win-debug / win-release
# 另有 headless-debug（无头测试）与 web-release（网页版，配置时需先加载 emsdk 并用 emcmake）
cmake --preset win-release
cmake --build --preset win-release
```

`./build.sh` 的默认构建目录同理：`output/macOS-debug`、`output/linux-release` 等（`BUILD_DIR=...` 可覆盖）。

> **调试提示**：运行时设置环境变量 `PARTICLESIM_VALIDATION=1` 可开启 `VK_LAYER_KHRONOS_validation` 校验层输出。

##### 无头测试（无需 SDL / Vulkan）
```bash
cmake --preset headless-debug          # 等价于 cmake -S . -B output/headless-debug -DPARTICLESIM_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Debug
cmake --build --preset headless-debug --parallel
ctest --test-dir output/headless-debug --output-on-failure
```
`-DPARTICLESIM_BUILD_APP=OFF` 会跳过第三方依赖拉取与 Vulkan 探测，只构建 `particlesim_core` 与测试程序。

### 构建产物目录（`output/`）

所有构建产物统一放在仓库根目录的 `output/` 下，已被 `.gitignore` 忽略，不会被提交；仓库根目录不再出现 `build-*` 目录。每个子目录是一套独立的 CMake 构建树（含 `CMakeCache.txt`、`_deps/` 与可执行文件），互不混用：

| 目录 | 内容 | 入口 |
| :--- | :--- | :--- |
| `output/macOS-debug`、`output/linux-release`、`output/macOS-release` … | 桌面版 `ParticleSim` 可执行文件、着色器 `.spv`、`_deps` | `./build.sh`（平台-配置命名）或 `cmake --preset macOS-release` 等 |
| `output/desktop-release`（示例名） | 手动 CMake 命令构建的桌面版 | `cmake -S . -B output/desktop-release …` |
| `output/web-release/` | 网页版 `ParticleSim.html` / `.js` / `.wasm`（可直接作为静态站点根目录） | `emcmake cmake --preset web-release` |
| `output/headless-debug/` | 无头 `particlesim_tests` 与 `libparticlesim_core.a` | `cmake --preset headless-debug` |

清理方式：

```bash
./build.sh --clean-all     # 删除 build.sh 当前的构建目录（含 _deps）
rm -rf output              # 清空全部构建产物，下次重新配置即可
```

---

## 操作与快捷键

| 操作 / 按键 | 功能说明 |
| :--- | :--- |
| **鼠标左键** | 画笔模式下绘制材料；手型模式下拖拽平移画布；形状模式下按住拖拽绘制矩形/圆形 |
| **鼠标右键** | 画笔模式下擦除；形状模式下按同样几何形状区域擦除 |
| **鼠标滚轮** | 画笔/形状模式下调整笔刷（及描边）宽度；手型模式下围绕光标整数倍缩放（`1/5` – `16X`） |
| **顶栏 `−` / `+`** | 围绕画布中心缩小 / 放大一档，保留当前工具 |
| **`[`** / **`]`** | 减小 / 增大笔刷与形状描边半径 |
| **`B`** / **`H`** / **`S`** | 切换 **画笔（Brush）** / **手型（Hand）** / **形状（Shape）** 工具 |
| **`R`** | 重置镜头位置与缩放比例，回到初始舞台视角 |
| **`1` – `0`** | 快速切换常用材料：`1` 沙、`2` 水、`3` 盐、`4` 木、`5` 火、`6` 火药、`7` 油、`8` 岩浆、`9` 酸、`0` 石头 |
| **`P`** / **`M`** / **`E`** | 切换 **植物（Plant）** / **金属（Metal）** / **电弧（Spark）** |
| **`Space`** | 暂停 / 继续物理模拟（暂停时仍可绘制、擦除与搭建结构） |
| **`N`** | 暂停状态下单步推进一帧模拟 |
| **`,` / `.`**（或 `-` / `=`） | 降低 / 提高模拟速度一档（`1/4×`、`1/2×`、`1×`、`2×`、`4×`） |
| **`F3`** | 切换性能叠层（单步耗时、发布耗时、活跃/总区块、粒子数） |
| **`F5`** / **`F9`** | 快速存档 / 快速读档（桌面版 `SDL_GetPrefPath("ParticleSim","ParticleSim")/quick.psim`；网页版 IndexedDB 内的 `/data/quick.psim`，刷新后保留） |
| **`F6`** | 导出当前画布为 `particlesim.png`（RGBA、透明背景，保留当前视角；桌面版写到用户数据目录，网页版触发浏览器下载） |
| **`F7`** | 开始 / 停止录制动态 GIF（30 fps，每帧自适应 256 色调色板，最多 1800 帧约 60 秒）：录制中画布右上角闪烁红点 + `REC`，停止时弹出 `GIF SAVED` 并导出 `particlesim.gif` |
| **`F8`** | 开始 / 停止录制 WebM：录制中同样显示红点 + `REC`，停止时弹出 `WEBM EXPORTING...` → `WEBM SAVED` 并导出 `particlesim.webm`（桌面版需要 PATH 中有 `ffmpeg`，网页版使用浏览器 MediaRecorder 并下载到默认下载目录） |
| **`Ctrl+Z`** / **`Ctrl+Y`**（或 `Ctrl+Shift+Z`） | 撤销 / 重做最近一次笔画、形状、清空或读档（最多 32 步） |
| **`C`** | 清空整张画布（可撤销） |
| **`Esc`** | 退出程序 |

---

## 材料与涌现玩法速览

### 面板可选材料
- **粉末与固体**：`Sand`（沙）、`Salt`（盐）、`Gunpowder`（火药）、`Stone`（岩石）、`Metal`（金属导体）、`Wood`（木头）、`Plant`（植物）、`Glass`（玻璃）
- **液体**：`Water`（水）、`Oil`（油）、`Lava`（高密度岩浆）、`Acid`（强酸）
- **气体与能量**：`Fire`（火焰）、`Ember`（余烬火星）、`Smoke`（烟雾）、`Steam`（水蒸气）、`Spark`（高压电弧）、`Gas`（可燃电解气）

> `Glass` 与 `Gas` 既可像其他材料一样直接从调色盘放置，也会通过下列反应自然生成。

### 反应生成材料
- **`Glass`（玻璃）**：`Sand` 经高温烘烤或被 `Spark` 闪电击中后烧结而成；耐酸耐高温，但遇冷淡水会淬裂碎回沙子，也会被爆炸震碎。
- **`Gas`（可燃电解气）**：通电 `Metal` 电极插入纯水电解、或 `Acid` 腐蚀 `Metal` 时冒出的轻质气泡；在液体中迅速上浮，遇火、余烬或电弧跳火即发生连锁爆燃。

### 推荐尝试的机关组合
1. **盐水电路开关**：用 `Metal` 在水池两侧各画一根电极，左端用 `Spark` 通电——纯水只会冒出电解 `Gas` 气泡，右侧火药安然无恙；往水里撒一把 `Salt`，待盐度扩散开后，青色电弧瞬间穿过整池盐水引爆对岸火药。
2. **火花塞气体爆燃室**：用形状工具画一个倒扣的 `Stone` 或 `Metal` 集气罩罩在纯水电解槽上方，罩顶留一对相距 3 格的 `Metal` 火花塞电极；待 `Gas` 聚满罩顶后通电跳弧，瞬间爆燃推开下方水体。
3. **铁锅烧水与晒盐**：用形状描边画一口 `Metal` 锅盛满盐水，锅底放 `Lava` 或 `Fire`；热量沿金属锅壁传导把锅烧红，隔着锅底把盐水煮沸成纯净 `Steam`，锅底析出 `Salt` 结晶。

---

## 目录结构

```text
ParticleSim/
├── assets/shaders/       # GLSL 450 着色器（全屏三角形、亮部提取、双向高斯模糊、冷暖光合成）
├── src/
│   ├── main.cpp          # SDL3 窗口循环、相机与工具状态机、输入事件映射
│   ├── ParticleSim.h/cpp # 64x64 无限区块落沙核心、元素与电化学反应、休眠与裁剪调度、PSIM v2 存档
│   ├── Export.h/cpp      # 无依赖导出编码器：PNG（stored deflate）、动态 GIF（逐帧中位切分 256 色调色板、LZW）
│   ├── Hud.h/cpp         # CPU 位图字体、左侧调色盘、顶部工具栏、形状预览与像素对齐网格计算
│   ├── logger.h          # spdlog 日志配置
│   └── render/           # Vulkan / WebGL2 渲染后端与共用呈现接口
├── tests/
│   └── test_particlesim.cpp # 无头回归测试（CTest，无需 SDL/Vulkan）
├── web/shell.html        # 网页入口模板（IDBFS 挂载与存档持久化引导）
├── .github/workflows/ci.yml # GitHub Actions：Linux 无头测试 + Emscripten 网页版构建
├── CMakeLists.txt        # 跨平台 CMake 构建定义（自动探测 Vulkan SDK 与着色器编译器）
├── CMakePresets.json     # macOS / Linux / Windows 桌面预设 + headless-debug + web-release
├── ROADMAP.md            # 分阶段路线图与完成状态
├── build.sh              # macOS / Linux 便捷构建与运行脚本（输出到 output/<平台>-<配置>）
└── output/               # 构建产物（自动生成、已被 .gitignore 忽略，见「构建产物目录」）
```
