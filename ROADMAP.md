# ParticleSim 路线图

> 原则：先补齐可验证、可回退的编辑基础设施，再扩展模拟深度与内容分发生态。每一项都给出可执行的验收命令或测试点。

## 0. 本轮已完成（P0 主体 + P1 性能基础）

### 0.1 固定时间步长、变速与单步
- [x] `ParticleSimulator::update()` 改为 60Hz 固定步长累加器：单帧时长钳制在 `0.25s`，每帧最多 `8` 步，超出预算的积压丢弃。（2026-12-27 修正：补帧循环新增 **12ms 墙钟时间盒**——本帧模拟耗时达到 12ms 即停止补帧，并把积压限制在一帧以内；修复本提交引入的重场景死亡螺旋：约 80k 粒子（沙+水+盐）场景 `a97be58` 33.9 ms/帧 → `8023b3f` 244.6 ms/帧（每帧补满 8 步）→ 修复后 34.0 ms/帧；100k 混合重场景 `8023b3f` 约 360 ms/帧 → 修复后 47 ms/帧。`4×` 轻载仍 4 步/帧、`update(10s)` 仍封顶 8 步，原有测试语义不变。）
- [x] 速度档位 `0.25× / 0.5× / 1× / 2× / 4×`（`setSpeed` / `changeSpeed`），`dt × speed` 同时驱动模拟与开场时间线。
- [x] `stepOnce()` 在暂停时也能精确推进一帧（`N` 键）；`update()` 返回本次是否跑了步，供渲染脏标记使用。
- [x] 验收：`particlesim_tests` 的 `fixed timestep and speed`、`gravity and pause` 用例。

### 0.2 存档 / 读档 / 撤销重做
- [x] 版本化二进制快照 `PSIM` v1：仅写入非空区块；区块内按 8 字节 `Cell` 做 RLE；区块键按 `(x,y)` 排序，保存结果字节级确定。
- [x] 头部包含尺寸、帧号、RNG 状态、模拟累加器、速度、视角、画笔/材料、开场时间线与字母布局；载入时逐项校验版本、数值范围、材料 ID、RLE 长度、剩余字节。
- [x] 损坏快照被拒绝且原世界不被修改（先解析到临时区块表，全部成功后再提交）。
- [x] `saveToFile` / `loadFromFile`；桌面版 `F5/F9` 读写 `SDL_GetPrefPath("ParticleSim","ParticleSim")/quick.psim`，标题栏显示 `saved / loaded / save failed / load failed`。
- [x] `Application` 维护 32 步撤销/重做历史：落笔开始、形状开始、`C` 清空、`F9` 读档前自动压栈；`Ctrl+Z` 撤销，`Ctrl+Y` / `Ctrl+Shift+Z` 重做，新操作清空 redo 栈。
- [x] 快照恢复同时回退 RNG、时钟与视角，撤销后继续模拟与原路径一致。
- [x] 验收：`save/load round trip`、`save/load empty and corruption`、`deterministic after restore`。

### 0.3 模拟内核拆库与无头测试
- [x] `particlesim_core` 静态库（`ParticleSim.cpp` + `Hud.cpp`），不依赖 SDL / Vulkan / spdlog；`ParticleSim` 可执行程序只保留 `main.cpp` + 渲染后端。
- [x] `PARTICLESIM_BUILD_TESTS`（默认 ON）+ CTest；`PARTICLESIM_BUILD_APP=OFF` 可完全跳过依赖拉取与 Vulkan 探测。
- [x] 10 组回归用例覆盖：材料元数据、重力与暂停、固定步长/变速/大帧钳制、火花烧结沙子、玻璃遇冷水淬裂、岩浆汽化、存档往返、空存档与损坏拒绝、随机编辑下的占用/锚点不变量、恢复后确定性。
- [x] `checkInvariants()`：每个区块的 `occupied`、`anchors` 与实际格数一致，无空区块残留、无非法材料 ID、像素缓冲尺寸匹配。
- [x] 验收命令：

```bash
cmake --preset headless-debug          # 等价于 cmake -S . -B output/headless-debug -DPARTICLESIM_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Debug
cmake --build --preset headless-debug --parallel
ctest --test-dir output/headless-debug --output-on-failure
```

