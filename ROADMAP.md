# ParticleSim 路线图

> 原则：先补齐可验证、可回退的编辑基础设施，再扩展模拟深度与内容分发生态。每一项都给出可执行的验收命令或测试点。

## 0. 本轮已完成（P0 主体 + P1 性能基础）

### 0.1 固定时间步长、变速与单步
- [x] `ParticleSimulator::update()` 改为 60Hz 固定步长累加器：单帧时长钳制在 `0.25s`，每帧最多补 `8` 步，超出预算的积压丢弃，避免卡顿后的"死亡螺旋"。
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
cmake -S . -B build-test -DPARTICLESIM_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Debug
cmake --build build-test --parallel
ctest --test-dir build-test --output-on-failure
```

### 0.4 性能基础与观测
- [x] `step()` 复用 `m_keys` / `m_halos` / `m_doomed` 成员容器，不再每帧重新分配。
- [x] 脏标记渲染：主循环只在「模拟推进 / 视角变化 / 内容修改 / 形状预览」时调用 `publish()`；暂停且无输入时跳过整帧像素重算。
- [x] 记录 `lastStepMs()` / `lastPublishMs()`；`F3` 性能叠层显示 `STEP / PUB / CH 活跃/总数 / CELLS`。
- [x] 调色盘补齐 `Glass` 与 `Gas`，共 18 种可选材料。

## 1. 下一阶段（P1）

### 1.1 存档与编辑体验补全
- [ ] 网页版持久化：用 IDBFS 同步或浏览器下载/上传 `.psim`；当前网页版 `F5/F9` 仅写入 Emscripten 内存文件系统，刷新即丢失。
- [ ] 自动存档（退出/定时）与"最近一次会话"恢复。
- [ ] 内置场景预设面板：把 README 的盐水开关、火花塞爆燃室、铁锅晒盐做成一键载入。
- [ ] 蓝图剪贴板：框选矩形复制/粘贴/旋转，用于搭建电路与机关模块。
- [ ] 导出 PNG/GIF/WebM，便于分享作品。
- [ ] 存档格式 v2：跨字节序/跨编译器稳定（逐字段位打包替代 raw `Cell`），并保留 v1 读取兼容。

### 1.2 数据驱动材料表
- [x] 第一步：把溶解性、爆炸抛射类型、区块唤醒策略、寿命曲线类型收敛进 `MaterialInfo` 表；`flungByBlast` / `dissolves` / `usesLife` / `lifeFor` / `keepsAwake` 不再各自维护一份材料清单。
- [ ] 后续：把可燃性、导电率、相变阈值、比热等继续并入材料表，并把 `react()` 的按材料分支改为处理器注册表；新增材料时只改表与一个处理器。
- [ ] 把 `react()` 按材料拆成独立处理器，减少单函数 400 行的认知负担。
- [ ] 为材料表本身加一致性测试（每个 `Material` 恰好一条定义，行为标记与移动方式匹配）。

### 1.3 模拟深度
- [ ] 统一温度场：用逐格热扩散替代 `nearestHeat` 邻域探测，支持金属熔化、冰↔水↔蒸汽、玻璃窑炉温区。
- [ ] 压力/受限气体：爆炸与蒸汽在封闭空间产生压力，驱动活塞类机关。
- [ ] 电路元件层：绝缘体、电阻、二极管、开关、灯、传感器、定时器。
- [ ] 流体多样性：盐水密度分层、酸粘度、不同液体置换规则。

### 1.4 性能
- [ ] `publish()` 局部脏矩形重绘（当前暂停时已可跳过，运行中仍是整窗重算）。
- [ ] 区块双缓冲 + 桌面端多线程更新；Web 端评估 SIMD / pthreads（需 COOP/COEP 响应头）。
- [ ] WebAssembly Release 构建体积与帧时间基线，记录在 `docs/benchmarks.md`。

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
- 网页版 `F5/F9` 文件落在 MEMFS，刷新丢失；撤销/重做仅在当前会话内有效。
- 撤销快照按整张世界序列化：极端巨大的世界会占用较多内存（上限 32 份），后续可改为按受影响区块做增量快照。
- 未引入第三方测试框架，测试程序零外部依赖，直接以退出码 0/1 接入 CTest。
