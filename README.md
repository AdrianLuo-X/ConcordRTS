# ConcordRTS

ConcordRTS 是使用 C++20 开发的 RTS 引擎工程，面向《命令与征服：红色警戒 2》及《尤里的复仇》（RA2/YR）的规则、地图和资源格式。

本仓库公开作者自行编写的引擎源码、构建工具、测试代码与示例，不附带原版游戏程序或官方素材。运行所需的游戏数据由使用者自行准备。

主要 C++ 接口、配置入口和命令行工具说明见 [API 文档](API.md)。

## 功能与开发状态

源码包含遭遇战、AI、战役、局域网与互联网联机、观战、存档与联机恢复，以及规则分析、地图解析、资源读取和导出工具。遭遇战菜单可选择 Win32 或可选的 SDL3 软件窗口；Win32 大厅和选图页另可显式启用 GPU 绘制，开始战局后使用 Win32 游戏窗口。主战局默认使用软件绘制与呈现，也可显式选择 D3D11 完整帧呈现或地图 GPU 绘制。地图 GPU 路径覆盖地形、物体材质、阴影、光照与迷雾显示；资源解码、几何、地形查询、视野和模拟仍由 CPU 的原实现负责。硬件与 WARP 分别选择，`auto` 当前使用软件；地图命令索引准备可选工作线程，默认仍为同步参考算法。

独立核心构建复用实际模拟、命令、保存和恢复实现。已在 Windows Clang 和 Ubuntu 24.04.5 x86_64／Clang 18.1.3 上运行并对照推进与恢复结果。Linux 已验证文件、时钟、系统随机源和网络服务，完整 Linux 游戏窗口、音视频和 GPU 画面尚未验收。

项目仍在持续开发，不保证原版所有细节、全部战役或任意第三方 MOD 均已完整兼容。

## 更新记录

### 2026-12-27 · 低电量语音和供电恢复提示