### 0.4 性能基础与观测
- [x] `step()` 复用 `m_keys` / `m_halos` / `m_doomed` 成员容器，不再每帧重新分配。
- [x] 脏标记渲染：主循环只在「模拟推进 / 视角变化 / 内容修改 / 形状预览」时调用 `publish()`；暂停且无输入时跳过整帧像素重算。
- [x] 记录 `lastStepMs()` / `lastPublishMs()`；`F3` 性能叠层显示 `STEP / PUB / CH 活跃/总数 / CELLS`。
- [x] 调色盘补齐 `Glass` 与 `Gas`，共 18 种可选材料。

### 0.5 性能修复（2026-12-27）

- [x] **修复固定步长补帧的重场景“死亡螺旋”**（`8023b3f` 引入）：`update()` 每次最多 8 步的补帧循环在单步耗时接近/超过 16.7ms 时会正反馈放大到每帧补满 8 步。改为 12ms 墙钟时间盒——本帧步进耗时达到 12ms 即停止补帧，积压限制在一帧内；轻/中负载仍可补帧保持实时（30fps 每帧 2 步、4× 轻载 4 步/帧），重场景退化为每帧 1 步（慢动作但不卡顿）。实测：~80k 沙/水/盐 33.9ms/帧（`a97be58`）→ 244.6ms/帧（`8023b3f`）→ 34.0ms/帧（修复后）；~100k 混合重场景 8023b3f 约 360ms/帧 → 修复后 47ms/帧。
- [x] **消除 `react()` 拆分后的重复区块查找**（`51d5877` 引入）：`reactPrelude()`、`react()` 与处理器原先各自 `at(x,y)` 一次；改为 `react()` 只查一次并把 `Cell&` 传入 `reactPrelude(Cell&,int,int)` 与 `ReactHandlers::Fn = bool(*)(ParticleSimulator&,int,int,Cell&)`。100k 全沙 1× 单步 3.03ms → 2.59ms（`a97be58` 为 2.80ms）。
- [x] **消除木头/水每步的 13×13 热源邻域哈希风暴**（自 `631f348` 起存在的固有热点）：`smolderHeat()`（每个木头/油/植物每步）与 `nearestHeat()`（每个水每步）对窗口内 169 格逐格调用 `at()`，每次都是一次 `unordered_map` 查找；轮廓采样显示木头场景约 98% 的 `update()` 时间耗在 `smolderHeat → findChunk`。修复：新增 `HeatReader` 一次解析窗口覆盖的至多 2×2 个区块并直接读 `cells`（缺失区块等价于 Empty）；新增 `Chunk::hasHeat` 保守摘要（`become`/`setCell`/`moveCell`/`heatFuel`/`reactMetal`/`stepElectricity`/`explode` 置位，`step()` 末尾对置位区块精确重扫，`loadState` 时按载入内容计算），窗口内无任何 `hasHeat` 区块时两函数 O(1) 早退。实测单步：8 笔木头（radius 8，空世界）30.7ms → **1.9ms**；8 笔木头 + ~10 万沙 36.0ms → **8.9ms**；24 笔木头（radius 16）+ 沙 92.0ms → **10.8ms**；~100k 沙/水/盐混合 49.3ms → **8.5ms**。正确性：4 组火焰/岩浆/金属/爆炸/混合场景各 240–300 步的存档哈希与修改前逐字节一致，另有 4 个随机种子 × 420 次随机绘制/步进的差分模糊测试结果完全一致；`particlesim_tests` 18 组 / 376 checks 全绿。

## 1. 下一阶段（P1）

