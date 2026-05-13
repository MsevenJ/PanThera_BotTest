# DOBOT 接口独立测试

这个目录是独立的接口测试工程，只引用 `D:/Me/ruxinaai/PanTheraSys` 里的 DOBOT 适配器源码进行编译，不修改 `PanTheraSys` 项目内容。构建环境与当前 `PanTheraSys/build/CMakeCache.txt` 保持一致：CMake 3.21+、C++20、Qt 6.2、MinGW 8.1、Qt `Core`/`Network`。

## 现场使用方法

第一次到现场或远程协助测试时，先看 [DOBOT现场测试使用说明.md](DOBOT现场测试使用说明.md)。里面按顺序写了网络接线、电脑 IP 设置、打开图形面板、每个按钮怎么点、怎么看成功、失败时先查什么。

## 构建

当前机器上的 PanTheraSys build 使用 Qt MinGW：

```powershell
D:\software\tools\qt\6.2.0\mingw81_64\bin\qt-cmake.bat -S . -B build -G "MinGW Makefiles"
cmake --build build --config Debug
```

如果换回 PanTheraSys README 中规划的 MSVC 环境，也可以使用对应的 `qt-cmake.bat` 和生成器。若 `PanTheraSys` 路径不同，配置时追加：

```powershell
-DPANTHERA_SOURCE_ROOT=D:/Me/ruxinaai/PanTheraSys
```

## 安全默认行为

默认命令只连接 29999 Dashboard 端口并读取状态，不会上电、不使能、不写 IO、不运动：

```powershell
.\build\dobot_interface_test.exe --host 192.168.5.1 --mode probe
```

会改变机械臂状态的命令都必须显式加授权开关：

- `--allow-control`：允许 `RequestControl`、`ClearError`、`SpeedFactor`、`User`、`Tool`、`AccJ/AccL`、`VelJ/VelL`
- `--allow-power`：允许 `PowerOn`、`EnableRobot`
- `--allow-output`：允许 `DOInstant`、`ToolDOInstant`
- `--allow-motion`：允许 `MovJ`、`MovL`
- `--allow-raw`：允许发送任意原始命令

## 常用测试命令

更直观的远程测试方式是直接打开图形面板：

```powershell
.\build\dobot_interface_panel.exe
```

面板建议按 `连接检查 -> 只读体检 -> 低速准备 -> 上电使能 -> 小幅运动测试` 的顺序执行。上电使能和运动测试都需要先勾选现场安全确认；运动目标可以先运行只读体检，再点击 `用当前位置 + Z 5mm 填入目标` 自动生成一个小幅测试点。远程测试结束后点 `保存报告`，会在当前目录生成 `dobot_test_report.txt`。

只读探测：

```powershell
.\build\dobot_interface_test.exe --host 192.168.5.1 --mode probe
```

读取 IO：

```powershell
.\build\dobot_interface_test.exe --host 192.168.5.1 --mode io-read --io-index 1
```

切换 TCP 控制、清报警、低速参数设置，不上电不使能：

```powershell
.\build\dobot_interface_test.exe --host 192.168.5.1 --mode prepare --allow-control --speed-factor 20 --accel 20 --velocity 20 --user 0 --tool 0
```

上电并使能：

```powershell
.\build\dobot_interface_test.exe --host 192.168.5.1 --mode prepare --allow-control --allow-power --power-on --enable --speed-factor 20 --accel 20 --velocity 20
```

写控制柜 DO1：

```powershell
.\build\dobot_interface_test.exe --host 192.168.5.1 --mode io-write --allow-output --io-index 1 --set-do on
```

直线运动到指定笛卡尔点位：

```powershell
.\build\dobot_interface_test.exe --host 192.168.5.1 --mode move --allow-motion --motion movl --target-pose "-500,100,200,150,0,90" --user 0 --tool 0 --accel 20 --velocity 20 --smooth 0
```

## PanTheraSys 当前需要覆盖的 DOBOT 接口清单

| 类别 | TCP 指令 | 当前用途 | 测试方式 |
| --- | --- | --- | --- |
| 通信 | 29999 Dashboard 端口 | 发送控制指令和读取状态 | 连接测试、超时测试、原始响应解析 |
| 控制权 | `RequestControl()` | 切换到 TCP 控制模式 | `--mode prepare --allow-control` |
| 上电/使能 | `PowerOn()`、`EnableRobot(...)`、`DisableRobot()` | 实机操纵前置条件 | `--allow-power` 后人工确认执行 |
| 报警/停止 | `ClearError()`、`Stop()`、`Pause()`、`Continue()`、`EmergencyStop(mode)` | 报警恢复、暂停/继续、急停 | 默认不自动跑，必要时用 `--mode raw --allow-raw` 点测 |
| 速度和坐标系 | `SpeedFactor()`、`User()`、`Tool()`、`AccJ()`、`AccL()`、`VelJ()`、`VelL()` | 运动前设置全局速度、用户坐标系、工具坐标系和默认速度/加速度 | `prepare` 模式 |
| 状态读取 | `RobotMode()`、`GetPose()`、`GetAngle()`、`GetCurrentCommandID()` | UI/安全逻辑需要知道状态、位姿、关节角、队列执行进度 | `probe` 模式 |
| IO 读取 | `DI()`、`GetDO()`、`ToolDI()`、`GetToolDO()` | 读取控制柜和末端输入/输出状态 | `io-read` 模式 |
| IO 输出 | `DO()`、`DOInstant()`、`ToolDO()`、`ToolDOInstant()` | 控制外部设备或末端输出 | `io-write` 模式默认使用立即指令 |
| 运动 | `MovJ()`、`MovL()` | `DobotMotionController::moveTo` 最终调用的关节/直线运动能力 | `move` 模式，必须提供目标点和 `--allow-motion` |

文档版本：`DOBOT TCP_IP二次开发接口文档_V4.6.6_20260410_cn.pdf`。其中 29999 是 Dashboard 控制端口；30004/30005/30006 是实时反馈端口，当前 `PanTheraSys` 代码还没有实现实时反馈解析，所以本测试先覆盖 29999 控制与状态接口。