- 为电力测试增加[语音和供电提示检查](#power-audio)，覆盖连续断电、同帧重复计算、静音和对手电网变化。

### 2026-12-27 · 多分辨率输入与回放

- 新增[点选、框选与命令回放测试](#selection-replay)，覆盖三种窗口尺寸、两档地图缩放和雷达点击。
- 核对连续下令的单位列表、命令内容与反馈，并检查松开 Ctrl 和窗口失焦后的按键状态。

### 2026-12-27 · AI 防御建筑选择

- 支持按阵营读取防御建筑优先顺序和地图覆盖，修正无武器战斗建筑的防御计数。
- 新增[防御建筑筛选和落地测试](#defense-selection)，检查建造条件、扣款和被毁后的补建。

### 2026-12-27 · 视野和雷达

- 新增[视野与雷达交叉测试](#visibility-channels)，覆盖开火揭示、雷达停电、共享视野、干扰和隐形。
- 修正观察者测试的基地车转向与结算计时，补全建筑及潜艇测试的存档信息。

### 2026-12-26 · 工业工厂折扣与控制塔出售

- 新增[工业工厂订单测试](#factory-plant-orders)，核对占领、供电不足、易主与出售时的计价和退款。
- 补充读档后出售控制塔的测试，核对步兵数量和归属。修复平地测试场景清空地形后缺少墙体存档信息的问题。

### 2026-12-26 · 支援能力充能与再次施放

- 增加[支援能力周期测试](#support-cycle)，检查首次就绪、选点预览、保护到期和再次施放。
- 超时空选点测试直接在内存中核验动画。素材表记录来源类别、内容指纹和帧数，省去本机路径和动画文件副本。

### 2026-12-26 · 间谍渗透与资金结算

- 增加[间谍资金结算测试](#spy-credits)，检查重复下令、进入和建筑被毁的先后顺序，以及途中和结算后读档时的双方余额。

### 2026-12-26 · 两栖运输与盟友载员

- 增加[两栖运输测试](#ferry-order)，按车辆实际上船的先后核对靠岸放行顺序。跨水域读档和深水卸载尝试均须保留舱单。
- 增加盟友运输用例，检查结盟前的拒载，以及结盟后车辆在船上读档、离舱时的归属。
- 本机双端测试可选用追加式进度文件，减少每步的文件替换。两端均设置 `CONCORD_PATH_CANDIDATE_LIVE_PROGRESS=journal`，并使用新的测试目录。只接收连续且以换行结束的步号，存档和最终状态仍按原方式写入。

### 2026-12-26 · 机场满位与备降

- 增加[机场满位测试](#airport-capacity)，检查四架飞机在出发机场被毁后的等待、分批占位、降落与补弹，并对照普通读档和联机快照。
- 返航测试从实际停机位置核对起飞坐标，逐步检查机位保留。组合用例切换工厂类型时刷新占用缓存，避免旧建筑的占地挡住新出口。

### 2026-12-26 · 爆炸伤害与击杀归属

- 新增[伤害结算测试](#damage-timeline)，检查同一弹头在爆心、边缘和范围外对不同装甲的伤害，分别记录驻军建筑、载具与乘员的生命值。
- 让三方单位参与连锁爆炸，逐次核对死亡时刻、击杀归属与晋升经验，并检查读档后是否重复结算。
- 本机双端测试增加可选的进度标记写法，减少等待磁盘的时间。实际存档和快照仍按原方式写入。

### 2026-12-26 · 移动射击与弹道测试

- 修复车辆行驶时炮塔反复回正，导致侧方敌人一直在射程内却无法开火的问题。敌人离开后，车辆继续执行原来的移动命令。
- 新增[射程与弹道测试](#weapon-timeline)，逐发查看武器选择、发射位置、间隔、命中与失效时刻。飞机弹药测试也会记录每次出击的弹体轨迹起点和结算位置。
- 移动射击会影响战斗结果，联机各端请使用相同版本。旧回放请使用录制时的版本播放。

### 2026-12-26 · 守点单位恢复警戒

- 修复守点单位仍在指定位置、自动攻击已经结束时，任务仍显示为攻击的问题。单位会保留守点命令，并在敌人返回时重新索敌。
- 新增[警戒与索敌测试](#guard-timeline)，分别记录轮到扫描、锁定和发射的时刻，便于判断前线单位为何迟迟没有开火。

### 2026-12-25 · 编队通行与空地混编存读

- 修复车辆在狭窄通道绕行时相向卡住的问题。车辆持续受阻后，选择绕行格时会检查同组车辆正在通过的路段。
- 修复小队中自动降落的飞行器抢占车辆落点，以及移动途中读档后队形偏移的问题。普通存档会保留符合条件的编队行进信息，缺少这些信息的旧存档仍能读取。
- 新增[编队通行测试](#group-passage)，可对照串行与并行寻路的通过顺序、停留时间和落点。联机各端请使用相同的模拟版本。

### 2026-12-24 · 单位起停和转向测试

新增[地面移动轨迹测试](#ground-motion-trace)。可分别查看步兵、履带车和轮式车的转向、占格、连续位移与停稳时刻，并比较同一路段在平地和矿地上的耗时。

### 2026-12-24 · 矿区变化和收入测试

- 新增[矿区长局测试](#mining-balance-check)，对照无人采矿与双矿车开采，记录每批卸货和不同密度的矿格数量。可以从日志重新核算收入、剩余矿量和读档续跑步数。

### 2026-12-24 · 生产扣款和出厂测试

- 新增[生产流水测试](#production-ledger-check)，按订单核对扣款、付清、放置或生成和离厂时间。覆盖资金差一元、暂停续造、取消退款、供电中断和切换主工厂。电脑支出单独记录。

### 2026-12-24 · 受损发电与维修读档

- 发电建筑受损后按生命比例供电，反应炉先计入已进驻乘员的加成。耗电建筑受损时仍按原值用电。
- 修复维修当步读档导致雷达和防空提前恢复的问题。新增[电力与生产测试](#power-grid-check)，分别检查普通和无冷却模式。联机各端请使用相同的模拟版本。

### 2026-12-24 · 遭遇战开局计时测试

- 新增[开局计时测试](#skirmish-timing-check)。在三档速度下分别检查普通和无冷却生产，记录下单、首次扣款、付款完毕和实际交付。两种模式各重复两次，12 局共 36 个订单，同一模式的逻辑事件一致。

### 2026-12-24 · 遭遇战开局与生产计时

- 增加[遭遇战对照方法](#skirmish-comparison)，列出开局条件、事件记录格式，以及无冷却和侧栏生产速率分别影响的环节。

### 2026-12-12 · Linux 原生网络与系统服务

- Ubuntu x86_64 联合构建通过 14 项测试。保留原有资源优先级和保存格式，验证便携配置、文件监视、写入失败时保留旧文件，以及进程中断后的读回与重试。
- Linux 网络服务使用 OpenSSL 3。实测 TLS 1.2 和 1.3 的证书与主机名校验、在线认证、中继及活动连接下的正常停止。局域网广播覆盖同一虚拟机内的两个进程。
- 新增 Linux 单调时钟，复用主菜单控制器验证页面切换、关闭和退出时的最后一次读取。测试使用无窗口宿主。

### 2026-12-12 · Linux x86_64 原生构建与核心检查

- 在 Ubuntu 24.04.5 LTS 上用 Clang 18.1.3 原生构建 12 个核心目标，10 项核心测试全部通过。补充 LP64、小端、SSE2、浮点运算、双线程原子操作和系统随机源检查。
- 用同一生产会话推进 800 个 tick，含 7 个命令帧和 96 次恢复后观察。权威记录、两版存档及回放与 Windows 对照逐字节一致。另有 27 份会话恢复及 22 份任务恢复输出通过校验。详见[独立核心构建](#独立核心构建)。

### 2026-11-29

- 修复 D3D11 地图绘制中侧栏建造进度的半透明合成。沿用原生查表命令和绘制顺序，按软件参考的规则逐通道截断，保留透明索引、缩放与裁剪。
- 完成 11 组带绘制的 Windows 联机对照。各组使用同一初态和命令流，覆盖软件、硬件 D3D11、WARP 及所选寻路和帧准备工作线程组合。每组执行 160 个提交 tick 和 9 次绘制，双方的权威状态、命令、账本、路径与确认存档一致。
- 核对 Windows Clang Release 的游戏、视频助手和部署来源。复验选定的 Win32／SDL3 菜单与软件参考画面，并在硬件和 WARP 上验证注入式设备移除后的恢复与资源重建。独立核心的权威状态和存档与已验证的 Ubuntu 无窗口核心对照一致。12 项联合检查与 662 项结构夹具通过。
- 完成 30 次性能采样，将可见绘制、隐藏运行、独立 GPU 读回和体素预热分别计量。所测菜单的 GPU 路径降低了 CPU 绘制耗时，所测核显的混合场景仍以软件绘制更快。默认采用软件后端。

### 2026-11-25 · 构建与跨模块回归

- 修复测试清点遗漏子目录的问题。清点工具现在跟踪 `tests/` 下的 CMake 注册声明，并结合构建目标信息识别尚未生成可执行文件的测试。开发验收映射了 656 项测试注册，662 项结构检查夹具通过。
- 用 Clang Release 完成 Windows 游戏和 x86 视频助手的干净构建与部署。选定的 68 项 Windows 回归中，67 项通过，dryheat 瞬态存档往返仍复现既有失败。另一次旧离线用例仍在 tick 0 检出超级武器子状态差异。
- Windows 独立核心的 10 项测试通过。对照 800 个 tick、7 个命令帧和 96 次恢复后观察，有画与无画运行的权威记录和三份恢复文件与已验 Ubuntu 结果逐字节一致。另有 49 份完整恢复和任务恢复文件通过跨平台对照。
- 同机复测六种负载的模拟、完整绘制和加载，并核对增量构建。模拟与完整绘制均在原复查阈值内。加载配对确认，默认会为尚未生成的单位预热体素资源，这是所测场景额外等待的主要来源。

### 2026-11-25

- 梳理游戏宿主、生产会话和模拟模块的职责。将 AI 建造规划、战术选择、征召、预留、生产及队伍推进拆到各自接口，并整理地面通行、占位、矿车与矿工移动、特殊武器和战斗状态提交。沿用既有规则、参数和固定步顺序。
- 拆分建筑深度的绘制准备、材质选择和光栅处理。将地形资源选择、颜色与深度写入、地面和表面格归属整理为可单独检查的模块，保留原绘制顺序及像素计算。
- 将地图 Base64、LCW 和 LZO1x 解码提取到共享实现，集中 VXL／HVA 元数据和帧矩阵读取。辅助 SHP 字节缓存、动画序列和特殊武器动画时序复用原资源与帧校验规则。
- 保留生产状态与本地表现的边界。世界音效的句柄、播放顺序和混音由独立会话管理，保存、回放与联机快照继续使用既有格式和提交约定。随机地图生成与战局回归各有独立入口。
- 本次开发验收覆盖 441 项职责。Windows 原有 12 组回归及 3 项移动补充检查通过，结构检查通过 662 项夹具并核对 656 项测试注册。Ubuntu 的 10 项独立核心测试通过，Windows 的软件、硬件 D3D11 和 WARP 则复核了既有验收记录。

### 2026-11-05

- 完成当前平台边界整理，将文件路径、表现时钟、输入值、菜单控制器、字体与像素表面、音频设备、传输及系统随机源通过明确接口连接原生产逻辑。Windows 原生句柄和设备操作保留在私有适配实现中。
- 提取共享生产会话，完整游戏与无窗口入口编译同一套模拟、命令、导航、战斗、经济生产、场景和保存恢复实现；整理触发器调度、视野更新、AI 状态编码与确定性哈希，保留原玩法、参数及权威更新顺序。
- 统一保存文档解析、身份校验和候选状态加载事务。本地保存、回放和网络快照复用恢复过程，设备重建在候选状态提交后执行，保留原保存格式和失败处理。
- 在 Ubuntu 24.04.5 x86_64／Clang 18.1.3 上原生构建所选核心，10 项核心测试全部通过、零跳过；完成 POSIX 原子文件、UDP／TCP 和 Linux `getrandom` 的实际检查。
- 完成真实生产推进 800 个 tick、7 个命令帧及三条恢复路线的 96 次观察。Windows 与 Linux 的权威记录、三份保存及恢复结果逐字节一致，原完整恢复与任务恢复的 49 份文件一致；当前 Windows 游戏的所选绘制运行也与无窗口核心对照一致。
- 复核 Windows 的 Win32／SDL3 遭遇战菜单、软件／硬件 D3D11／WARP 及窗口生命周期，完成所选完整画面、输入、控制器状态、故障回退和资源恢复检查。结构检查覆盖 366 项，保留 5,267 条精确基线记录，新增违规和待收紧项均为零。
- 上述结果来自本次开发验收，范围限于所选核心和 Windows 场景。完整 Linux／macOS 游戏未验；既有动画、深度及历史检查问题按原状态保留，不据此宣称全部测试、全部设备或整体性能均已通过。

### 2026-10-29

- 完成 GPU 资源预算、代际、单帧在途和设备恢复处理。资源复用、缩放及换代先等待上一帧完成，等待有时限；设备失效时保留同帧软件回退，并在可见窗口中按冷却时间和次数上限尝试重建。
- 增加 `auto` 后端选项和 `--gpu-budget-mib` 预算参数，明确记录请求后端与实际选择。`auto` 当前仍选择软件，硬件与 WARP 分开处理；GPU 载荷和 CPU 暂存分别限额，不把它们等同于整个进程或驱动的内存。
- 将地图屏幕块的命令索引准备接入有界任务执行器，复制裁剪矩形与帧、资源和设备身份。每帧最多四个任务，各自持有输入、输出和工作区，按屏幕块与原命令序号稳定合并，由原 UI 线程提交图形操作。
- 新增 `--frame-workers 0|1|2|4`。默认 `0` 保留原参考算法，`1 / 2 / 4` 使用同一预分配内核；取消、身份变化与退出均等待任务结束，过期结果只影响显示，不进入业务或音频事件队列。
- 保持原 CPU 几何、地形、视野、模拟、随机数与保存格式，完成四种线程配置的索引、完整画面和保存／回放／网络恢复对照，以及实际窗口、动态场景和资源恢复检查。
- 开发验收完成 1,438 项纯模块检查、1,287 项原生检查、27 项相关 CTest 和 66 个结构夹具检查；保留历史动画、场景深度问题及未运行范围，不表示全部注册测试或所有设备环境均已通过。
- 分开记录快照、派发、等待、合并及总体准备成本，线程扩展收益以单线程与多线程的同一内核比较。测量只覆盖这一种准备工作，不能推定整局 GPU 提速、屏幕帧率或物理输入到显示延迟；软件和零工作线程默认值保持不变。

### 2026-10-28

- 将地图绘制接入 GPU，覆盖原 TMP 索引地形、SHP／VXL 材质、阴影、世界与局部光照、辐射效果及迷雾显示，保留原调色板、remap、整数颜色精度和稳定绘制顺序。
- 增加自有地图资源、绘制命令与原生覆盖合成接口，复用现有 D3D11 呈现器；正常路径不先生成完整 CPU 地图图像，也不逐帧读回 GPU 图像参与合成。
- 保留 CPU 的原资源解码、VXL 投影、索引深度、几何命中、地形和视野权威；接入原 Reference／Point 完整 VXL 模式，保持炮身、炮塔、炮管及阴影动画的既有行为。
- 修复 CPU 地形查询破坏 GPU 地形缓存编码的问题，保持同相机缓存复用、跨区域查询、原几何深度与双重归属信息，以及软件回退时的真实 RGB 数据。
- 增加独立的 `--map-drawing` 选项、地图着色器源码和原生地图合同；保留软件默认，以及设备或分配失败时的同帧软件回退。
- 开发验收完成 616 帧完整图像对照、156 个完整窗口案例、735 项原生 GPU 合同检查、20 项相关 CTest 和 62 个结构夹具检查；这些结果覆盖所选场景，未运行全部已注册测试，既有动画及场景深度问题仍保留。
- 分别记录软件、硬件与 WARP 的 CPU 准备、上传提交、GPU 合成和窗口呈现耗时，并对照混合移动场景的模拟状态。当前测量未证明整体加速，默认路径保持不变。

### 2026-10-27

- 将 Win32 遭遇战大厅和选图页接入实际 GPU 绘制，覆盖转场、按钮、下拉选项、地图预览、位图文字和软件鼠标；复用原资源解码、控制器及输入逻辑。
- 增加有序菜单绘制命令、资源代际和同步借用接口，GPU 直接处理索引图片、调色板、字形与客户区映射；正常路径不生成 CPU 完整菜单画面，也不做逐帧 GPU 读回。
- 提供独立的菜单绘制选择和离线着色器构建；保留软件默认、显式硬件与 WARP，以及失败或进入未支持菜单页时的软件回退。战局画面仍由 CPU 绘制。
- 修复下拉菜单关闭后、下一次重绘前仍可能命中旧弹出选项的问题，补充对应控制器回归断言。
- 完成所选完整菜单的像素、输入、资源寿命和软件回退对照，补充原生光栅合同与结构检查。所选菜单的 CPU 准备耗时有所降低，当前测量不构成全引擎提速或实际屏幕帧率结论。

- 接入 Windows D3D11 完整帧呈现：地图、界面、FPS 和软件鼠标仍由 CPU 组成，再按客户区尺寸上传并显示；保留软件呈现默认值，以及显式硬件和 WARP 选择。
- 完成窗口缩放、最小化恢复、焦点切换与关闭处理；设备创建、资源或呈现失败时释放 GPU 资源，并在当前窗口会话中转回原 GDI 路径。
- 补充原生 D3D11 合同和主窗口完整画面对照，覆盖硬件、WARP、软件路径、实际 API 错误及明确的故障注入；所选完整帧颜色字节和权威状态保持一致。
- 分别记录 CPU 画面组成、上传调用、GPU 上传时间与 Present 调用时间，并记录实际采用的后端和回退原因。已完成所选可见窗口采样，现有结果不支持整体提速结论，默认选择保持不变。

- 增加可选的 SDL3 遭遇战菜单窗口，复用大厅、地图选择、槽位设置及确认、取消流程；确认后进入原 Win32 战局，默认窗口仍为 Win32。
- 提供类型化的软件窗口与事件接口，菜单通过完整软件帧接口同步呈现；补充客户区像素坐标转换、缩放、鼠标捕获、焦点与关闭处理。
- 固定 SDL3 依赖版本、源码校验与本机构建入口，按需加载程序旁的 DLL，并将依赖来源、许可与通知文件纳入部署校验。
- 完成两种窗口所选菜单场景的画面、控制器状态、输入与生命周期对照，验证确认后进入战局；扩充真实窗口合同与结构检查。当前范围仅为 Windows 上的位图遭遇战菜单，主战局绘制与菜单音频继续使用已有实现。

- 将初始寻路目标候选计算接入有界执行器，先逐项对照同步结果，再按固定消费顺序采用结果；输入和输出独立持有，失败时使用相同输入同步计算，保留原搜索、队列、随机数与逻辑预算。
- 提供 `reference / shadow / parallel` 模式与 `0 / 1 / 2 / 4` 工作数选择。普通运行默认仍为 `reference`，并行仅作用于初始候选内核，现有测量不足以支持默认提速结论。
- 提取主窗口像素视图、后台缓冲所有权及 `SoftwareFrameView / FramePresenter` 接口，交付包含地图、界面、FPS 和软件鼠标的完整软件帧。
- 保留缓存及暂停画面的场景版本，区分提交尝试与实际成功；仅在原生绘制完成后同步借出像素，保留资源不足时的原 GDI 回退路径。
- 完成所选候选顺序、完整状态与保存文本、实际保存载入、回放、切图及双进程联机对照；补充完整画面、输入、窗口生命周期与资源失败合同，扩充结构检查。
- 主战局默认呈现为 Windows GDI，字体组成仍使用私有窗口设备适配。既有矿物生成器动画及部分场景深度、地面残骸复合检查失败继续保留，所选合同通过不代表全部渲染已通过。

- 根据本项目的功能需求，重新实现 SHP 图像解码、辅助动画帧选择、恐慌反应、开火临时视野与等级视野倍率相关逻辑，保留既有玩法、规则参数和消费者接口。
- 将 SHP 帧记录、行数据范围与像素展开分开处理，保留预览和运行时的兼容策略；辅助动画集中处理帧范围、往返循环、播放节奏与整数边界。
- 整理恐慌状态的刷新、暂停和到期处理，以及开火视野的重叠、续期和保存恢复；等级视野按当前等级的能力集合应用一次倍率。
- 补充自编测试输入和边界检查，覆盖长行与截断数据、动画循环与极端整数、恐慌恢复、视野重叠及非法输入。新增辅助动画合同已接入 CMake/CTest。
- 清理相关历史外部引用、注释和诊断表述，更新接口与测试说明。

### 2026-10-26

- 补充生产循环的 CPU 模拟、绘制、GDI 提交和加载阶段计时，保存有界原始样本与分位数，增加独立的设备能力诊断和重复采样工具。
- 新增标准库实现的有界任务执行器，支持同步参考模式、受限队列和字节预算、代际失效、合作取消、单次结果领取，以及停止和线程回收。
- 将巨炮炮塔的投影面光栅化接入首个实际并行预热任务。资源选择、解码、投影、炮管处理和结果安装继续由原所有者负责，工作线程只读取独占输入并写入私有输出。
- 增加 `0 / 1 / 2 / 4 / auto` 预热工作数选择，保留普通运行默认值。队列、执行器工作区、准备输入和安装后缓存分别设限，失败时保留已验证的默认朝向。
- 完成所选并行模式的像素、阴影、材质和缓存结果对照，核对真实加载、完整画面及原模拟顺序和世界哈希；补充取消、过期结果、错误所有者、异常及会话替换检查。
- 保留执行器与光栅内核的独立合同工程和素材集成测试，扩充结构保护。独立设备探针不代表游戏已采用 GPU 绘制，局部并行验证也不代表整个模拟已经并行化。

### 2026-10-24

- 提取游戏窗口生命周期与遭遇战菜单控制器，通过类型化服务连接原窗口、输入和配置，保留同步重入、关闭清理与选择提交顺序。
- 整理菜单图像资源、Westwood 位图字体解码与文字绘制，复用既有资源搜索和缓存，明确像素、颜色、字形及借用数据的接口。
- 分离菜单 CPU 像素缓冲与 Windows GDI 后台缓冲，保留原混合、缩放、刷新和呈现路径，补充创建失败、释放重试与资源所有权检查。
- 分离菜单音乐策略与 Windows 播放设备，保留轮询、循环重播和失败重开行为；不支持的设备明确返回失败。
- 将所选 TCP 消费者接入私有传输库，并提取联机快照会话的暂存、校验与提交状态，保留原协议和传输行为。
- 增加 `CONCORD_PORTABLE_CORE` 独立构建入口，复用实际世界、规则、联机和文件实现。Windows Clang 的 Release、Debug 核心配置各完成 10 项测试，未跳过；核心构建不创建游戏窗口或图形、音频、视频后端。
- 扩充窗口、图像、字体、像素表面、音乐、TCP 和快照的合同测试，保持运行时与普通测试各自的编译及 CRT 约定，并更新精确结构基线。

### 2026-10-23

- 提取 Bink 播放服务，集中管理解码子进程、进程间通信和自有帧像素，保留原视频协议、播放时钟、音量与停止清理行为。
- 将 LAN 大厅地图传输整理为独立状态机，通过显式输入与动作连接会话，保留原消息格式、重传、超时、完整性检查与缓存提交顺序。
- 完成本地保存、回放 Reset 与网络快照对计分、采矿、经济生产和定时炸弹状态的恢复一致性检查，补充非法 tick 与零校验值拒绝，保留原保存格式及事务提交顺序。
- 为离线能力和回放报告标注结论来源、输入方式、覆盖范围及未知项，新增可选 JSON 报告，明确区分输入事件与真实游戏运行验收。
- 增加结构防回退工具，检查模块依赖、平台类型、源码归属、测试注册和编译参数，并保留逐项审核的历史例外基线。
- 补充视频服务、地图传输、恢复一致性、离线报告与结构检查的测试源码和自编夹具。

- 将特殊机制的内嵌诊断迁到独立编译单元，保留原诊断入口、测试输入与断言。
- 提取 C4 与 Ivan 定时炸弹状态模块，通过对象事实、能力查询和事件接口连接原宿主，保留原保存格式、哈希及读取事务。
- 将寻路目标候选与受阻目标的环形回退候选整理为独立模块，保留候选顺序、截断规则，以及原搜索、队列、缓存和预算行为。
- 提取生产规则值类型与解析器，保留数值校验、默认值、配置叠加和警告顺序，并接入原游戏及工具目标。
- 为地图与地形绘制提取短期只读帧输入，集中准备资源就绪状态、光照和视野信息，保留原绘制、缓存查询与离屏视野处理时机。
- 增加定时炸弹、寻路候选、生产规则与地形帧测试源码，完成所选状态、事件、保存、候选序列及完整画面的前后对照。

### 2026-10-22

- 统一超时空传送的位置提交与生命周期通知，保留原地形判断、保存恢复及回调顺序。
- 将普通矿车、移动奴隶矿车与奴隶矿工的 AI 采矿改为显式户级经济上下文，移除临时替换玩家经济和科技状态的旧作用域。
- 提取 ComputerMining 状态的保存、读取和哈希接口，保留原保存格式、字段顺序与读取失败时状态不变的语义。
- 将每户经济收入与生产队列事务整理到独立固定步模块，保留收入、扣款、队列提交、世界交付及界面反馈的先后关系。
- 增加传送提交、经济上下文、采矿编解码与经济生产固定步测试，保留完整文本预期夹具以及保存恢复、旧新行为对照检查。
- 提取输入像素点、尺寸、矩形和 UI 毫秒时钟接口，保留原坐标比较、计时边界与调用时机。
- 将键盘准入与路由、选择编组、菜单会话、聊天文本和侧栏分页整理到类型化控制器，接回原命令与状态接口。
- 分离左右键手势、光标判断及取消与捕获处理，保留原同步重入、偏好保存和命令提交时机。
- 为导航地形提取只读查询端口和独立结果类型，保留墙、桥、岸线与地形通行判断。
- 将 TMP 类型、普通与 raw format 3 解码、资源定位及缓存整理为独立模块，绘图继续使用同一资源实现。
- 增加所选输入链、地形查询与 TMP 的独立合同和集成诊断，核对保存、命令传输与模拟消费的一致性。

### 2026-10-18

- 提取独立的席位角色判断与比赛计分模块，保留原记录、保存和哈希语义。
- 将纯计分诊断移到独立测试，继续调用生产实现。
- 提取共享 CSF、PAL、SHP 解码，明确保留各消费者的文字、颜色和格式兼容策略。
- 为地图预览增加显式资源会话、九类缓存及刷新生命周期。
- 为 CSF 和 INI 建立按消费者编译约定区分的静态库。
- 将回放事件快照拆到窄头文件，保持字段、默认值和原接口，并减少真实分析消费者的头文件依赖。

### 2026-10-17

- 将日常构建切换为 `clang-cl + Ninja`，保留显式 MSVC 参考入口，缺少工具时直接报错。
- 恢复并验证 Clang 光照处理的标量、SSE2、AVX2 路径，保留安全 CPU 分派和像素一致性检查。
- 完善游戏与视频助手的依赖检查、CRT 来源记录、部署校验及失败恢复。
- 在未安装完整 Visual Studio IDE 的 Windows 环境完成实际构建、部署，以及 12 项无需游戏素材和 4 项本机素材回归。
- 验证动态视频菜单、基本游戏操作、原生存档与载入及正常退出。

### 2026-10-14

- 完成 Clang Release x64 游戏程序与 x86 视频助手的实际编译和链接，并验证两者的跨进程通信。
- 将运行配置、命令行覆盖项与偏好保存接口整理到 `src/runtime/config/`，配置头文件与游戏窗口、模拟状态、渲染器分离。
- 新增地形原生深度计算与对应诊断代码。
- 完善 MSVC 参考构建的缓存、工具实例、架构、CRT 与 ABI 检查，部署时记录程序和运行库的 SHA-256 来源。
- 增加 Windows `clang-cl + Ninja` 配置入口与编译器合同，区分操作系统、编译前端、Microsoft ABI 和 CPU 架构。
- 增加 Windows 本地测试清单、分层执行与结果汇总入口，区分无需游戏素材的检查、本机素材检查及各类执行结果。

## 仓库内容

以下展示主要目录与常用入口：

```text
ConcordRTS/
├── src/                            引擎与运行程序源码
│   ├── core/                       基础工具与不依赖界面的数据逻辑
│   │   ├── io/                     INI、原子文件、可执行路径与保存文本
│   │   ├── security/               操作系统随机字节与平台适配
│   │   ├── determinism/            权威状态的确定性哈希基础
│   │   ├── players/                纯席位角色判断
│   │   ├── tasks/                  有界任务执行器、输入与结果所有权
│   │   └── results/                比赛计分、保存与哈希
│   ├── data/                       规则、美术、地图与战役数据库
│   │   └── rules/                  规则数据库、生产规则类型与解析
│   ├── assets/                     游戏资源格式读取、检查与导出
│   │   ├── text/                   共享 CSF 文字与 Westwood 字体解码
│   │   ├── menu/                   菜单图像值、调色板与资源接口
│   │   ├── codecs/                 PAL、SHP、TMP、地图压缩块及体素元数据解码
│   │   ├── animation/              美术动画序列和帧延迟计算
│   │   ├── sprites/                辅助 SHP 字节来源与缓存
│   │   ├── terrain/                TMP 资源定位、缓存与元数据查询
│   │   ├── preview/                地图预览、资源会话与缓存
│   │   └── video/                  视频格式、播放服务与帧通信
│   ├── world/                      世界状态、对象索引与查询
│   ├── simulation/                 战斗、移动、经济、AI 与特殊机制
│   │   ├── ai/                     AI 建造规划、战术调度、采矿和保存状态
│   │   ├── triggers/               触发器状态、调度、增援与任务保存恢复
│   │   ├── vision/                 视野系统与权威更新阶段
│   │   ├── economy/                户级经济上下文与收入固定步
│   │   ├── production/             生产队列与扣款事务
│   │   ├── abilities/              单位能力与特殊机制
│   │   │   └── unit_special/       定时炸弹状态、事件与独立诊断
│   │   ├── navigation/             导航、寻路与移动查询
│   │   │   ├── pathfinding/        寻路队列、目标候选与确定性候选任务
│   │   │   └── terrain/            导航地形类型与只读查询端口
│   │   └── superweapons/           特殊武器与传送位置提交
│   ├── runtime/                    运行时配置与游戏宿主
│   │   ├── config/                 配置类型、解析与命令行覆盖
│   │   ├── contracts/              回放事件与菜单选择数据
│   │   ├── window/                 窗口标识、生命周期与软件窗口接口
│   │   │   └── sdl3/               可选 SDL3 窗口、事件与软件呈现
│   │   ├── menu/                   主菜单、战役、遭遇战与联机控制器
│   │   ├── session/                完整游戏与无窗口入口共享的生产会话
│   │   │   ├── detail/             会话内部状态、操作与几何声明
│   │   │   ├── headless/           无窗口地图查询、资源查询与设备适配
│   │   │   └── win32/              游戏宿主的原生设备与几何适配
│   │   ├── timing/                 规则时间、宿主循环与计时器配对
│   │   ├── persistence/            保存解析、身份校验、加载事务与恢复诊断
│   │   ├── replay/                 回放封包与宿主恢复内核
│   │   ├── performance/            生产循环性能计时与诊断
│   │   ├── presentation/           完整帧、预算、设备恢复与私有呈现适配
│   │   │   └── win32/              GDI、D3D11 完整帧、菜单与地图 GPU 绘制
│   │   │       ├── MenuRaster.hlsl  自编菜单顶点／像素着色器源码
│   │   │       └── MapRaster.hlsl   自编地图顶点／像素着色器源码
│   │   └── host/                   启动检查、游戏窗口与战局宿主
│   ├── render/                     地图、单位、效果与软件／GPU 绘图接入
│   │   ├── core/                   地图绘图、短期帧输入与自有 GPU 命令资源
│   │   ├── buildings/              建筑深度、材质、光栅和辅助动画绘制
│   │   ├── terrain/                地形变体选择、瓦片光栅、深度和格归属
│   │   ├── geometry/               标准坐标、边界、命中与发射位置查询
│   │   ├── preparation/            地图屏幕块索引快照、有界任务与稳定合并
│   │   ├── voxel/                  体素绘制、巨炮光栅任务与预热生命周期
│   │   └── resources/              菜单资源接口的既有缓存实现
│   ├── ui/                         菜单、输入、HUD 与偏好保存
│   │   ├── input/                  输入值、键鼠、聊天与交互控制器
│   │   ├── time/                   UI 毫秒时钟与原计时策略
│   │   ├── values/                 与设备无关的 UI 颜色值
│   │   ├── drawing/                有序菜单命令、资源字节与代际
│   │   ├── surface/                CPU 像素缓冲与绘图操作
│   │   │   └── win32/              后台缓冲、像素借用与地图原生覆盖合成
│   │   ├── text/                   菜单位图文字与系统字体接口
│   │   ├── audio/                  菜单音乐启停与重播策略
│   │   ├── skirmish/               遭遇战菜单、软件窗口接入与原生缓冲
│   │   └── sidebar/                侧栏分页与滚轮控制
│   ├── audio/                      音频播放、空间音效与世界音频
│   │   ├── backend/                PCM、语音路径及音频设备接口
│   │   ├── events/                 菜单音效与游戏音频事件
│   │   ├── world/                  世界声音事件、播放句柄与混音会话
│   │   └── menu/                   菜单音乐设备与私有 Windows 实现
│   ├── network/                    联机协议、同步、会话与互联网服务
│   │   ├── lobby/                  大厅状态与地图传输
│   │   ├── transport/              TCP、TLS 凭据与私有平台边界
│   │   └── snapshots/              快照传输、暂存与会话提交
│   └── analysis/                   规则分析、命令行工具与报告
│       ├── reports/                能力报告与证据来源说明
│       └── sandbox/                离线模拟与回放分析
├── tests/                          按领域分组的专项测试
│   ├── fixtures/                   自编规则、地图、回放与文本预期夹具
│   │   └── offline_report_evidence/  离线报告的合成事件与规则
│   ├── assets/                     资源解码与视频服务合同测试
│   ├── infrastructure/             配置、文件、输入、窗口与菜单合同
│   │   ├── linux_core/             Linux x86_64 ABI 与生产会话检查
│   │   ├── linux_file_services/    配置、路径、资源与目录变更检查
│   │   ├── linux_ui_clock/         单调时钟与主菜单控制器检查
│   │   ├── task_executor/          有界任务执行器独立合同工程
│   │   ├── main_back_buffer/       主窗口后台缓冲合同目标
│   │   ├── frame_presenter/        Windows 软件帧提交合同目标
│   │   └── d3d11_frame_presenter/  完整帧、菜单、地图与原生覆盖合同目标
│   ├── ui/                         菜单控制器、字体与位图文字合同
│   ├── gameplay/                   战斗、生产、单位行为与机制检查
│   ├── simulation/                 AI、心灵控制和特殊武器的模块测试和对照
│   │   ├── ai/                     规划、选择、队伍状态和生产测试
│   │   └── superweapons/           核爆动画及资源时序测试
│   ├── multiplayer/                局域网、同步、快照与恢复检查
│   ├── internet/                   互联网服务、TLS 与匹配检查
│   ├── render/                     巨炮光栅内核独立合同工程
│   ├── rendering/                  绘制、深度、光照与表现检查
│   │   ├── auxiliary_animation_contract/  辅助动画的纯计算目标
│   │   └── software_frame/         完整软件帧公共合同目标
│   ├── pathfinding/                寻路与请求队列检查
│   │   └── candidate_task/         候选任务与完整队列对照目标
│   ├── rules/                      规则解析与生产规则检查
│   ├── maps/                       地图解析、地图包与随机地图检查
│   ├── campaign/                   战役、进度与影片解析检查
│   └── audio/                      音频解码、混音与反馈检查
├── tools/                          构建与开发工具源码
│   ├── Build-Game.ps1              默认 Clang 构建，兼容显式 MSVC 参考
│   ├── testing/                    测试清单、分层执行与真实窗口合同
│   ├── dependencies/               可选 SDL3 源码锁文件与本机构建脚本
│   ├── structure/                  结构检查器、精确基线与合成夹具
│   ├── toolchain/                  Clang 配置、构建、依赖与部署工具
│   │   ├── Build-WindowsClang.ps1   Clang 产品构建与部署
│   │   ├── ClangBuildSupport.ps1    缓存、产物和运行库校验
│   │   └── Configure-WindowsClang.ps1  显式工具链配置
│   ├── assets/                     资源调试与模型调整工具
│   ├── maps/                       自编地图生成工具
│   ├── benchmarks/                 移动、规模与重复性能采样工具
│   ├── diagnostics/                独立设备能力与计时诊断
│   ├── playability/                可玩性检查与结果比较工具
│   └── legacy/                     历史源码集成与迁移工具
├── samples/                        精简规则、地图与网络配置示例
│   ├── mod-extensions/             MOD 扩展示例
│   └── screen-shake/               屏幕震动示例
├── cmake/                          游戏、工具、平台与测试构建配置
│   ├── TaskExecutorContracts.cmake  执行器生产库与合同工程接入
│   ├── GrandCannonPrewarmContracts.cmake  巨炮光栅与预热库接入
│   ├── PathGoalCandidateTaskContracts.cmake  候选任务库与测试接入
│   ├── SoftwareFrameContracts.cmake  完整软件帧与呈现适配接入
│   ├── D3D11FramePresenter.cmake   私有 D3D11、离线着色器与原生合同
│   ├── Sdl3Window.cmake             可选 SDL3 软件窗口接入，默认关闭
│   ├── RunSecondWindowNative.cmake  真实菜单窗口合同执行入口
│   ├── dependencies/               第三方依赖的工具链配置
│   ├── InternetServiceTargets.cmake 互联网服务与 TLS 依赖
│   ├── CoreTargets.cmake           独立核心的实际目标与生产库
│   ├── ProductionSessionLibraries.cmake  共享生产会话与无窗口恢复入口
│   ├── CoreTestSuite.cmake         核心测试集合与串行检查入口
│   ├── RunRandomMapSmoke.cmake     随机地图生成与战局回归入口
│   ├── ProfiledLeaf.cmake          按消费者编译约定建立静态库
│   └── toolchains/                 Windows clang-cl 工具链配置
├── CMakeLists.txt                  构建入口，按序包含 cmake 配置
├── README.md                       工程、目录、构建与资源说明
├── API.md                          主要源码接口与命令行说明
├── LICENSE                         GPL 第 3 版许可全文
├── .gitattributes                  文本格式与换行约定
├── .gitignore                      本机数据与构建产物排除规则
├── 编译.cmd                        调用默认 Clang 构建入口并转发参数
└── 启动.cmd                        使用本机数据启动游戏
```

`tests/fixtures/` 和 `samples/` 中的 INI、MAP 是自编测试输入，用于验证格式、规则和地图逻辑；它们不是完整原版游戏数据包，不能替代运行素材。

源码包不包含 `RedAlert2/`、`local_data/`、`resources/`、原项目 Git 历史、历史备份、截图或已编译程序。

`tests/fixtures/` 还保留自编采矿保存输入、文本预期结果（`.expected`）和经济生产固定步夹具（`.txt`），用于按完整字节比较行为。它们是测试所需的数据，不是玩家存档或私人运行记录。

## 编译

日常入口默认使用 Windows `clang-cl + Ninja`，串行构建 Release 的 x64 游戏核心 `concord_runtime` 和独立 x86 视频助手 `BinkFrameExtractor`，随后部署到 `bin/`。无需完整 Visual Studio IDE；仍需 Microsoft ABI、标准库、CRT 和 Windows SDK。核心编译不需要 Python 或官方游戏素材。

需要：

- Windows x64，Windows PowerShell 5.1；本地测试入口另需 PowerShell 7。
- LLVM，包含 `clang-cl.exe`、`lld-link.exe`、`llvm-lib.exe` 和 `llvm-readobj.exe`。
- CMake 3.20 或更新版本、Ninja；测试使用同套 CMake 中的 CTest。
- Microsoft C++ 的 x64/x86 头文件与库、x64 CRT 分发文件，以及 Windows SDK 的头文件、库和 RC/MT 工具；完整 Windows 产品构建还需要该 SDK 的 x64 `fxc.exe`，用于离线编译菜单与地图着色器。

已验收的组合为 LLVM 22.1.3、CMake 4.3.1、Ninja 1.13.2、Microsoft 头库/CRT 14.51.36231、ABI 兼容版本 19.51.36257、Windows SDK 10.0.26100.0；测试使用 PowerShell 7.6.5。这些工具和运行库不包含在源码包中。

### 第一次构建

先准备组件，再从仓库根目录执行。新构建目录必须显式提供 Microsoft 头库根、SDK 根和版本、ABI 兼容版本；CRT 分发根可指定，也可从所选 Microsoft 组件发现。下面路径是中性示例，请按自己已安装的组件修改；版本值对应上述已验收组合：

```powershell
$toolRoot = (Resolve-Path -LiteralPath '../Toolchains').Path
$cmakeExe = "$toolRoot/CMake/bin/cmake.exe"
$ninjaExe = "$toolRoot/Ninja/ninja.exe"
$llvmRoot = "$toolRoot/LLVM"
$msvcRoot = "$toolRoot/BuildTools/VC/Tools/MSVC/14.51.36231"
$sdkRoot = "$toolRoot/WindowsSDK"
$sdkVersion = '10.0.26100.0'
$compatVersion = '19.51.36257'
$crtRoot = "$toolRoot/BuildTools/VC/Redist/MSVC/14.51.36231/x64/Microsoft.VC145.CRT"
$winPs = Join-Path $env:SystemRoot 'System32/WindowsPowerShell/v1.0/powershell.exe'

& $winPs -NoProfile -ExecutionPolicy Bypass -File .\tools\Build-Game.ps1 `
  -BuildDirectory build/clang-cl-x64-release `
  -CMakeExecutable $cmakeExe -NinjaExecutable $ninjaExe `
  -LLVMRoot $llvmRoot -MSVCRoot $msvcRoot `
  -WindowsSDKRoot $sdkRoot -WindowsSDKVersion $sdkVersion `
  -MSVCCompatibilityVersion $compatVersion -CRTRoot $crtRoot
if ($LASTEXITCODE -ne 0) { throw '构建失败，请检查本次错误信息。' }
```

CMake、Ninja、LLVM 可通过完整路径指定，或由脚本从普通终端发现。脚本不自动安装工具，不修改持久 PATH，缺失或冲突时不会回退到 MSVC。已有缓存固定源码目录、组件、架构与配置；请勿复制他机缓存，也不要在原目录中切换工具链。

完整 Windows 产品构建通过 [D3D11FramePresenter.cmake](cmake/D3D11FramePresenter.cmake) 从选定 SDK 查找 `fxc.exe`，将 [MenuRaster.hlsl](src/runtime/presentation/win32/MenuRaster.hlsl) 与 [MapRaster.hlsl](src/runtime/presentation/win32/MapRaster.hlsl) 离线编译为 Shader Model 5 顶点／像素字节码，并在构建目录生成头文件。脚本不会安装工具；找不到时会明确报错，可在 CMake 配置中用 `CONCORD_FXC_EXECUTABLE` 指定已有编译器的完整路径。生成头文件、字节码和编译器不包含在源码包中，运行时无需部署着色器编译器 DLL；独立核心构建不包含这些图形后端。

### 日常构建与部署

在默认 `build/clang-cl-x64-release/` 首次构建成功后，可双击 `编译.cmd`，或执行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\Build-Game.ps1
```

若使用其他构建目录，继续传 `-BuildDirectory` 选择该目录。日常产品构建保持 Release；Debug 测试使用单独配置的目录。Ninja 是单配置生成器，切换配置不能复用同一缓存。

`Build-Game.ps1` 调用 [Build-WindowsClang.ps1](tools/toolchain/Build-WindowsClang.ps1)，先在独立目录构建核心与视频助手，再校验架构、导入依赖、源码和文件 SHA-256，从指定 CRT 分发源准备运行库。部署会保留旧程序组备份，并在失败时恢复已有程序组；`bin/build-provenance.json` 记录来源与构建参数。

`-ValidateOnly` 只检查已有配置，不配置、构建或部署；`-StageOnly` 会构建并准备隔离产物，完成校验后不部署到 `bin/`。构建记录、阶段产物和程序均留在本机，不属于源码发布内容。

`bin/` 内的运行库来自选定的 Microsoft CRT 分发源。视频桥接源码不包含 `Binkw32.dll` 或影片数据；播放视频时由使用者自行提供本地游戏所需文件。

### 可选 SDL3 遭遇战菜单窗口

普通构建默认关闭 `CONCORD_ENABLE_SDL3_WINDOW`，无需 SDL3。要启用此窗口，先完成上面的 Clang Release 首次构建，再按 [依赖锁文件](tools/dependencies/sdl3.lock.json) 中的官方地址、版本和 SHA-256 自行准备未经修改的 SDL3 3.4.16 ZIP 与解压目录：

```text
build/dependencies/sdl3-3.4.16/SDL3-3.4.16.zip
build/dependencies/sdl3-3.4.16/SDL3-3.4.16/
```

[Build-Sdl3.ps1](tools/dependencies/Build-Sdl3.ps1) 复用已选游戏工具链，先核对压缩包和解压文件，再从源码构建依赖；它不下载或安装依赖。沿用首次构建中的工具路径变量，从仓库根目录执行：

```powershell
$gameBuild = 'build/clang-cl-x64-release'
& $winPs -NoProfile -ExecutionPolicy Bypass -File .\tools\dependencies\Build-Sdl3.ps1 -GameBuildDirectory $gameBuild
if ($LASTEXITCODE -ne 0) { throw 'SDL3 依赖构建失败。' }

& $cmakeExe -S . -B $gameBuild -DCONCORD_ENABLE_SDL3_WINDOW=ON
if ($LASTEXITCODE -ne 0) { throw 'SDL3 窗口配置失败。' }

& $winPs -NoProfile -ExecutionPolicy Bypass -File .\tools\Build-Game.ps1 -BuildDirectory $gameBuild
if ($LASTEXITCODE -ne 0) { throw '游戏构建或部署失败。' }
```

使用自定义依赖源码目录时，必须位于工程内，同时向依赖脚本传入 `-SourceDirectory`，并将 CMake 的 `CONCORD_SDL3_SOURCE_ROOT` 设为同一目录；ZIP 仍需位于该源码目录的父目录。游戏部署会校验并携带 `SDL3.dll`、`SDL3-LICENSE.txt` 和 `SDL3-NOTICES.txt`。运行时只从程序所在目录加载匹配版本的 DLL。

准备本地游戏资源后，从仓库根目录选择窗口：

```powershell
.\bin\concord_runtime.exe --skirmish-window sdl3
```

`--skirmish-window win32` 为默认选择。SDL3 入口仅接管独立的位图遭遇战菜单；确认后由既有配置映射进入 Win32 战局，取消则退出。未启用依赖或 DLL 不可用时会明确报错。菜单音频仍使用现有 Windows 设备实现，当前窗口不提供系统字体绘制、D3D、SDL Renderer、嵌入式父窗口或原生随机地图编辑器。

此仓库只包含本项目的适配源码、锁文件和构建脚本；上述第三方源码、压缩包、DLL 与本机构建记录均不随源码包分发。

### 独立核心构建

`CONCORD_PORTABLE_CORE=ON` 只创建所选生产模块及对应测试，复用完整产品使用的源码和静态库；不生成 `concord_runtime`、视频助手或菜单设备目标。Windows 配置脚本使用 `-PortableCore`，Linux 直接使用 CMake 选项。核心与完整产品、Release 与 Debug 必须分别使用独立构建目录，脚本会拒绝混用缓存。

准备好“第一次构建”示例中的工具路径变量后，从仓库根目录执行：

```powershell
$coreBuild = 'build/clang-cl-x64-core-release'
& $winPs -NoProfile -ExecutionPolicy Bypass -File .\tools\toolchain\Configure-WindowsClang.ps1 `
  -PortableCore -Architecture x64 -Configuration Release -BuildDirectory $coreBuild `
  -CMakeExecutable $cmakeExe -NinjaExecutable $ninjaExe `
  -LLVMRoot $llvmRoot -MSVCRoot $msvcRoot `
  -WindowsSDKRoot $sdkRoot -WindowsSDKVersion $sdkVersion `
  -MSVCCompatibilityVersion $compatVersion
if ($LASTEXITCODE -ne 0) { throw '核心配置失败，请检查错误信息。' }

& $cmakeExe --build $coreBuild --target concord_core_check --parallel 1
if ($LASTEXITCODE -ne 0) { throw '核心构建或测试失败，请检查错误信息。' }
```

Debug 使用 `-Configuration Debug` 和另一个目录，例如 `build/clang-cl-x64-core-debug`。`concord_core_check` 会构建所需目标并串行执行 10 项测试；缺失测试、禁用测试和跳过条件不被接受。目标与测试集合见 [CoreTargets.cmake](cmake/CoreTargets.cmake)、[CoreTestSuite.cmake](cmake/CoreTestSuite.cmake)。

核心固定集合覆盖世界确定性哈希、地图、游戏命令、比赛设置、快照传输、兼容指纹、锁步、原子文件和 LAN 传输，包含使用实际 Runtime 编译约定的生产世界哈希入口。这 10 项测试不需要官方素材。Windows 核心去掉窗口设备的默认链接，实际网络与系统随机源使用各自所需的私有系统库；Linux 使用对应的 POSIX 和系统随机源实现。

Linux 上安装好 CMake、Ninja 和 Clang 后，从源码根目录执行：

```sh
cmake -S . -B build/linux-clang-core-release -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_FLAGS="-ffp-contract=off -fno-fast-math" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG" \
  -DCONCORD_PORTABLE_CORE=ON
cmake --build build/linux-clang-core-release --target concord_core_check --parallel 1
```

原生验收使用 Ubuntu 24.04.5 x86_64 与 Clang 18.1.3。不同系统、编译器和配置使用不同构建目录，不能复用 Windows 缓存。

[ProductionSessionLibraries.cmake](cmake/ProductionSessionLibraries.cmake) 提供独立的生产会话恢复目标。它与固定的十项核心测试分别运行。

从同一源码根目录执行以下补充检查。使用 Bash、GNU coreutils、GNU findutils、sed、grep 和 libatomic，脚本从上面的构建目录读取编译器。每次使用一个尚不存在的输出目录，父目录须已存在。

```sh
cmake --build build/linux-clang-core-release --parallel 1 --target \
  concord_production_session_recovery_smoke concord_secure_bytes_contract
bash tests/infrastructure/linux_core/CheckLinuxCore.sh \
  build/linux-clang-core-release build/linux-core-results-01
```

[Linux 核心检查](tests/infrastructure/linux_core/CheckLinuxCore.sh) 先编译并执行 [ABI 测试](tests/infrastructure/linux_core/LinuxCoreAbi.cpp)，再运行系统随机源及生产会话。它使用仓库自带的测试地图，无需官方素材。输出包括原始文件清单 `files.sha256` 和移除动态进程目录名后的 `outputs.sha256`。固定 tick 报告单独核对。已有输出目录或其他源码树的构建缓存会被拒绝。

Linux 原子写入先同步临时文件，再在同一目录内重命名。父目录未单独同步，测试覆盖写入失败和进程中断，未验证断电后的目录项持久性。

### Linux 网络与系统服务

在 Ubuntu 24.04.5 LTS x86_64 上使用 Clang 18.1.3、CMake 3.28.3 和 Ninja 构建。互联网服务的 TLS 后端需要 OpenSSL 3 开发文件，实测版本为 3.0.13。源码仓库不包含外部库、证书或服务凭据。文件回归使用各自独立的目录，保留生成的样本。

```sh
cmake -S . -B build/linux-services -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_FLAGS="-ffp-contract=off -fno-fast-math" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG" \
  -DCONCORD_PORTABLE_CORE=ON -DCONCORD_LINUX_FILE_SERVICE_TESTS=ON
cmake --build build/linux-services --parallel 1 --target \
  concord_core_check concord_linux_file_service_check concord_internet_service
```

服务接受 `--config` 指定的部署配置，Linux 的 PEM 证书选择与信任规则见 [API 说明](API.md#互联网服务)。缺少 OpenSSL 3 开发文件时，独立核心仍能配置，服务不能提供 TLS。

以下独立检查把 Linux 时钟交给生产主菜单控制器，并运行原有时间策略和菜单值测试。

```sh
cmake -S tests/infrastructure/linux_ui_clock -B build/linux-ui-clock -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_FLAGS="-ffp-contract=off -fno-fast-math" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG"
cmake --build build/linux-ui-clock --parallel 1
ctest --test-dir build/linux-ui-clock --no-tests=error --output-on-failure -j 1
```

### 显式 MSVC 参考构建

已安装相应 Microsoft C++ 构建工具和 Windows SDK 时，可使用独立的参考目录：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\Build-Game.ps1 -Toolchain msvc -BuildDirectory build/msvc-reference
```

参考入口发现已有 Visual Studio 2022/2026 系列的 C++ 工具或 Build Tools，使用匹配的 Visual Studio 生成器和独立 Win32 助手子构建。CMake 版本须支持所选生成器；MSVC 和 Clang 的缓存与产物分开保存。

只需配置特定测试目录时，可使用 [Configure-WindowsClang.ps1](tools/toolchain/Configure-WindowsClang.ps1)；工具链声明见 [windows-clang-cl.cmake](cmake/toolchains/windows-clang-cl.cmake)。配置入口同样要求明确组件路径和版本。

## 准备本地资源并运行

请使用自己有权使用的本地 RA2/YR 游戏文件。完整运行通常需要原游戏 MIX 文件，以及本地准备的规则、地图和资源导出目录，例如：

```text
你的私人数据包/
├── RedAlert2/                    原游戏数据，可包含 Game/、GameMD/
└── local_data/
    ├── runtime_config.ini       本机运行配置
    ├── rulesmd.ini              本地游戏规则
    ├── artmd.ini                本地美术规则
    └── resources/
        └── mix_exports/         已准备的 MIX 资源导出目录
```

当前部分菜单与渲染入口使用 `local_data/resources/mix_exports/` 中的导出资源。本仓库没有一键完整素材导入功能；仅指定一个原版安装目录，不能保证所有菜单、地图和图像可以直接运行。

已有私人开发包的用户，可让新编译的程序读取自己的资源目录。从仓库根目录执行，并将下面的示例路径替换成实际路径：

```powershell
.\bin\concord_runtime.exe `
  --config "..\MyPrivatePack\local_data\runtime_config.ini" `
  --resource-root "..\MyPrivatePack\RedAlert2" `
  --local-data-root "..\MyPrivatePack\local_data"
```

如果旧配置中的默认地图使用了另一台电脑的绝对路径，可额外传入 `--map "你的本机地图路径"`。命令行参数会覆盖配置中的对应设置。

也可参考 `samples/runtime_config.example.ini` 创建自己的配置。相对路径按启动工作目录及引擎识别的工程根解析，并非按 INI 所在目录解析；外部私人资源建议使用绝对路径。

若把私人资源放在仓库根的 `RedAlert2/` 和 `local_data/` 下，可使用 `启动.cmd`。这些目录已被 `.gitignore` 排除，仍应在上传前核对实际文件列表。

查看运行参数：

```powershell
.\bin\concord_runtime.exe --help
```

<a id="skirmish-comparison"></a>
### 遭遇战对照方法

要查明同一个订单为何更早完成，先把开局、扣款、就绪和交付分开记录。使用自己有权使用的相同版本数据和独立测试配置，保留日常游戏设置。

1. 在标准遭遇战中选择相同的双人地图。核对地图标识和文件摘要，同名的其他模式可能使用不同地图。记录主规则、模式和地图实际生效的参数。比较不同补丁时，先选造价与建造时间系数均相同的对象。
2. 例如选美国对中等难度的苏俄电脑，各 10,000 资金，额外起始单位为零，保留基地车，关闭箱子和超级武器。指定双方起点，开局后复核实际落点、余额、电脑开关与初始供电。随机分配产生的不同开局单独记录。
3. 在 `[Skirmish]` 下设置 `NoCooldown=no`，进入大厅后再确认选项。展开基地车，第一次能建造时下单一座电厂。就绪后放置，再造一座兵营，最后训练一名步兵。重复时使用相同的相对放置格，保留单工厂、满电、资金充足和出口畅通的条件。
4. 每个速度档重复两局。给每个事件单独记一行。建筑就绪与玩家放置之间的等待、单位完成与走出工厂之间的等待分别统计。无法看到的逻辑步填“未知”，可用录像时间或单调时钟标记可见事件，注明采样间隔。暂停时间另列。

| 局次与速度档 | 订单 | 事件 | 逻辑步（可用时） | 距接单的实秒 | 余额 | 供电与出口 |
|---|---|---|---|---|---|---|
| 第 1 局，3 档 | 电厂 | 接单 | 记录当步 | 0 | 记录实际值 | 记录实际状态 |
| 同局 | 同一订单 | 首次扣款 | 记录当步 | 记录时间差 | 记录扣款后余额 | 记录实际状态 |

继续记录累计支出、就绪、放置或出厂。对比时先找第一条不同的事件，再单独改变一个条件，例如资金不足、低电、出口被占或开启无冷却。

- `[Runtime]` 中的 `FixedTickHz` 表示名义模拟频率。用步数差除以该值可得模拟秒数。有限速档的[时钟](src/runtime/timing/RuntimeGameSpeedTiming.h)另有 1.5 倍节奏系数，最高档无等待。渲染帧率不能换算成扣费时刻。
- [无冷却资格](src/runtime/session/RuntimeSessionWorld.cpp)限离线遭遇战的本地玩家。即时生产仍要满足工厂、有效速率和付款条件。电脑、战役与联机单独记录。
- 关闭无冷却后，[侧栏速率](src/runtime/session/RuntimeSessionFeedback.cpp)仍按[类别](src/runtime/session/detail/RuntimeProductionOperations.h)调整，建筑和防御乘 16，单位乘 8。倍率作用于速率，实际时长还取决于队列、资金、供电与取整。可以沿[生产队列](src/simulation/production/RuntimeProductionLanes.cpp)核对每次付款和完成条件。

<a id="skirmish-timing-check"></a>
#### 运行开局计时测试

使用含此诊断入口的 Windows 程序和 PowerShell 7。准备自己有权使用的资源、本地数据和一张标准双起点遭遇战地图。把示例中的相对路径换成自己的路径，输出目录须尚未创建。

```powershell
./tests/gameplay/Run-SkirmishProductionTiming.ps1 `
    -Runtime ./bin/concord_runtime.exe `
    -ResourceRoot ./game-data `
    -LocalDataRoot ./local_data `
    -Map ./maps/duel.map `
    -OutputDirectory ./results/opening-01
```

脚本为每局单独写入设置，固定美国与中等难度苏俄电脑的起点，双方初始资金各 10,000。测试要求电厂、兵营和步兵的造价分别为 800、500 和 200，基地附近能放置建筑，兵营可正常出兵。规则覆盖或地形不满足条件时，先看对应局的输出。

- 每档速度 1、3、5 分别以无冷却关闭、开启各运行两局。每局展开基地车，依次建电厂、兵营，再训练一名步兵，最终余额应为 8,500。
- `orders.csv` 中的 `order`、`first`、`paid` 是接单、首扣、付清的逻辑步号。`firstMs`、`paidMs` 从对应订单开始推进时计，不含暂停和队列采样。日志另列建筑放置与步兵出现的时刻。步兵出现后可能仍在走出通道。
- `baseSteps`、`sidebarSteps`、`instantSteps` 从同一份已接单的队列分别量出规则速率、侧栏速率和即时完成所需的步数。它们是引擎内的对照值。实局余额按所选模式逐步核对，重复局比较逻辑事件，实时时长单列。
- `inputs.txt` 保存程序和地图的摘要，`logs` 保留每局输出与退出码。重跑时换用新目录，先比输入和开局，再查第一笔不同的扣费。

<a id="power-audio"></a>
#### 低电量语音与供电提示

准备本地音效表、语音表和对应声音文件。在新的 PowerShell 会话中先设置 `$env:CONCORD_POWER_AUDIO_SEQUENCE = '1'`，再运行[电力与生产测试](#power-grid-check)的 `-PowerGrid` 命令，选用新的输出目录。完成后用 `$env:CONCORD_POWER_AUDIO_SEQUENCE = $null` 关闭附加检查。

开局和维修仍用每秒 30 个逻辑步。附加检查在独立电网中把本方供电切换到 99 或 100，耗电固定为 100。分别按每秒 15、30、60 个逻辑步测试，每档各测语音音量 100 和 0。

- 对手单独断电和恢复时，本方没有电网提示。
- 本方首次断电时先有 `PowerOff`，随后是 `EVA_LowPower`。同一逻辑步重复计算或持续低电量都不会重复告警。
- 恢复供电时触发 `PowerOn`。从恢复时刻计时，在满三秒前一步再次断电，告警会被抑制，维持低电到三秒时也不会补发。再次恢复后恰好满三秒断电，应重新收到两条提示。

普通和无冷却模式各自的 `*.out.txt` 应有六行 `Power audio passed`，每行包含 `hz`、`voice` 和 `checks=12`。测试分别核对事件顺序、资源选择和静音状态，只解析声音文件，不向设备播放。

<a id="selection-replay"></a>
#### 点选、框选与命令回放

左键集成测试用隐藏窗口发送鼠标和键盘消息。窗口客户区分别为 1024×768、1280×720、1920×1080，每个尺寸各测 60×30 与 90×45 像素的地图格。缩放指地图格的屏幕尺寸，与系统显示缩放分开。

在工程根目录用新的 PowerShell 会话运行。需已构建程序，并准备本地游戏资源和对应的遭遇战地图。用空的 `[Runtime]` 节启动，保留测试所需的支援能力。每次使用独立目录。

```powershell
$out = Join-Path $PWD ("results/pointer-" + [guid]::NewGuid().ToString("N"))
[void][IO.Directory]::CreateDirectory($out)
$cfg = Join-Path $out 'session.ini'
Set-Content -LiteralPath $cfg -Value '[Runtime]' -Encoding Ascii
try {
    $env:CONCORD_COMMAND_SMOKE_MAP_LEFT_POINTER_ONLY = '1'
    $env:CONCORD_MAP_LEFT_POINTER_OUTPUT = $out
    ./bin/concord_runtime.exe --command-smoke-test `
        --config $cfg --resource-root ./game-data --local-data-root ./local_data `
        --map ./local_data/resources/mix_exports/multimd/dryheat.map
    if ($LASTEXITCODE) { throw 'Pointer test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_MAP_LEFT_POINTER_ONLY = $null
    $env:CONCORD_MAP_LEFT_POINTER_OUTPUT = $null
}
```

点选单位后用右键取消，再框选并检查 Ctrl 松开和窗口失焦。对同一目标按住 Ctrl 点击，再按住 Ctrl 和 Shift 点击。测试核对强制攻击、移动攻击的顺序与单位列表，并比较即时执行和解码回放后的命令队列、模拟摘要和指令反馈。雷达点击应移动视野，保持原有选择且不下达单位命令。

成功时可见 `Viewport orders matched=18 radar jumps=18`，同时应有 `Map-left-pointer integration passed`。18 组来自六种显示组合和三条输入路径。`left-pointer-trace.txt` 内的 `windowEvent`、`command` 和 `viewport-` 行分别记录窗口消息、命令内容和交互结果。不同窗口的句柄会变化。跟踪文件含运行环境信息，仅供本地排查。

<a id="defense-selection"></a>
#### AI 防御建筑的筛选和落地

基地规划从合并后的 `[AI]` 节读取各阵营的候选顺序。盟军用 `AlliedBaseDefenses`，苏军用 `SovietBaseDefenses`，第三阵营用 `ThirdBaseDefenses`。地图可以覆盖这些列表。难度对应的数量仍由 `[General]` 中的防御数量参数决定。

特殊解锁优先。常规选择跳过不存在的建筑、无关类型和未满足建造条件的条目。列表耗尽后仍可搜索其他合格防御建筑。名单中的无武器战斗建筑也占用防御名额。联机双方需要使用相同的规则和候选顺序。

在项目根目录准备本地规则与地图，并按[开局计时测试](#skirmish-timing-check)生成普通配置。在新的 PowerShell 会话中运行以下命令。每次使用新的输出目录。

```powershell
$out = Join-Path $PWD ("results/defense-" + [guid]::NewGuid().ToString("N"))
try {
    $env:CONCORD_COMMAND_SMOKE_AI_BUILDING_TARGETS_ONLY = '1'
    $env:CONCORD_AI_DEFENSE_SELECTION_ONLY = '1'
    $env:CONCORD_AI_BUILDING_TARGETS_DIR = $out
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./local_data/resources/mix_exports/multimd/xtn04t2.map
    if ($LASTEXITCODE) { throw 'Defense selection test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_AI_BUILDING_TARGETS_ONLY = $null
    $env:CONCORD_AI_DEFENSE_SELECTION_ONLY = $null
    $env:CONCORD_AI_BUILDING_TARGETS_DIR = $null
}
```

测试在平地上分别放入空中、装甲和步兵目标，另用内存中的规则覆盖检查候选次序。查看 `Candidate` 的过滤原因、`Defense` 的可建集合和 `Placed` 的订单、实际类型、坐标和花费。可用 `construction-records.csv` 复核建造顺序。标准测试应输出 `Defense selection orders=10 mismatches=0`。敌军类别用于控制对照条件，首座防御仍按可用顺序选择。

<a id="visibility-channels"></a>
#### 分开看目标、鼠标命中、攻击和小地图

使用[开局计时测试](#skirmish-timing-check)生成的普通配置。准备本地资源和 `all01umd` 地图后，在没有其他专项开关的 PowerShell 会话里运行。测试用平地场景固定单位位置。

```powershell
$old = $env:CONCORD_COMMAND_SMOKE_VISIBILITY_CHANNELS_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_VISIBILITY_CHANNELS_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./local_data/resources/mix_exports/mapsmd03/all01umd.map
    if ($LASTEXITCODE) { throw 'Visibility test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_VISIBILITY_CHANNELS_ONLY = $old
}
```

核对输出中的 46 条采样。每轮交换两个开火点的先后次序，保存两处临时视野重叠时的状态。连续运行和读档分支都要在第 220 步失去第一处独有的视野，到第 250 步才失去交点的视野。

| 场景 | 目标可见 `visible` | 鼠标命中 `pick` | 接受攻击令 `attack` | 小地图标记 `radar` |
| --- | --- | --- | --- | --- |
| 揭示圆的边缘 | 1 | 1 | 1 | 1 |
| 雷达停电或正在启动 | 1 | 1 | 1 | 0 |
| 两处临时视野均到期，未探索 | 0 | 0 | 0 | 0 |
| 干扰范围内有盟友共享的直接视野 | 1 | 1 | 1 | 1 |
| 地形可见，目标隐形 | 0 | 0 | 0 | 0 |

`pick` 检查鼠标能否命中目标像素，不授予控制权。`attack` 核对攻击命令和目标编号，`inRange` 单列当前射程。测试直接读取侧栏标记像素。在 30 Hz 下，第 100 步恢复供电，雷达启动动画结束后第 150 步才显示标记。

<a id="factory-plant-orders"></a>
#### 核对工业工厂易主后的订单价格

先按[生产流水测试](#production-ledger-check)生成普通生产配置。选择标准造价，保留一个电脑对手。测试会在开局阶段建成两座战车工厂。示例使用自备的 `xtn04t2` 地图。请在没有其他专项测试开关的 PowerShell 会话中运行。

```powershell
$old = $env:CONCORD_COMMAND_SMOKE_FACTORY_PLANT_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_FACTORY_PLANT_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/production-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./local_data/resources/mix_exports/multimd/xtn04t2.map
    if ($LASTEXITCODE) { throw 'Factory plant test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_FACTORY_PLANT_ONLY = $old
}
```

测试先完成七笔生产订单，再将资金设为 5,000，加入两笔坦克订单。最后的 `Factory plant` 行列出原价、折后价、首笔扣款、出售收入和最终余额。

| 操作 | 已开始扣款的订单 | 等待订单的单价 |
| --- | ---: | ---: |
| 工业工厂归对手 | 尚未开工 | 700 |
| 占领工厂，降低发电量 | 525 | 525 |
| 部分扣款后失去工厂 | 525 | 700 |
| 夺回工厂 | 525 | 525 |
| 读档并出售工厂 | 525 | 700 |

分别在连续运行和读档后取消订单。先取消等待订单，再暂停并取消生产中的订单。最终余额应为 6,000，包含一次出售收入 1,000。测试还核对对手资金、双方坦克数量和两次运行的队列状态。

<a id="support-cycle"></a>
#### 核对支援能力何时可以再次施放

使用[开局计时测试](#skirmish-timing-check)生成的普通配置。在单独的 PowerShell 会话里，把资源和地图参数指向自己准备的本地数据。这里用 `all01umd` 加载地图和资源，测试单独创建场景，采用遭遇战规则。

```powershell
$powers = $env:CONCORD_COMMAND_SMOKE_SUPPORT_POWERS_ONLY
$charge = $env:CONCORD_COMMAND_SMOKE_SUPPORT_RECHARGE_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_SUPPORT_POWERS_ONLY = '1'
    $env:CONCORD_COMMAND_SMOKE_SUPPORT_RECHARGE_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./local_data/resources/mix_exports/mapsmd03/all01umd.map
    if ($LASTEXITCODE) { throw 'Support cycle test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_SUPPORT_POWERS_ONLY = $powers
    $env:CONCORD_COMMAND_SMOKE_SUPPORT_RECHARGE_ONLY = $charge
}
```

先看 `Support recharge` 行，确认施放后两秒的读档结果。再看 22 行 `Support cycle`，每项能力分别在 30 和 60 Hz 下运行。空闲充能期间只推进支援系统时钟，施放后推进实际效果直到能力退出生效状态。数值均为模拟步数。

| 能力 | 每秒步数 | 首次就绪 `first` | 保护时长 `protected` | 停电时长 `blackout` | 两次下令间隔 `reuse` |
| --- | ---: | ---: | ---: | ---: | ---: |
| 铁幕 | 30 | 9,000 | 1,500 | 0 | 9,000 |
| 铁幕 | 60 | 18,000 | 3,000 | 0 | 18,000 |
| 力场护盾 | 30 | 9,000 | 1,000 | 2,000 | 11,000 |
| 力场护盾 | 60 | 18,000 | 2,000 | 4,000 | 22,000 |

`reuse` 从接受首次施放命令开始计数。保护和充能可同时进行，力场护盾引发的停电会暂停充能。测试在就绪前一步尝试选点，确认系统拒绝提前使用，随后检查预览保持状态不变、再次施放被接受且充能归零。

<a id="spy-credits"></a>
#### 核对间谍进入建筑时的资金转移

使用[开局计时测试](#skirmish-timing-check)生成的普通离线配置。关闭无冷却，指定本地资源目录和仓库中的测试地图。间谍、仓库和转移比例由测试在内存中单独设置。

```powershell
$previous = $env:CONCORD_COMMAND_SMOKE_SPY_CREDIT_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_SPY_CREDIT_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./tests/fixtures/aircraft_motion_flat_lake.map
    if ($LASTEXITCODE) { throw 'Spy credit test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_SPY_CREDIT_ONLY = $previous
}
```

派出方起始有 100 点，仓库方有 1,003 点。向同一名间谍连续下达两次进入命令。抵达前双方余额应保持不变。进入时按仓库方余额的 25% 向下取整，一次转移 250 点。间谍被消耗后，再次尝试结算也应保持双方余额为 350 和 753。

先记录正常进入的模拟步号，再从途中存档恢复，在该步的移动处理前摧毁仓库，此时应保留间谍，转移金额为 0。另一组在同一步先进入再摧毁仓库，转移金额仍为 250。测试还会加载结算后的存档，继续核对两秒。

| 每秒模拟步数 | 途中存档 `saved` | 正常进入 `arrival` | 核对至 `checkedThrough` |
| ---: | ---: | ---: | ---: |
| 15 | 53 | 190 | 220 |
| 30 | 104 | 377 | 437 |
| 60 | 207 | 753 | 873 |

本次两轮的三行 `Spy credits` 输出一致。表中时刻和 25% 比例只适用于这个测试场景。

<a id="ferry-order"></a>
#### 核对两栖运输的装卸顺序

使用[开局计时测试](#skirmish-timing-check)生成的普通离线配置，关闭无冷却、模组和自定义模式规则。把资源目录和启动地图换成自己的本地文件。测试加载规则后在内存中布置两岸、深水区和车辆。每次运行请使用新的输出目录，单独保存临时存档。

```powershell
$exe = (Resolve-Path ./bin/concord_runtime.exe).Path
$config = (Resolve-Path ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini).Path
$resources = (Resolve-Path ./game-data).Path
$data = (Resolve-Path ./local_data).Path
$map = (Resolve-Path ./maps/start.map).Path
$folder = New-Item -ItemType Directory -Path ./results/ferry-01 -ErrorAction Stop
$log = Join-Path $folder.FullName 'ferry.txt'
$previous = $env:CONCORD_COMMAND_SMOKE_AMPHIBIOUS_TRANSPORT_ONLY
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
Push-Location $folder.FullName
try {
    $env:TEMP = $folder.FullName
    $env:TMP = $folder.FullName
    $env:CONCORD_COMMAND_SMOKE_AMPHIBIOUS_TRANSPORT_ONLY = '1'
    & $exe --command-smoke-test --config $config --resource-root $resources `
        --local-data-root $data --map $map |
        Out-File -FilePath $log -Encoding utf8 -NoClobber
    if ($LASTEXITCODE) { throw 'Ferry test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_AMPHIBIOUS_TRANSPORT_ONLY = $previous
    $env:TEMP = $oldTemp
    $env:TMP = $oldTmp
    Pop-Location
}
Select-String -Path $log -Pattern '^Ferry ', '^Allied ferry', '^Amphibious transport'
```

选中五辆车，每辆占三格，船舱共十二格。重复下达登船命令后，仍应只有四辆车预留舱位。每行 `Ferry` 记录一种船型和一种模拟频率。`in` 和 `out` 的格式都是 `车辆编号@模拟步号`，`settled` 表示全部车辆离舱且停止移动的步号。

本次三种船型在两轮测试中都按 `4 → 5 → 3 → 2` 登船，并依次离舱。比较时从当轮的 `in` 读出顺序。靠岸后每步最多放行一辆，未离舱的车仍跟随船只。

| 每秒模拟步数 | 登船步号 | 离舱步号 | 全部停稳 |
| ---: | --- | --- | ---: |
| 30 | 280、323、350、446 | 1165、1197、1228、1254 | 1279 |
| 60 | 559、645、697、888 | 2325、2387、2448、2499 | 2549 |

这些结果只适用于该场景中尺寸相同、出口条件相同的车辆。`Allied ferry` 单独检查另一方的船只。结盟前车辆不能登船，结盟后车辆在舱内读档、上岸时仍归派出方，船只仍归盟友。

<a id="airport-capacity"></a>
#### 复现机场满位时的备降

准备[开局计时测试](#skirmish-timing-check)生成的普通离线配置，关闭无冷却、模组和自定义模式规则。使用仓库提供的测试地图，将资源目录换成自己的本地目录。选择一个未使用的输出目录。

```powershell
$folder = New-Item -ItemType Directory -Path ./results/airport-01 -ErrorAction Stop
$log = Join-Path $folder.FullName 'diversion.txt'
$previous = $env:CONCORD_COMMAND_SMOKE_AIRPORT_CAPACITY_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_AIRPORT_CAPACITY_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./tests/fixtures/aircraft_motion_flat_lake.map |
        Out-File -FilePath $log -Encoding utf8 -NoClobber
    if ($LASTEXITCODE) { throw 'Airport capacity test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_AIRPORT_CAPACITY_ONLY = $previous
}
Select-String -Path $log -Pattern '^Airport diversion ', '^Airport capacity '
```

两座机场各停四架飞机。第一组奉命出击，每架发射一次后，出发机场被毁。备用机场仍停着四架飞机。测试在四架返航飞机连续等待两秒后存档，再让一架停放的飞机离场。此时只允许一架返航飞机占用空出的 2 号机位。三秒后释放其余机位。机位从 0 开始编号。

`waitTick` 是记录等待状态的模拟步号，`serviceTick` 是四架飞机都已停妥并补弹的步号。两种机场各跑三档模拟频率，本次两组的结果相同。

| 每秒模拟步数 | waitTick | serviceTick | firstPad | reloaded |
| ---: | ---: | ---: | ---: | ---: |
| 15 | 703 | 2049 | 2 | 4 |
| 30 | 1401 | 4094 | 2 | 4 |
| 60 | 2802 | 8187 | 2 | 4 |

测试以原先停放飞机的实际坐标和朝向为落点参照，逐步比较连续运行、普通读档和联机快照恢复后的飞行任务、机位和弹药。本次共完成 37,696 次配对检查。以上数值只对应这张测试地图及普通规则。

<a id="damage-timeline"></a>
#### 检查爆炸伤害和击杀归属

使用[开局计时测试](#skirmish-timing-check)生成的普通离线配置，关闭无冷却、模组和自定义模式规则。替换示例中的地图和资源路径。场景在内存中布置，存读比较也在内存中完成。

```powershell
$folder = New-Item -ItemType Directory -Path ./results/damage-01 -ErrorAction Stop
$log = Join-Path $folder.FullName 'damage.txt'
$previous = $env:CONCORD_COMMAND_SMOKE_DAMAGE_TIMELINE_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_DAMAGE_TIMELINE_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./maps/duel.map | Out-File -FilePath $log -Encoding utf8 -NoClobber
    if ($LASTEXITCODE) { throw 'Damage timeline test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_DAMAGE_TIMELINE_ONLY = $previous
}
Select-String -Path $log -Pattern '^Blast ', '^Shelter ', '^Overkill ', '^Explosion ', '^Cascade ', '^Damage timeline '
```

`Blast` 在命中当步记录直接损失，不计后续辐射。测试从规则表读取装甲系数，独立计算预期值。下表为普通规则下的观测，距离以格为单位。

| 距离 | 重甲损失 | 轻甲损失 |
| --- | ---: | ---: |
| 4 | 83 | 165 |
| 8 | 15 | 30 |

重甲目标在爆心损失 150 点，在距离爆心 9 格的测试点没有受伤。4 格处己方、盟友和敌方的重甲损失相同。另一组在 6 格处分别检查驻军建筑和载具，建筑与载具受损，两名乘员生命值保持不变。

连爆场景在第 200 步向只剩 1 点生命的目标连续施加两次致命命中，首个击杀只记一次。随后两辆车同时被炸毁，各自的爆炸又命中一个目标。按 `request` 区分爆炸，按 `cascade` 关联同一条连锁记录。`Cascade` 中每方的三个数字依次为击杀数、损失数、得分。

| 每秒模拟步数 | 首次爆炸 | 两次后续爆炸 |
| ---: | ---: | ---: |
| 15 | 201 | 202 |
| 30 | 202 | 204 |
| 60 | 204 | 208 |

测试会在命中前、弹体飞行中和结算后存读并对照连续运行的结果。本次运行的末行是 `Damage timeline comparisons=11 impacts=9 restores=12 paired=147`。

本机双端测试若因磁盘写入过慢而超时，可在两个测试进程中设置 `CONCORD_PATH_CANDIDATE_LIVE_PROGRESS=1`。每个进程先写完并关闭临时文件，再以同一文件系统内的重命名发布当前进度。保存点和终点仍使用原写法。该选项仅改变测试进程间的进度通知，默认关闭。此处用 240 步整局与第 60 步恢复的续局核对，两端以及两种写法的命令、生产、对象和路径记录一致。

<a id="weapon-timeline"></a>
#### 运行射程与弹道测试

使用[开局计时测试](#skirmish-timing-check)生成的普通离线配置。关闭无冷却、模组和自定义模式规则，用自己有权使用的地图与资源替换示例路径。测试需要包含平地的地形集，在内存中布置场景，每秒推进 30 个模拟步。

```powershell
$folder = New-Item -ItemType Directory -Path ./results/weapon-01 -ErrorAction Stop
$log = Join-Path $folder.FullName 'weapon.txt'
$previous = $env:CONCORD_COMMAND_SMOKE_WEAPON_TIMELINE_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_WEAPON_TIMELINE_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./maps/duel.map | Out-File -FilePath $log -Encoding utf8 -NoClobber
    if ($LASTEXITCODE) { throw 'Weapon timeline test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_WEAPON_TIMELINE_ONLY = $previous
}
Select-String -Path $log -Pattern '^Weapon case ', '^Launch ', '^Impact ', '^Expired ', '^Resume move ', '^Weapon timeline '
```

同一场景内，按 `id` 关联发射、命中结算与失效记录。`from` 给出模拟发射坐标，`gap` 表示与前一发相隔的模拟步数。首发的 `gap` 为 `-1`。`Impact` 记录结算位置，目标已离场时也可能在最后的瞄准点结算。

| 场景 | 本次普通规则下的观测 |
| --- | --- |
| 射程边界 | 在 5、6、17、18 格处原地准备，第 121 步离架。4 格时先后退，19 格时先前进。 |
| 移动射击 | 正前方目标在第 18 步触发开火，侧方目标在第 38 步触发开火。若敌人在第 30 步离场，炮塔在第 50 步回正，车辆继续移动。 |
| 武器切换 | 同一辆车攻击地面和空中目标时分别选用主、副武器。对地两轮连射的发射时刻是 1、7、167、173。 |
| 目标移动 | 同一组制导弹对固定目标在第 59、65 步结算，追踪沿路径横穿的目标时在第 60、66 步结算。 |

测试还覆盖地面高度差和首发后目标离场。全部通过时末行包含 `Weapon timeline cases=18 shots=25 failed=0`。

<a id="guard-timeline"></a>
#### 运行警戒与索敌测试

使用[开局计时测试](#skirmish-timing-check)生成的普通离线配置，关闭无冷却、模组和自定义模式规则。将示例路径换成自己有权使用的地图和资源，所选地形集需要包含可通行的平地。测试在内存中布置场景，每秒推进 30 个模拟步。

```powershell
$folder = New-Item -ItemType Directory -Path ./results/guard-01 -ErrorAction Stop
$log = Join-Path $folder.FullName 'guard.txt'
$previous = $env:CONCORD_COMMAND_SMOKE_GUARD_TIMELINE_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_GUARD_TIMELINE_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./maps/duel.map | Out-File -FilePath $log -Encoding utf8 -NoClobber
    if ($LASTEXITCODE) { throw 'Guard timeline test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_GUARD_TIMELINE_ONLY = $previous
}
Select-String -Path $log -Pattern '^Guard result (rear|area) ', '^Guard timeline '
```

测试交换单位创建顺序，每种场景运行两次。全部通过时末行包含 `Guard timeline cases=36 failed=0`。比较同一场的 `Candidate` 与 `Guard result` 时，可用 `id` 和 `target` 对照候选对象和首次锁定对象。手动改令后应另看实际发射目标 `launchTarget`。

- `scan` 是前线单位第一次实际扫描的时刻，`lock` 是首次选中敌人的时刻，`shot` 是第一枚弹丸的发射时刻。未发生的事件记作 `-1`。
- 在本次普通规则测试中，先创建后方 80 辆车，再创建前线单位。后方全待机、仅一辆移动和全部移动时，前线单位分别在第 24、80、8 步首次扫描，当步就锁定了目标。三种情况下首发分别在第 38、80、38 步。可用 `activeRear` 核对首次扫描时正在移动的后方车辆数。
- `area` 会让敌人先离开守区再返回。两种创建顺序下，`release` 与 `guard` 均为 97，脱离战斗时任务为 `Guard`。敌人在第 113 步返回，守点单位在第 120 步重新锁定。

<a id="group-passage"></a>
#### 运行编队通行测试

使用[开局计时测试](#skirmish-timing-check)生成的普通生产配置，关闭无冷却和模组。示例中的地图和资源目录请换成自己有权使用的文件。地图用于加载规则与地形，需要含平地、水面和桥梁的地形集。测试在内存中搭建场地，不会修改地图。

```powershell
$folder = New-Item -ItemType Directory -Path ./results/passage-01 -ErrorAction Stop
$log = Join-Path $folder.FullName 'passage.txt'
$previous = $env:CONCORD_COMMAND_SMOKE_GROUP_PASSAGE_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_GROUP_PASSAGE_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./maps/duel.map | Out-File -FilePath $log -Encoding utf8 -NoClobber
    if ($LASTEXITCODE) { throw 'Group passage test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_GROUP_PASSAGE_ONLY = $previous
}
Select-String -Path $log -Pattern '^Passage ', '^Landing replay and load', '^Group passage '
```

九场地面测试各使用八辆坦克和六名步兵。除开阔地、单格通道和桥坡外，还会中途清除障碍、反向改令、让领头步兵或车辆停下再走，以及封路或断桥。每一步都对照串行与四个工作线程的模拟状态。

- 看 `Cross` 可按首次越线时刻还原通行顺序。`End` 列出最终格、子格及单个单位连续受阻的最长步数 `maxBlocked`。
- `repaths` 是路径重算次数，`pathFailures` 是寻路失败记录数。封路和断桥用来检查受阻反馈。破障场景在第 480 步重新发令，清障前出现寻路失败仍可能全员抵达。
- 第十场 `landing` 用三辆坦克和三架自动降落的飞行器，在第 60 步存档，比较连续运行、普通读档和回放。成功时末行包含 `Group passage scenes=10 failed=0`。

在普通规则下连续两次运行，单格通道和破障场景的 14 个单位都通过，最长连续受阻分别为 164 和 141 步。空地混编读档和回放均继续了 1,003 步。以上数字用于复核这组场景，其他规则下的耗时可能不同。

<a id="ground-motion-trace"></a>
#### 运行地面移动轨迹测试

用[开局计时测试](#skirmish-timing-check)生成的普通生产配置，在 PowerShell 7 中运行以下命令。地图用于加载规则和资源。测试另建平地，逐个放入 E1、MTNK 和 FV，避免其他单位和镜头变化干扰测量。

```powershell
$folder = New-Item -ItemType Directory -Path ./results/motion-01 -ErrorAction Stop
$log = Join-Path $folder.FullName 'motion.txt'
$previous = $env:CONCORD_COMMAND_SMOKE_GROUND_MOTION_TRACE_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_GROUND_MOTION_TRACE_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./maps/duel.map | Out-File -FilePath $log -Encoding utf8 -NoClobber
    if ($LASTEXITCODE) { throw 'Motion test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_GROUND_MOTION_TRACE_ONLY = $previous
}
Select-String -Path $log -Pattern '^Motion summary ', '^Ground motion trace passed'
```

每个单位在 30 Hz 和 60 Hz 下各跑直行、穿矿、斜行、反向起步、急停后续行和途中掉头六种场景。成功时会列出 36 条摘要。将逻辑步数除以对应的 Hz 即得秒数。

- `cell` 是首次进入相邻逻辑格的时刻，`body` 是单位首次发生连续位移的时刻。每条 `motion,` 记录还列出了朝向和包含子格偏移的位置。
- `turn` 记录第一次朝向变化。比较 `straight` 与 `turn` 两组数据，可以量出初始朝向相反时多等了多久。
- `arrival` 表示进入目标格，`rest` 表示移动结束。测试再观察一秒，检查位置和朝向是否保持不变。
- 比较 `straight` 与 `ore` 的 `crossing`，可看出从第 11 列进入第 18 列的用时差。没有发生的事件记为 `-1`。

<a id="mining-balance-check"></a>
#### 运行矿区长局测试

沿用[开局计时测试](#skirmish-timing-check)生成的普通生产配置和资源。选用有矿石、宝石和自然扩散的双起点地图，基地周围需要有建造电厂和矿场的空间。使用标准矿价，每份矿石 25、宝石 50。用 PowerShell 7 在新目录中保存日志。

```powershell
$folder = New-Item -ItemType Directory -Path ./results/mining-01 -ErrorAction Stop
$log = Join-Path $folder.FullName 'mining.txt'
$previous = $env:CONCORD_COMMAND_SMOKE_MINING_BALANCE_ONLY
try {
    $env:CONCORD_COMMAND_SMOKE_MINING_BALANCE_ONLY = '1'
    ./bin/concord_runtime.exe --command-smoke-test `
        --config ./results/opening-01/samples/speed-3-instant-no-run-1/session.ini `
        --resource-root ./game-data --local-data-root ./local_data `
        --map ./maps/duel.map | Out-File -FilePath $log -Encoding utf8 -NoClobber
    if ($LASTEXITCODE) { throw 'Mining test failed.' }
} finally {
    $env:CONCORD_COMMAND_SMOKE_MINING_BALANCE_ONLY = $previous
}
./tests/gameplay/Get-SkirmishMiningBalance.ps1 -LogFile $log | Format-Table -AutoSize
```

两组均关闭电脑经济，布置相同的电厂和矿场，从开局准备结束后开始计时。每组运行 36,000 个逻辑步，逐步核对回放。在第 5 个模拟分钟保存并恢复，比较余下 27,000 步的矿格、矿车任务、位置和资金。

- 表格列出起点及第 5、10、20 分钟的观测。`ore` 和 `gems` 是格数，`oreBails` 和 `gemBails` 是可采份数。密度阶段从零起算，零阶段仍有一份资源。
- `Change` 记录矿格变化。`field` 和 `tree` 分别表示自然生长或扩散、矿树产矿的触发条件。两者同一步触发时，单看格数无法判定来源。
- `Deposit` 记录每批入账。混装时同一趟可能分批卸下矿石和宝石，表中 `batches` 与 `trips` 分别计数。地图不同，剩余矿量和累计收入也会变化。

<a id="production-ledger-check"></a>
#### 运行生产流水测试

使用与开局计时测试相同的环境。地图需在基地附近留出部署防御、矿场和两座战车工厂的空间。使用标准造价，确保采矿收入不会在单笔订单付款期间改变余额。

```powershell
./tests/gameplay/Run-SkirmishProductionTiming.ps1 `
    -Runtime ./bin/concord_runtime.exe `
    -ResourceRoot ./game-data `
    -LocalDataRoot ./local_data `
    -Map ./maps/duel.map `
    -OutputDirectory ./results/production-01 `
    -ProductionLedger
```

- 固定游戏速度 3，普通生产和无冷却各重复两次。测试在首名步兵出现后暂时限制可用资金，检查短款退款和足额付款。普通模式还会暂停并恢复订单，在矿场建造途中临时降低发电量，再恢复供电。
- `ledger.csv` 每局记录七笔成功订单。`order` 是下单时刻，`firstDebit` 是首次扣款时刻，`debits` 是扣款次数，`ready` 是付清时刻，`created` 是放置或生成时刻。带有出口占用记录的单位在 `released` 时释放出口，其他订单将该列记为生成时刻。时刻均以逻辑步表示。
- 在日志中查找 `Payment` 可逐笔核算金额，`Short` 和 `Hold` 记录独立的退款检查，`Computer` 记录对手建造支出。对比相同模式的两轮记录时，脚本排除实际等待时间，逐条比较交易事件。

<a id="power-grid-check"></a>
#### 运行电力与生产测试

沿用开局计时测试的资源与地图要求。使用未改动的电厂、雷达、防空和维修规则，并为结果指定新目录。

```powershell
./tests/gameplay/Run-SkirmishProductionTiming.ps1 `
    -Runtime ./bin/concord_runtime.exe `
    -ResourceRoot ./game-data `
    -LocalDataRoot ./local_data `
    -Map ./maps/duel.map `
    -OutputDirectory ./results/power-01 `
    -PowerGrid
```

脚本固定速度 3，分别关闭和开启无冷却。每局由基地车展开后购买并放置电厂。测试将雷达和防空订单预置为可放置，再实际放置并等到展开结束。两座设施各耗电 50。

| 观测时点 | 电厂生命 | 供电 | 雷达和防空 |
| --- | ---: | ---: | --- |
| 满血 | 750 | 200 | 开启 |
| 第一次受损后重算 | 375 | 100 | 开启 |
| 再损失 1 点后重算 | 374 | 99 | 关闭 |
| 维修生效，供电尚未重算 | 382 | 99 | 关闭 |
| 下一次供电重算 | 382 | 101 | 开启 |

在 `grid.csv` 中，`instant` 为 0 表示普通生产，为 1 表示无冷却。先对比 `repaired` 与 `loaded-file`，再对比 `restored` 与 `first-after-repair-load`。每对记录的步号、电量、设施状态、余额和队列摘要应相同。普通生产还会核对停电前已在建的订单和停电后新下的订单。每局的维修存档保存在该局的 `grid/repair.ini`。

### 主战局呈现后端

完整 Windows 产品构建包含私有 D3D11 呈现器，使用已选 Windows SDK 的 D3D11、DXGI 和 DWM 接口，构建时一并离线编译菜单与地图着色器。这里的完整 CPU 帧上传路径仍不使用着色器；地图 GPU 绘制由独立选项控制。独立核心构建不包含这些后端，也无需 SDL3。准备本地游戏资源后，在仓库根目录显式选择：

```powershell
.\bin\concord_runtime.exe --frame-backend software
.\bin\concord_runtime.exe --frame-backend d3d11
.\bin\concord_runtime.exe --frame-backend d3d11-warp
```

| 参数值 | 含义 |
| --- | --- |
| `software` | 默认软件／GDI 呈现 |
| `auto` | 当前实际选择软件，并记录性能门槛原因 |
| `d3d11` | 请求硬件 D3D11，最低功能级别 11_0，并检查格式与计时查询能力 |
| `d3d11-warp` | 明确请求 WARP 软件设备，用于兼容性和对照，不代表硬件 GPU 性能 |

这些选项只影响本机显示，不写入游戏配置、存档、协议或确定性哈希。D3D11 使用已完成的 BGRA8 CPU 帧，按当前客户区尺寸上传并以 `Present(1, 0)` 呈现；不改变原 CPU 缩放、输入坐标或世界绘制，也不进行着色器绘图、颜色转换或 alpha 混合。

设备或呈现失败时会记录原因，释放 GPU 资源并转回原 GDI。可见且未最小化的窗口会按冷却时间和次数上限尝试重建，耗尽后继续使用软件，不会自动改用 WARP。`--skirmish-window sdl3` 可使用 `software` 或当前选择软件的 `auto`；选择 D3D11 或 WARP 时明确拒绝。

性能记录分别反映 CPU、GPU 上传及提交等待，不能据此声称整体加速或屏幕实际输出帧率。主战局字体组成仍有 Windows 私有实现，当前选项不表示整个游戏已跨平台。

### 遭遇战菜单 GPU 绘制

`--skirmish-drawing` 独立控制 Win32 遭遇战大厅和选图页的绘制方式，接受 `software / auto / d3d11 / d3d11-warp`，默认 `software`，当前 `auto` 也选择软件。完成构建并准备本地资源后，可显式选择：

```powershell
.\bin\concord_runtime.exe --skirmish-drawing d3d11
.\bin\concord_runtime.exe --skirmish-drawing d3d11-warp
.\bin\concord_runtime.exe --skirmish-drawing software
```

该路径让 GPU 直接执行有序绘制命令，包括索引图像、调色板、裁剪、整数混色、位图字形和最终客户区映射；复用现有 SHP／PAL 解码、菜单控制器及输入处理。正常呈现不先合成完整 CPU 菜单画面，也不读回 GPU 结果再合成。

硬件与 WARP 请求分开，WARP 仍是软件设备。切入随机地图编辑等未支持页面或发生后端故障时，释放 GPU 资源并在当前窗口会话中回到软件路径。SDL3 窗口仅支持软件菜单，与 GPU 菜单选项组合时明确拒绝。

`--frame-backend` 继续单独控制战局完整 CPU 帧如何显示，两组选项互不代替；启用菜单 GPU 绘制不改变世界模拟、资源优先级或战局绘图。所选菜单保留原像素与输入行为，测量结果只覆盖该菜单场景。

### 地图 GPU 绘制

`--map-drawing` 独立选择 Win32 战局地图的绘制方式，接受 `software / auto / d3d11 / d3d11-warp`，默认 `software`，当前 `auto` 也选择软件。完成构建并准备本地游戏资源后，从仓库根目录运行：

```powershell
.\bin\concord_runtime.exe --map-drawing software
.\bin\concord_runtime.exe --map-drawing d3d11
.\bin\concord_runtime.exe --map-drawing d3d11-warp
```

GPU 从自有 TMP／SHP／VXL 索引、调色板与原光照表执行颜色计算和有序合成，覆盖地形、物体、阴影、光照与迷雾。CPU 仍负责原解码、投影、索引深度、命中测试、地形查询、视野和模拟，不以硬件深度缓冲替代原遮挡规则。当前 VXL 范围为原 Reference／Point 模式，不表示 GPU 三维投影或其他绘制模式已经接入。

该路径复用窗口所属线程的 D3D11 呈现器，正常情况下不需要完整 CPU 地图图像或逐帧 GPU 图像读回；原生文字与界面覆盖通过私有适配组成绘制命令。设备或分配失败时，保留同帧转回原软件绘制的处理。

侧栏建造进度图标的半透明覆盖随地图命令顺序在 GPU 合成。每个颜色通道先分别截断源和目标半值，再相加，保留软件路径的取整结果。

`--frame-backend` 控制完整 CPU 帧的呈现，`--skirmish-drawing` 控制菜单绘制，`--map-drawing` 控制地图绘制。显式同时启用 D3D11 完整帧呈现与地图绘制时，两者必须选择相同设备；硬件与 WARP 混用会报错。SDL3 菜单与任一 D3D11／WARP 选项组合也会被拒绝。

硬件和 WARP 的测量结果分别记录；GPU 时间包含融合地图合成过程，不能逐层归因，也不能从 Present 调用或窗口提交间隔推定屏幕帧率。当前对照未证明整体加速，软件默认保持不变。

### GPU 资源预算与恢复

`--gpu-budget-mib` 接受 `32—256` 的整数，默认 `256 MiB`，约束应用管理的 GPU 载荷；操作系统提供进程预算时还会进一步限制分配。每个呈现器的 CPU 暂存另有 `256 MiB` 上限，包含帧准备快照和任务数据，既有单项容量保持不变。这些数值不代表整个进程或驱动的总内存。

```powershell
.\bin\concord_runtime.exe --map-drawing d3d11 --gpu-budget-mib 128
.\bin\concord_runtime.exe --map-drawing auto
```

呈现器保持最多一帧在途，资源复用或缩放前等待完成；等待最长 `250 ms`，超时转回软件。设备恢复只在可见、未最小化的 UI 边界尝试，间隔至少 `1000 ms`，每个呈现器最多两次重建。旧资源或旧设备代际的结果会被拒绝，恢复失败仍保留 CPU 权威状态与可用的软件显示。

代表性验收覆盖明确的失败注入和恢复流程，不能据此推定真实设备热拔出、长时运行或所有显示环境均已通过。`auto` 当前仍选择软件。

### 地图帧准备线程

`--frame-workers` 严格接受 `0 / 1 / 2 / 4`，默认 `0`。它只控制地图 GPU 路径的屏幕块命令索引准备，不改变模拟、寻路或巨炮预热的线程选项；软件地图路径不需要这项准备，实际使用零个帧准备工作线程。

```powershell
.\bin\concord_runtime.exe --map-drawing d3d11 --frame-workers 0
.\bin\concord_runtime.exe --map-drawing d3d11 --frame-workers 2
.\bin\concord_runtime.exe --map-drawing d3d11-warp --frame-workers 4
```

每帧最多四个任务，输入只含自有矩形和身份数值，工作线程不接触世界状态、图形设备或可变图像。结果按原命令顺序合并，取消、资源变化与退出会等待任务结束；快照和任务数据仍计入原 CPU 暂存上限。

`0` 使用原向量分桶参考算法，`1 / 2 / 4` 共用预分配内核。因此零线程与非零线程的差异包含算法整理成本，线程扩展效果应比较 `1` 与 `2 / 4`。所选准备工作的局部耗时下降不代表整局提速，默认选择保持不变。

## 联机与 MOD

局域网和互联网相关实现包含在源码中。互联网联机需要自行部署、配置本项目的服务端、证书和客户端凭据；它不代表兼容或接入原版 Westwood Online 服务。公开配置示例中的域名和凭据均为占位符。

示例 MOD 需要本机已有规则和素材。支持范围以源码实现为准，不保证任意第三方 MOD 可直接运行。

## 测试与开发

根目录 `CMakeLists.txt` 按顺序包含 `cmake/` 下的配置文件，它们共享根目录作用域；整理文件夹后仍使用 `tools/Build-Game.ps1` 作为普通构建入口。

完成对应构建目录的配置后，使用 PowerShell 7 运行明确的本地测试集合。默认 Clang 构建目录示例：

```powershell
pwsh -NoProfile -File .\tools\testing\Run-LocalTests.ps1 -Compiler Clang -BuildDirectory build/clang-cl-x64-release -Configuration Release -Profile windows-minimal
```

`windows-minimal` 包含 12 项不需要原游戏素材的检查；`windows-local-assets` 包含 4 项需要本机规则素材的检查。入口按显式选择的编译器校验缓存，再串行构建所选目标并精确执行对应测试。使用 MSVC 参考目录时传 `-Compiler MSVC -BuildDirectory build/msvc-reference`。测试入口的 `-Compiler` 缺省仍为 MSVC，因此 Clang 检查必须显式传 `-Compiler Clang`；这些集合不代表全部游戏功能或其他平台的验收。

结果默认保存在 `build/local-tests/` 的独立目录中。`results.json` 分别记录 `passed`、`failed`、`skipped`、`unsupported`、`not-built` 和 `not-run`，跳过、未构建或未执行不能计为通过。清单与条件见 [test-profiles.json](tools/testing/test-profiles.json)。

角色、计分、解码、预览会话、回放类型，以及新增输入、UI 时钟与地形查询检查，按具体 CMake 目标和 CTest 名称独立注册，未自动加入上述 12＋4 集合。标准合同和部分桥接检查见 [TestsUnitAndNetwork.cmake](cmake/TestsUnitAndNetwork.cmake)，地形与资源运行检查见 [TestsRuntimeRegression.cmake](cmake/TestsRuntimeRegression.cmake)，指针、光标与取消捕获检查见 [TestsAdditionalRegression.cmake](cmake/TestsAdditionalRegression.cmake)。

经济与传送标准目标定义见 [RuntimeSmokeTargets.cmake](cmake/RuntimeSmokeTargets.cmake)。传送提交和户级经济上下文的测试注册在 [TestsAdditionalRegression.cmake](cmake/TestsAdditionalRegression.cmake)，采矿编解码及经济生产固定步注册在 [TestsUnitAndNetwork.cmake](cmake/TestsUnitAndNetwork.cmake)。这些目标读取源码包内的自编夹具，仍按独立目标运行，不计入固定的 12＋4 集合。

源码还保留 [定时炸弹模块测试](tests/gameplay/RuntimeTimedBombModuleSmoke.cpp)、[定时炸弹兼容检查](tests/gameplay/RuntimeTimedBombCompatibilitySmoke.cpp)、[寻路候选独立测试](tests/pathfinding/PathGoalCandidatesIndependent.cpp)、[生产规则合同测试](tests/rules/RulesProductionLoaderContract.cpp) 和 [地形帧测试](tests/rendering/RuntimeMapTerrainFrameSmoke.cpp)。这些新增测试源码在开发环境单独构建验证，尚未注册为当前 CMake/CTest 目标，也未加入固定的 12＋4 集合；公开包不包含私人验证脚本、旧版本对照副本或运行记录。

视频服务、回放封包与恢复一致性检查分别以 `bink_playback_service_contract_test`、`match_replay_envelope_contract_test` 和 `runtime_recovery_consistency_contract_test` 注册在 [TestsUnitAndNetwork.cmake](cmake/TestsUnitAndNetwork.cmake)，LAN 地图传输检查 `runtime_lobby_map_transfer_contract_test` 注册在 [TestsAdditionalRegression.cmake](cmake/TestsAdditionalRegression.cmake)。它们仍独立于固定的 12＋4 集合。视频服务的无素材合同只验证服务边界和缺失输入处理，不能代替实际影片播放验收。

窗口生命周期、菜单控制器、颜色值、图像、字体、CPU 像素表面、音乐策略及其 Windows 适配，以及 TCP 边界和快照会话，均有单独的合同目标与测试注册。相关入口见 [TestsAdditionalRegression.cmake](cmake/TestsAdditionalRegression.cmake) 和各模块的 `*Contracts.cmake`；这些检查没有自动并入固定的 12＋4 集合。独立核心的 10 项测试通过 `concord_core_check` 执行，使用上文单独的核心构建目录。

辅助动画的 [自编合同测试](tests/rendering/RuntimeAuxiliaryAnimationContract.cpp) 以目标 `concord_auxiliary_animation_contract` 构建，并注册为 `runtime_auxiliary_animation_contract`，不需要官方素材。它检查帧范围、往返循环、速率、缺省输入及整数边界；SHP 边界输入继续由 `shp_codec_contract_test` 使用 [ShpCodecCorpus.h](tests/assets/ShpCodecCorpus.h) 检查。这些测试未加入固定的 12＋4 集合。

有界执行器和巨炮光栅内核分别注册 `bounded_task_executor_contract_test`、`grand_cannon_raster_contract_test`，均使用自编输入，不需要官方素材。在已配置的完整产品构建目录中，可单独构建并运行：

```powershell
$gameBuild = 'build/clang-cl-x64-release'
& $cmakeExe --build $gameBuild --target concord_bounded_task_executor_contract concord_grand_cannon_raster_contract --parallel 1
if ($LASTEXITCODE -ne 0) { throw '合同目标构建失败。' }
& "$toolRoot/CMake/bin/ctest.exe" --test-dir $gameBuild --no-tests=error --output-on-failure -j 1 -R '^(bounded_task_executor_contract_test|grand_cannon_raster_contract_test)$'
if ($LASTEXITCODE -ne 0) { throw '合同检查失败。' }
```

两份 [执行器合同工程](tests/infrastructure/task_executor/CMakeLists.txt) 和 [光栅合同工程](tests/render/grand_cannon_raster/CMakeLists.txt) 也支持作为独立 CMake 源工程，直接编译相同生产实现。它们不属于上文独立核心的固定 10 项集合，也未并入 12＋4 本地测试集合。

素材合同 `runtime_grand_cannon_prewarm_contract_test` 只在 Windows 且工程中存在 `RedAlert2/` 时注册，还需要本机规则、资源及配置指定的地图。它比较原预热结果与多种工作数的完整输出；无素材的纯内核合同不能替代这项检查。

候选任务和软件帧新增以下 CTest 注册，入口见 [TestsAdditionalRegression.cmake](cmake/TestsAdditionalRegression.cmake)：

| 测试名 | 范围 |
| --- | --- |
| `path_goal_candidate_task_contract_test` | 自有输入、结果身份、取消、异常与同步回退 |
| `path_goal_candidate_queue_differential_test` | 完整队列对照，默认使用 4 个工作线程 |
| `main_back_buffer_win32_contract_test` | Windows 主缓冲所有权、写入代际与释放 |
| `software_frame_contract_test` | 完整帧元数据、像素借用与提交计数 |
| `frame_presenter_win32_contract_test` | Windows 完整帧提交、字体组成与失败处理 |

这些测试不需要官方素材，但 Windows 适配合同仍需要相应系统能力；它们按完整产品配置中的独立目标执行，没有自动加入 12＋4 本地集合或独立核心的固定 10 项集合。[寻路结果对照](tests/pathfinding/PathGoalCandidateDifferential.cpp) 已接入上述队列测试。

[离线报告检查脚本](tools/testing/Test-OfflineReportEvidence.ps1) 使用 [自编规则与事件](tests/fixtures/offline_report_evidence)，核对报告来源、空输入、部分输入、完整字段与错误处理；生成的报告不等同于真实游戏行为通过。

测试清点从根构建配置、`cmake/` 和 `tests/` 的构建声明收集注册，结合 CMake File API 将测试关联到目标。在新构建目录，即使 CTest 元数据暂时没有未构建程序的可运行命令，也可以核对其注册归属。见 [Get-TestInventory.ps1](tools/testing/Get-TestInventory.ps1)。

结构检查入口见 [Run-StructureChecks.ps1](tools/testing/Run-StructureChecks.ps1)。它需要本工程已校验的 Clang/Ninja Release 构建目录、PowerShell 7，以及 Python 3.10 或更新版本的绝对路径。先按自己的安装位置修改示例解释器路径：

```powershell
pwsh -NoProfile -File .\tools\testing\Run-LocalTests.ps1 -Compiler Clang -BuildDirectory build/clang-cl-x64-release -Configuration Release -StructureOnly -PythonExecutable (Resolve-Path -LiteralPath '../Toolchains/Python/python.exe').Path
```

`-StructureOnly` 单独执行结构检查，不追加执行 12＋4 测试集合。入口校验缓存、刷新 CMake 元数据、冻结目标清单并运行合成夹具，然后检查依赖与精确例外；它不会构建游戏目标。结果默认写入已忽略的 `build/local-tests/structure-*/`，其中可能包含本机路径和环境信息，应留在本机。

[结构基线](tools/structure/structure-baseline.json) 保留 5,211 条逐项审核的精确例外。新增违规、出现次数增加或已经消失而尚未收紧的例外都会导致失败；工具不会自动扩大豁免范围。它提供所选构建配置的静态结构证据，不表示完整游戏、其他平台或性能已经验收。

已记录的验证覆盖所选标准合同、Windows 适配、资源查询、命令桥接及经济保存恢复对照。旧回归中已知的月球剧场深度、部分交互和几何绘制，以及 Yuri 采矿收入、完整 AI 经济、部分编队紧凑度与矿石动画检查失败仍保留；完整物理输入、IME、双端运行游戏，以及未覆盖的窗口、平台和性能场景不据此视为通过。

CMake 保留专项测试目标。部分测试只使用自编夹具，部分需要本地原游戏数据；资源相关测试与调试工具需要按自己的环境配置路径。不能将无素材环境下的编译成功视为全部游戏功能或全部测试通过。

普通构建只编译游戏核心与视频助手，避免一次构建全部历史测试目标。`samples/` 内的演示准备脚本与部分开发工具需要先具备相应本地数据；Python 工具的解释器和依赖应自行准备。

新增平台与生产会话合同见各模块的 `*Contracts.cmake`、[共享生产会话构建](cmake/ProductionSessionLibraries.cmake) 和 [测试注册](cmake/TestsUnitAndNetwork.cmake)。其中 7 份 `Actual*V1.bin` 是开发时采集的文字布局记录，本源码包不附带；相关原生对照可执行程序仍可构建，仅在相应记录存在时注册测试，位图字体对照还要求使用者自行准备字体。纯值、合成输入和其他已注册测试不受这些记录缺失影响。

菜单音效／主菜单音乐时钟诊断需要从项目根目录启动，显式指定各自 `build/smoke/menu-sfx-clock/` 或 `build/smoke/main-menu-music-clock/` 下尚不存在的输出子目录；不会使用开发者机器上的材料路径。构建脚本的可选 `-EvidenceDirectory` 同样限制在本项目 `build/` 内的新目录，未指定时沿用构建目录内的默认记录位置。

新增 AI 建造与战术、特殊武器动画和世界音效检查使用各自的 CMake 目标。AI 和动画的独立检查使用自编输入，可从 [模拟测试目录](tests/simulation) 和 [音效会话测试](tests/audio/world_backend_session) 查看实现。随机地图的 `runtime_random_map_generation_test` 和 `runtime_random_map_gameplay_test` 使用本机提供的游戏资源，并为每次运行分配独立输出目录。注册见 [TestsAdditionalRegression.cmake](cmake/TestsAdditionalRegression.cmake)。

[体素调整工具](tools/assets/vxl_tuner.ps1) 的预览和构建记录默认保存在项目的 `build/smoke/vxl-tuner/` 下。若通过工具调用 Clang 构建，自定义 `-OutputRoot` 也应位于项目的 `build/` 下。

### 可选菜单窗口合同

`runtime_second_window_contract_test` 在 Windows、`CONCORD_ENABLE_SDL3_WINDOW=ON` 且工程内存在 `local_data/resources/mix_exports/multimd/2peaks.map` 时注册。它需要自行准备的完整游戏资源和匹配的 SDL3 DLL，会实际创建窗口，不属于无素材测试集合。

执行入口为 [RunSecondWindowNative.cmake](cmake/RunSecondWindowNative.cmake)，另提供 [Run-SecondWindowContract.ps1](tools/testing/Run-SecondWindowContract.ps1) 用于指定运行程序和新的工程内输出目录。检查覆盖两种窗口的所选菜单画面与控制器状态、真实事件、像素坐标、捕获、缩放、关闭及资源释放；输出记录保存在本机构建目录中。它只验证所选菜单场景，不代表主战局已使用 SDL3 或所有游戏检查均已通过。

### D3D11 原生呈现合同

[D3D11FramePresenterWin32Contract.cpp](tests/infrastructure/D3D11FramePresenterWin32Contract.cpp) 使用自编像素输入，覆盖尺寸与步长、完整颜色、所属线程、窗口生命周期、失败清理和原 GDI 回退。它不需要官方游戏素材，但会实际创建窗口并检查硬件及 WARP，需要相应 Windows 图形环境；不是无窗口测试。

先完成完整 Windows 构建并设置“第一次构建”中的工具路径变量，再执行：

```powershell
$gameBuild = 'build/clang-cl-x64-release'
$ctestExe = Join-Path (Split-Path -Parent $cmakeExe) 'ctest.exe'
& $cmakeExe --build $gameBuild --target concord_d3d11_frame_presenter_win32_contract --parallel 1
if ($LASTEXITCODE -ne 0) { throw 'D3D11 合同构建失败。' }
& $ctestExe --test-dir $gameBuild --no-tests=error --output-on-failure -j 1 -R '^d3d11_frame_presenter_win32_contract_test$'
if ($LASTEXITCODE -ne 0) { throw 'D3D11 合同检查失败。' }
```

已完成的开发验证还包括主窗口软件、硬件和 WARP 的所选完整帧对照。设备移除场景使用明确故障注入，未据此声称真实驱动重置、设备热拔出、跨显示器 DPI／HDR 或长期设备恢复均已验证。既有游戏表现问题仍按原记录保留。

### GPU 菜单光栅合同

[MenuRasterD3D11Contract.cpp](tests/infrastructure/MenuRasterD3D11Contract.cpp) 使用自编像素、索引和字形输入，覆盖裁剪、命令顺序、透明索引、remap、混色、缩放、资源代际、错线程与重复提交，以及正常路径没有诊断读回。它不需要官方素材，但需要可创建真实窗口的 Windows 图形环境，并分别检查硬件和 WARP。

沿用完整产品构建的工具路径变量：

```powershell
$gameBuild = 'build/clang-cl-x64-release'
$ctestExe = Join-Path (Split-Path -Parent $cmakeExe) 'ctest.exe'
& $cmakeExe --build $gameBuild --target concord_menu_raster_d3d11_contract --parallel 1
if ($LASTEXITCODE -ne 0) { throw '菜单光栅合同构建失败。' }
& $ctestExe --test-dir $gameBuild --no-tests=error --output-on-failure -j 1 -R '^menu_raster_d3d11_contract_test$'
if ($LASTEXITCODE -ne 0) { throw '菜单光栅合同检查失败。' }
```

正式菜单的 [完整画面对照](src/ui/skirmish/diagnostics/RuntimeGpuMenuContract.inl) 与 [计时入口](src/ui/skirmish/diagnostics/RuntimeGpuMenuTiming.inl) 也保留源码；它们需要自行准备的游戏资源和交互桌面。开发验证覆盖了完整菜单、所选真实输入及预热后的重复资源创建与关闭，不将此结果扩大到全部游戏测试、长期设备恢复或其他平台。

### GPU 地图与原生覆盖合同

[MapRasterD3D11Contract.cpp](tests/infrastructure/MapRasterD3D11Contract.cpp) 与 [MapNativeOverlayD3D11Contract.cpp](tests/infrastructure/MapNativeOverlayD3D11Contract.cpp) 保留自编像素、材质、命令与原生覆盖输入，检查颜色、顺序、资源寿命、错误输入和失败回退。它们不需要官方素材，但需要 Windows 交互桌面及可用的图形设备。

沿用前文构建工具路径变量，可单独构建和检查：

```powershell
$gameBuild = 'build/clang-cl-x64-release'
$ctestExe = Join-Path (Split-Path -Parent $cmakeExe) 'ctest.exe'
& $cmakeExe --build $gameBuild --target concord_map_raster_d3d11_contract concord_map_native_overlay_d3d11_contract --parallel 1
if ($LASTEXITCODE -ne 0) { throw '地图 GPU 合同构建失败。' }
& $ctestExe --test-dir $gameBuild --no-tests=error --output-on-failure -j 1 -R '^(map_raster_d3d11_contract_test|map_native_overlay_d3d11_contract_test)$'
if ($LASTEXITCODE -ne 0) { throw '地图 GPU 合同检查失败。' }
```

实际地图、物体、阴影、光照、迷雾与 VXL 的集成诊断源码保留在各绘图模块的 `diagnostics/` 下；[地图计时入口](src/runtime/performance/diagnostics/RuntimeMapGpuTiming.inl) 也随源码提供。正式场景诊断需要自行准备的游戏资源；本机验收脚本、截图、原始计时和交接记录不随源码发布。

另保留独立的 [可见窗口诊断源码](tools/diagnostics/s41/visible_observer/VisibleObserver.cpp) 与 [带输入服务代理的窗口诊断](tools/diagnostics/s43/visible_observer/VisibleObserver.cpp) 及各自构建工程，用于观察指定进程的窗口可见性和呈现环境；它们不属于游戏日常构建，也不附带本机采样数据。

原生覆盖合同包含建造进度所用的索引图半透明合成，对照奇数颜色通道、透明索引、拉伸、裁剪及前后绘制命令。带绘制的联机诊断和帧准备诊断可以共用项目内 `build/smoke/joint-diagnostics/<轮次>/samples/` 下各自的输出子目录。

### 地图帧准备合同

[MapTilePreparationContract.cpp](tests/rendering/MapTilePreparationContract.cpp) 使用自编命令矩形和身份数据，对照独立的原算法，覆盖四种线程配置、输入所有权、顺序合并、身份变化、单帧接纳、取消、退出与预算拒绝，不需要官方素材。

```powershell
$gameBuild = 'build/clang-cl-x64-release'
$ctestExe = Join-Path (Split-Path -Parent $cmakeExe) 'ctest.exe'
& $cmakeExe --build $gameBuild --target concord_map_tile_preparation_contract --parallel 1
if ($LASTEXITCODE -ne 0) { throw '地图帧准备合同构建失败。' }
& $ctestExe --test-dir $gameBuild --no-tests=error --output-on-failure -j 1 -R '^map_tile_preparation_contract_test$'
if ($LASTEXITCODE -ne 0) { throw '地图帧准备合同检查失败。' }
```

原生呈现合同另包含 [资源寿命检查](tests/infrastructure/FrameLifetimeD3D11Checks.inl)，覆盖预算、在途帧、代际失效、恢复次数与软件回退；真实地图的 [恢复诊断](src/runtime/performance/diagnostics/RuntimeFrameDeviceRecoveryContract.inl) 保留源码，需要自行准备的游戏资源与交互桌面。

### 并行预热与性能工具

巨炮预热的专用环境变量为 `CONCORD_GRAND_CANNON_PREWARM_WORKERS`，可取 `0`、`1`、`2`、`4` 或 `auto`。`0` 在提交线程同步执行；`auto` 根据逻辑处理器数量预留两个后限制在 1–4，未知数量按 1 处理，不设置系统亲和性。普通游戏默认仍为 1，穷尽预热诊断默认仍为 4。此选项只影响这一预热消费者；分析工具的 `--workers` 含义保持原样。

[性能工具目录](tools/benchmarks) 保留重复运行、输入身份记录和原始日志汇总脚本；新增的 `.mjs` 脚本需要支持 ES 模块的 Node.js，仅使用内置模块。基线和设备诊断入口使用公开版默认 `build/clang-cl-x64-release/`，核对 Release 程序及本机部署来源，并要求新的工程内输出目录。基线运行还需要自行准备游戏数据和所选地图。

[设备诊断目录](tools/diagnostics) 是独立 Windows Clang 项目，检测设备、纹理、读回和计时能力，设备库不链接进游戏或独立核心。CPU 提交间隔、独立 GPU 探针和实际显示帧率是不同指标；当前工具没有测量游戏 GPU 帧时间或屏幕扫描输出帧率，所选阶段计时也不构成全游戏加速结论。

运行时产生的环境信息、绝对路径、日志和输入哈希属于本机记录，请将输出放在 `build/` 下并保留在本地。源码包不附带这些记录，也不附带依赖私人文档的验收和交接脚本。

重复采样脚本默认用 `bin/build-provenance.json` 核对已部署的 Clang Release 程序。使用 `--staged-provenance` 可改用项目 `build/` 内、与待测程序同目录的暂存来源清单。两种入口都会核对程序的 SHA-256，采样输出须位于项目内的新目录。见 [Run-Baseline.mjs](tools/benchmarks/s33/Run-Baseline.mjs)。

### 确定性候选计算与软件帧

`CONCORD_PATH_CANDIDATE_MODE` 可设为 `reference`、`shadow` 或 `parallel`，缺省为 `reference`。`reference` 使用原同步路径；`shadow` 对照结果并继续返回原同步结果；`parallel` 在原消费点校验并采用任务结果，拒绝或失败时同步回退。工作数由 `CONCORD_PATH_CANDIDATE_WORKERS` 指定为 `0 / 1 / 2 / 4`，缺省为 1；0 在提交线程执行，不创建工作线程。

这组选项只控制初始目标候选内核，与巨炮预热选项及分析工具的 `--workers` 分开使用。原 A*、环形回退、请求顺序、缓存、随机数及逻辑预算继续由原所有者处理，不能据此推断整个寻路或模拟已经并行。

软件帧接口同步借用最终像素，支持默认 GDI 和可选 D3D11 完整帧呈现，故障时保留原 GDI 路径。每次提交有新序号；复用场景时，场景版本与模拟 tick 保持，界面叠加仍可变化。完整帧准备与最终提交共同计入当前提交 CPU 时间，不能与旧版只统计 `BitBlt` 的数值直接比较。

需要实际游戏素材的 [候选联机及生命周期诊断](src/simulation/navigation/pathfinding/diagnostics/RuntimePathCandidateNetworkSmoke.inl) 须从工程根运行，自行准备 `RedAlert2/`、`local_data/` 和指定地图。公开版将诊断记录、配置与保存路径限制在 `build/smoke/path-candidate/` 内，并要求新的输出位置；本机运行记录不随源码发布。

## 上传 GitHub

仅上传这个源码目录的文件。不要上传原私人开发包、父目录、构建验证目录或旧 `.git` 历史。

首次创建公开仓库时，先进入这个源码目录，执行 `git init -b main` 创建全新独立仓库，再提交文件、配置你自己的 GitHub 远程地址。已有公开仓库更新时，沿用其独立 `.git`，复制更新后的源码内容再提交和推送，勿复制原开发工程的 `.git`。不要直接通过父目录的现有仓库推送，以免带入旧历史。若使用 GitHub 网页上传，请先解压源码 ZIP，再上传解压后的源码文件。

本仓库的 `.gitignore` 排除了原版数据目录、游戏素材格式、个人配置、缓存、编译产物和压缩包。源码公开包中的自编 INI/MAP 测试夹具有明确例外；不要用原版文件覆盖这些示例后提交。

游戏图像、模型、调色板、音频、视频、字体、官方地图、完整原版规则文件、游戏 EXE/DLL 以及从 MIX 提取的内容，均不属于本仓库发布范围。

## 版权与源码许可

RA2/YR 的名称、商标、原版程序及素材归各自权利人所有。本项目为非官方工程，与原游戏权利人无官方关联；公开引擎源码不授予原版游戏或其素材的使用、复制或再分发许可。

本仓库中由作者编写并有权许可的引擎源码、构建与开发工具、测试代码、自编测试夹具及示例，采用 **GNU General Public License 第 3 版（仅第 3 版）**，SPDX 标识为 `GPL-3.0-only`。完整许可证见 [LICENSE](LICENSE)。

你可以依照该许可证使用、修改和再分发这些内容；再分发时须遵守 GPL 第 3 版的要求。本项目按现状提供，不附带任何保证，具体以许可证全文为准。

上述源码许可不包含原版 RA2/YR 的程序、素材或商标授权，也不改变任何第三方内容本身的权利归属。