### 1.1 存档与编辑体验补全
- [x] 网页版持久化：`/data` 挂载 IDBFS，`F5` 写入 `/data/quick.psim` 后 `FS.syncfs(false)` 落盘到 IndexedDB，启动时 `FS.syncfs(true)` 回填完成才进入 `main()`，刷新后 `F9` 可读回（2026-12-27 完成，见 1.5.4）。
- [x] 导出 PNG/GIF/WebM，便于分享作品。（2026-12-27 完成：`src/Export.h/.cpp` 零依赖编码器——PNG（RGBA 8-bit、stored deflate，保留透明）、GIF89a（逐帧自适应的 256 色中位切分局部调色板、LZW、30 fps、每帧延时按真实间隔写入并携带小数余量、上限 1800 帧（约 60 秒）、NETSCAPE 无限循环）；`F6` 导出 PNG、`F7` 开始/停止 GIF、`F8` 开始/停止 WebM。WebM：网页端用浏览器 `MediaRecorder` 录制 `canvas.captureStream(10)`（含 HUD/泛光，Blob 下载）；桌面端把画布区域 RGBA 原始帧交给系统 `ffmpeg`（优先 libvpx-vp9，失败回退 libvpx/vp8，`pad` 补齐奇数尺寸），无 ffmpeg 时提示 `webm needs ffmpeg`。PNG/GIF 在桌面写入 `SDL_GetPrefPath` 下的 `particlesim.{png,gif}`，网页端以 Blob 下载同名文件。单测：PNG 分块 CRC/Adler 与像素往返、GIF LZW 往返两帧（含半透明合成与调色板）、帧上限；已在无头 Chrome 实测 F6/F7/F8 下载并用 ffmpeg 解码校验 511×402 PNG、23 帧 GIF、VP9 WebM。后续补充：录制期间画布右上角绘制闪烁红点 + `REC` 徽标（约 1 Hz 亮 0.65 s）；开始录制、停止保存成功/失败、空录制、缺少 ffmpeg 等情况在画布顶部弹出约 2.8 s 的 toast（成功绿色、失败红色）并同步标题栏；网页版 WebM 停止后轮询 MediaRecorder `onstop` 的结果（`Module._webmResult`），下载触发后 toast 由 `WEBM EXPORTING...` 切换为 `WEBM SAVED`；toast/徽标只画在展示层，不进入 PNG/GIF/桌面 WebM 帧。2026-12-27 后续修正：GIF 原为 10 fps + 固定 6×6×6 色立方/40 级灰阶调色板，颜色偏差明显且帧率低；现改为 **30 fps 墙钟采样**（容忍显示 tick 的取整误差，帧延时 3/4 cs 交替并携带小数余量，实测 2.22 s 录到 67 帧、均 30.2 fps），每帧用 **中位切分生成独立 256 色局部调色板**（5-5-5 直方图 → 选 range×count 最大盒沿最宽通道切分 → 最近色按 5-5-5 bin 缓存映射），上限 1800 帧；桌面 WebM 与网页 `captureStream(30)` 同步提升到 30 fps。单测更新：GIF 两帧不同色系逐帧色差 ≤2、64×32 渐变帧最差通道误差 ≤24、逐帧延时 3/4/3 cs 与帧上限；实测真实场景帧平均通道误差 0.09 / 最差 11。）
- [x] 存档格式 v2：跨字节序/跨编译器稳定（逐字段位打包替代 raw `Cell`），并保留 v1 读取兼容。（2026-12-27 完成：`PSIM` v2 头字段全部小端显式写出；每个 `Cell` 按字段位打包为 7 字节 55 bit（id 5 / shade 8 / life 8 / heat 8 / charge 8 / updated 1 / oilFlame 1 / waterSoak 4 / oilSoak 4 / burn 8），RLE 长度改为 LEB128 变长，保留位必须为 0、材料 ID 越界即拒绝；区块只序列化持久调度位（awake/woken/hasCharge），临时脏/躁动位不入档。`loadState` 同时接受 v1（raw 8 字节 `Cell` + u16 长度）与 v2，读取旧档后保存自动写成 v2。单测：`save format v2 golden`（样本世界 1406 字节、FNV-1a 64 = `0x8AA94D5BA95DE36F`）、`legacy v1 fixture loads`（内嵌 1658 字节 v1 样本：计数/帧号/速度/视角一致，升级后的 v2 字节与直接保存逐字节相等）、`save v2 rejects malformed cells`（保留位、零长度游程、非法材料 ID 均拒绝且不破坏当前世界）。）

### 1.2 数据驱动材料表
- [x] 第一步：把溶解性、爆炸抛射类型、区块唤醒策略、寿命曲线类型收敛进 `MaterialInfo` 表；`flungByBlast` / `dissolves` / `usesLife` / `lifeFor` / `keepsAwake` 不再各自维护一份材料清单。
- [x] 后续：把可燃性、导电率、相变阈值、比热等继续并入材料表，并把 `react()` 的按材料分支改为处理器注册表；新增材料时只改表与一个处理器。（2026-12-27 完成，见 1.5.1–1.5.2：`ignite` / `conductivity` / `meltAt` / `freezeAt` / `boilAt` / `specificHeat` / `dissolvesInto` 已入表，`kReactHandlers` 为处理器注册表；`freezeAt` 预留未用，少量局部阈值如金属引火药 135、析盐盐度 25、淬裂水温 40 仍为具名常量。）
- [x] 把 `react()` 按材料拆成独立处理器，减少单函数 400 行的认知负担。（2026-12-27 完成，见 1.5.2：`reactPrelude()` + `ReactHandlers::*`，`react()` 6 行。）
- [x] 为材料表本身加一致性测试（每个 `Material` 恰好一条定义，行为标记与移动方式匹配）。（2026-12-27 完成，见 1.5.3：`material table consistency`、`react handlers cover every material`。）

### 1.3 模拟深度
- [ ] 统一温度场：用逐格热扩散替代 `nearestHeat` 邻域探测，支持金属熔化、冰↔水↔蒸汽、玻璃窑炉温区。
- [ ] 压力/受限气体：爆炸与蒸汽在封闭空间产生压力，驱动活塞类机关。
- [ ] 电路元件层：绝缘体、电阻、二极管、开关、灯、传感器、定时器。
- [ ] 流体多样性：盐水密度分层、酸粘度、不同液体置换规则。

### 1.4 性能
- [ ] `publish()` 局部脏矩形重绘（当前暂停时已可跳过，运行中仍是整窗重算）。
- [ ] 区块双缓冲 + 桌面端多线程更新；Web 端评估 SIMD / pthreads（需 COOP/COEP 响应头）。
- [ ] WebAssembly Release 构建体积与帧时间基线，记录在 `docs/benchmarks.md`。

### 1.5 下一步执行计划（2026-12-27 规划）

> 排序依据：先做「后续每一项都要踩上去」的地基（react 拆分 + 材料表），再做本机已具备验证条件的网页版持久化，最后才是新的模拟维度（温度场/压力/电路）。工作量为人日估算，不含评审。

> 2026-12-27 执行范围：波次 1（1.5.1–1.5.3）与波次 2（1.5.4–1.5.5），均已勾选并附验收记录；波次 3（预设/蓝图/自动存档）已从本计划移除。

#### 波次 1 —— 数据驱动收口（P0，已完成 2026-12-27）

- [x] **1.5.1 材料表补行为字段**：在 `MaterialInfo` 增加 `ignite`（燃点/易燃度）、`conductivity`（导电率，0 表示绝缘）、`meltAt` / `freezeAt` / `boilAt`（相变阈值，0 表示无）、`specificHeat`、`dissolvesInto`；把 `react()` 与 `radiate()` 里硬编码的同类阈值收敛到表里。`kMaterials` 保持 `constexpr` + `static_assert` 尺寸检查。
  - 完成：`MaterialInfo` / `Phase` / `BlastKind` / `AwakeKind` / `LifeKind` 与 `infoOf()` / `materialTable()` 公开在 `ParticleSim.h`；`dissolves` 布尔改为 `dissolvesInto`（`Material::Count` 表示不溶）；旧常量 `kOilIgnition` / `kWoodIgnition` / `kPlantIgnition` / `kBake` 已删除，`heatFuel`、`smolder`、`react*`、`radiate`、`publish` 全部改读表；电导判定统一走 `conducts()`（Metal 恒导通，液体需 `life >= kBrineThreshold`）。`freezeAt` 目前全为 0（现有热模型没有凝固路径），留给后续温度场。
  - 改动：`src/ParticleSim.cpp`（表与读取点）。
  - 验收：`particlesim_tests` 原有 10 组全绿；新增 `material table consistency` 用例：`std::size(kMaterials) == Material::Count`、名称非空且唯一、`conductivity > 0` 仅 Metal/盐水类、`boilAt > 0` 仅液体、`blast/awake/life` 与 `phase` 组合合法。
- [x] **1.5.2 `react()` 拆成按材料的处理器**：新增 `ReactHandlers::Fn = bool (*)(ParticleSimulator&, int, int, Cell&)`（`using ReactFn = ReactHandlers::Fn;`）与按 `Material` 索引的 `constexpr ReactFn kReactHandlers[]`；公共前置（寿命衰减、蒸汽凝结、水冷却）留在 `reactPrelude(Cell&, int, int)`，然后 `return handler ? handler(*this, x, y, self) : false;`。每个材料一个 `reactXxx()`，现有的 `usesLife` 等表驱动标志继续生效。
  - 完成：处理器为 `ReactHandlers::sand/water/salt/…`（`friend struct ReactHandlers`，静态函数签名与 `ReactFn` 一致），表上有 `static_assert(std::size(kReactHandlers) == Material::Count)`；`react()` 现为 6 行；`ParticleSimulator::hasReactHandler()` 供测试查询。2026-12-27 性能修复：拆分初期 `reactPrelude()`、`react()`、处理器各自调用一次 `at(x,y)`（每次都是一次区块哈希查找），100k 全沙场景单步 2.72ms（`8023b3f`）→ 3.03ms；改为 `react()` 只查一次并把 `Cell&` 传给 prelude 与处理器后回到 2.59ms（`a97be58` 为 2.80ms）。
  - 改动：`src/ParticleSim.cpp`、`src/ParticleSim.h`（私有成员函数声明）。
  - 验收：原有 10 组全绿；`react()` 函数体 < 120 行（当前约 400 行）；新增 `react handlers cover every material` 用例：除 `Empty` 外每个材料处理器非空，`Empty` 为空。
- [x] **1.5.3 材料元数据一致性测试**：`tests/test_particlesim.cpp` 增加 `material table consistency` 与「随机画笔后每种新材料的 `checkInvariants`」冒烟。
  - 完成：新增 `material table consistency`、`react handlers cover every material`、`invariants for every material` 三组用例；总计 13 组 / 296 checks 全绿（`ctest --test-dir output/headless-debug` 与 `output/macOS-debug` 均通过）。

#### 波次 2 —— 网页版可用性（P0，已完成 2026-12-27；Emscripten 4.0.8）

- [x] **1.5.4 网页版存档持久化（IDBFS）**：CMake 的 `EMSCRIPTEN` 分支链接加 `-lidbfs.js` 与 `-sFORCE_FILESYSTEM=1`；`web/shell.html` 在 `Module.preRun` 中 `FS.mkdir('/data')` → `FS.mount(IDBFS, {}, '/data')` → `FS.syncfs(true, cb)` 回填已有存档；`main.cpp` 在 `__EMSCRIPTEN__` 下把 `m_SavePath` 设为 `/data/quick.psim`，`quickSave()` 成功后调用一次 `FS.syncfs(false, cb)`。降级方案（若 IDBFS 异步时序在 4.0.8 上有问题）：改为 Blob 下载 `.psim` + 隐藏 `<input type=file>` 上传，两条路都只动 `shell.html` 与 `main.cpp`。
  - 完成：4.0.8 的 `preRun` 不会等待返回的 Promise，改用 `addRunDependency('idbfs-sync')` + `FS.syncfs(true, cb)` 内 `removeRunDependency`，数据回填完成才进 `main()`；`EM_JS webSyncPersistentFilesystem()` 在 `F5` 保存成功后 `FS.syncfs(false)` 落盘。`shell.html` 另加 data-URI favicon 消除 404。
  - 验收记录（本机 macOS，`python3 -m http.server 8765 -d output/web-release`，Chrome 159 无头 + CDP 真实鼠标/键盘事件）：拖拽画笔 → `F5` 后标题 `… | saved`，`FS.readFile('/data/quick.psim')` 得 180,963 字节 / FNV `830350124`，`indexedDB.databases()` 返回 `[{name:"/data"}]`；刷新后新文档里 `FS.readFile` 同字节同哈希，标题不含 `loaded`；点击画布取得焦点后 `F9` 标题出现 `… | loaded`。桌面/无头构建与 CTest 同步复验通过。
  - 验收：`emcmake cmake --preset web-release && cmake --build --preset web-release`（等价于 `emcmake cmake -S . -B output/web-release -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build output/web-release`）；`python3 -m http.server -d output/web-release` 打开页面 → 画几笔 → 按 `F5` → 刷新 → 按 `F9`，标题显示 `loaded` 且画面与刷新前一致；`window.indexedDB.databases()` 可见 `ParticleSim` 所用库。
- [x] **1.5.5 CI 增加 Web 构建 job**：`.github/workflows/ci.yml` 新增 `web-build`：`emscripten/emsdk:4.0.8` 容器 + Ninja 构建，上传 `output/web-release/ParticleSim.{html,js,wasm}` 为 artifact。Pages 部署留到 P2 统一做。
  - 完成：job 已写入工作流（含产物非空校验后 `actions/upload-artifact@v4`）。本机用同一组命令 `emcmake cmake -S . -B output/web-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DPARTICLESIM_BUILD_TESTS=OFF && cmake --build output/web-release --parallel` 构建成功；GitHub 托管 runner 上的首次执行待推送后确认。

#### 波次 4 —— 性能与发布（P1/P2，约 4 人日）

- [ ] **1.5.10 `publish()` 局部脏矩形**：利用 `Chunk::dirty` 累积脏区块的世界包围盒，经 `canvasGrid` 映射成像素矩形后只重算该区域；视角变化/HUD 变化退化为整帧。验收：新增 `partial publish equals full publish` 测试（同一状态两种路径像素缓冲逐字节相等）；`F3` 的 `PUB` 在单点画笔下较整帧基线下降（目标 ≥ 80%，以基准为准）。
- [ ] **1.5.11 基准文档**：`docs/benchmarks.md` + `scripts/bench.sh`：Release 无头构建固定场景 3000 步，输出 `lastStepMs` / `lastPublishMs` 的 P50/P95 与 Web 端 `wasm` 体积。
- [ ] **1.5.12 P2 收尾**：根目录 `LICENSE`、README 英文版、三端桌面构建矩阵（在 1.5.6 的 web job 同一工作流里加）。

#### 不建议现在做

- 统一温度场、压力/受限气体、电路元件层：都要求在 `react()` 与 `step()` 中大量新增按材料分支，必须先完成 1.5.1–1.5.2，否则拆分成本翻倍。
- 增量快照撤销、区块多线程：等 `publish()` 局部重绘（1.5.10）做完并有基准数据后再评估。

#### 下一步建议起点

先做 **1.5.1 + 1.5.2**（同一个提交：材料表字段 + `react()` 处理器注册表 + 新测试），跑通后再起 1.5.4（Web 持久化）。

## 2. 后续阶段（P2）

- [ ] 创作工具：直线/椭圆/多边形、油漆桶填充、镜像对称、吸管。
- [ ] 中英文界面切换与材料悬浮说明/图例。
- [ ] 新手引导与可点击的推荐实验清单。
- [ ] 移动端触控（双指缩放、平移、长按绘制）。
- [x] GitHub Actions 无头测试工作流（`.github/workflows/ci.yml`，Ubuntu + Ninja + `PARTICLESIM_BUILD_APP=OFF`）。
- [ ] GitHub Actions 三端桌面构建、Emscripten 构建并部署 Pages（本地尚无 Emscripten/macOS/Linux 验证环境）。
- [ ] 根目录补充项目级 `LICENSE`（当前只有字体许可证）。
- [ ] README 英文版与逐文件目录说明。

## 3. 本轮未做 / 已知限制

- 网页版未在本机验证（当前环境未安装 Emscripten SDK）；本轮所有 CMake 改动在 Windows MinGW 桌面配置下验证，测试与核心库与平台无关。
  - 2026-12-27 复核：该限制已过时 —— 本机 macOS 已有 `emsdk`（`emcc 4.0.8`，位于 `~/dev/emsdk`），且 `output/web-release/` 下存在 `ParticleSim.{html,js,wasm}` 构建产物，1.5.4–1.5.6 可直接在本机验证与构建。
- 网页版 `F5/F9` 现在写入 IDBFS（`/data/quick.psim`，IndexedDB），刷新后仍在；无痕/禁用 IndexedDB 时退回内存文件系统（控制台警告，刷新丢失）。撤销/重做仅在当前会话内有效，撤销快照始终是 v2 字节。
- 导出限制：桌面版 WebM 依赖系统 PATH 中的 `ffmpeg`（VP9/VP8 二选一，按可用编码器回退）；网页版 WebM 依赖浏览器 `MediaRecorder`（不支持时提示 `webm unsupported`）。GIF 为 256 色有损量化（每帧独立局部调色板；与原始发布帧实测平均通道误差 0.09、98% 像素零误差）、最多 1800 帧约 60 秒、录制帧率 30 fps（应用掉帧时按实际间隔写入更长的帧延时，保证播放时长不失真）；PNG 采用未压缩 stored deflate 块，文件体积约为原始 RGBA 大小。PNG/GIF 导出的是世界画布区域（默认窗口 511×402，随启动窗口像素尺寸而定；不含 HUD 与泛光），WebM 网页版录的是整张渲染画布（含 HUD/泛光），二者取景范围不同。
- 撤销快照按整张世界序列化：极端巨大的世界会占用较多内存（上限 32 份），后续可改为按受影响区块做增量快照。
- 未引入第三方测试框架，测试程序零外部依赖，直接以退出码 0/1 接入 CTest。
