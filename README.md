# X-HiBer-CCM

STM32F4 CCM（Core-Coupled Memory，`0x10000000` 起 64 KB）高速内存管理库。
CCM 与 CPU 同频零等待，但 DMA 控制器无法访问，标准链接脚本通常把它闲置。
本库把这块内存利用起来：编译期把热数据静态放置进 CCM 段，运行期把剩余空间
做成 TLSF 内存池供分配/释放，并提供统计与代码段拷贝两类附加能力。

- 编译期静态放置：`XH_CCM_DEFINE(type, name)` 把对象放进 `.xh_ccm` 段，零运行期开销；
- 运行期分配：TLSF 分配器，分配/释放均 O(1)，8 字节对齐，支持任意 2 的幂对齐；
- 统计观测：容量 / 已用 / 峰值 / 成功/失败次数，随时可读；
- 地址域自检：`IsCCM()` 判断指针是否落在 CCM，供上层断言「DMA 缓冲不得入 CCM」；
- 代码段拷贝：`.xh_ccm_code` 链接段方案与运行期 `LoadCode()` 单函数搬运两种形式；
- 线程栈供给：链接本库后自动为 X-HiBer-OS 提供 `XH_OS_v1_AllocThreadStack()` 强符号，
  线程可申请 CCM 栈；
- 只依赖 X-HiBer-OS（状态码、临界区、tick），不依赖任何通讯库。

## 依赖与集成

依赖：X-HiBer-OS（必须，先于本库 `add_subdirectory`）。

```bash
git submodule add https://github.com/HiBer2007/X-HiBer-CCM.git submodules/X-HiBer-CCM
```

```cmake
add_subdirectory(submodules/X-HiBer-OS)
add_subdirectory(submodules/X-HiBer-CCM)
target_link_libraries(app PRIVATE xhiber_ccm)   # 别名 XH::ccm
```

宿主工程若提供 `stm32cubemx` 接口目标（STM32CubeMX 生成工程），本库自动
PRIVATE 继承其头文件路径与编译宏。

### CMake 缓存变量

| 变量 | 类型 | 默认 | 说明 |
| --- | --- | --- | --- |
| `XH_CCM_LIB_TYPE` | STRING | `STATIC` | 库类型：`STATIC` 或 `OBJECT` |
| `XH_HAL_VERSION` | STRING | `1` | HAL 后端版本：`1` = STM32Cube HAL（现役）；`2` = 下一代 HAL（预留，暂不可用） |

非法取值会使 CMake 直接 `FATAL_ERROR`。编译标准 C23 / C++17。

## 快速上手

C++ 权威接口（`xh_ccm.hpp`，`XH::CCM::Pool`）：

```cpp
#include "xh_ccm.hpp"

void App_Init(void)   /* RTOS 启动前调用 */
{
  /* nullptr：使用链接脚本导出的 .xh_ccm / .xh_ccm_pool 段 */
  if (XH::CCM::Pool::Init(nullptr) != XH_STATUS_OK) {
    /* 处理失败：通常是链接脚本未提供 CCM 段且芯片区间不可用 */
  }
}

void App_Use(void)
{
  void *buf = XH::CCM::Pool::Alloc(256);          /* 8 字节对齐 */
  if (buf != nullptr) {
    XH::CCM::Pool::Free(buf);
  }

  XH_CCM_Stats st;
  XH::CCM::Pool::Stats(&st);                      /* used / peak / fail_count */

  bool in_ccm = XH::CCM::Pool::IsCCM(buf);        /* DMA 缓冲禁止入 CCM 的断言 */
}
```

C 兼容层（`xh_ccm.h`，`XH_CCM_v1_*` 为 Pool 的浅封装）：

```c
#include "xh_ccm.h"

void App_Init(void)
{
  XH_CCM_Config cfg = {
      .pool_mem  = NULL,   /* NULL = 使用链接脚本导出的 CCM 段 */
      .pool_size = 0,      /* 0 = 整个可用段 */
      .name      = "app",  /* 统计/日志用，可为 NULL，最长 15 字符 */
  };
  (void)XH_CCM_v1_Init(&cfg);
}

void App_Use(void)
{
  uint8_t *buf = (uint8_t *)XH_CCM_v1_AllocAligned(256, 32);  /* 32 字节对齐 */
  if (buf != NULL) {
    XH_CCM_v1_Free(buf);
  }
}
```

编译期静态放置：

```c
#include "xh_ccm.h"

XH_CCM_DEFINE(XH_Base_ByteRing, g_hot_ring);   /* 落入 .xh_ccm 段，8 字节对齐 */

void App_Init(void)
{
  static uint8_t ring_mem[1024];   /* 缓冲可同样用 XH_CCM_DEFINE 放入 CCM */
  XH_Base_ByteRingInit(&g_hot_ring, ring_mem, sizeof(ring_mem));
}
```

## 配置参考

### `XH_CCM_Config`（运行期分配器配置）

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `pool_mem` | `void *` | 池起点。`nullptr` 表示使用链接脚本导出的 CCM 段（`.xh_ccm_pool` 优先，其次 `.xh_ccm`，均无符号时按芯片默认区间） |
| `pool_size` | `uint32_t` | 池字节数。`0` 表示使用整个可用段；显式给定时必须 ≥ 256，且 `pool_mem` 同时非空才生效 |
| `name` | `const char *` | 池名，统计/日志用，可为 `nullptr`，超长按 15 字符截断 |

### `XH_CCM_Stats`（统计，`GetStats` 输出）

| 字段 | 说明 |
| --- | --- |
| `capacity` | 池总容量（字节） |
| `used` | 当前已分配（字节，含块元数据） |
| `peak` | 历史峰值（字节） |
| `free_bytes` | 当前空闲（字节） |
| `alloc_count` | 成功分配次数 |
| `free_count` | 释放次数 |
| `fail_count` | 失败次数 |

## 行为与约束

### CCM 硬件规则

- **CCM 只能放数据，不能执行**。STM32F4 的 CCM 只挂在 CPU 的 D-bus 上，
  从 `0x10000000` 取指直接 HardFault；因此默认 `XH_CCM_CODE_EXEC = 0`，
  `XH_CCM_CODE` 标记退化为空，代码留在 Flash。可执行 CCM/ITCM 的系列
  （如 H7 的 ITCM）可把该宏置 1 启用指令段方案。
- **DMA 到不了 CCM**。任何 DMA 外设（UART、CAN、SPI、ADC……）的收发缓冲
  必须放在主 RAM；用 `IsCCM()` 在把缓冲交给 DMA 前做断言。
- **NOLOAD 段无初值**。`.xh_ccm` 与 `.xh_ccm_pool` 都是 NOLOAD，启动代码不搬运
  初值，放入其中的对象必须显式初始化。

### 分配器规则

- `Init()` 在 RTOS 启动前调用；`Start()` 幂等，仅校验已初始化（分配器不依赖
  RTOS 对象，临界区走 `XH_OS_v1_CriticalEnter`）。
- `Alloc` / `Free` 线程与 ISR 均可调用：TLSF 分配/释放 O(1)，临界区微秒级。
  `size == 0`、未初始化时返回 `nullptr`；`Free(nullptr)` 为空操作。
- `AllocAligned(size, align)`：`align ≤ 8` 时等同 `Alloc`；`align` 必须为 2 的幂，
  否则返回 `nullptr`。内部多申请 `align` 字节并记录「对齐指针 → 原始块」映射，
  映射表共 8 条，占满后该次分配失败并释放。
- 池可用空间不足 256 字节时 `Init()` 返回 `XH_STATUS_SIZE_ERR`。
- `GetStats()`：`out` 为空返回 `XH_STATUS_PTR_NULL`；未初始化返回
  `XH_STATUS_STATE_ERR` 且清零输出。

### 代码段拷贝规则

- **链接段方案（推荐，仅可执行 CCM 的芯片）**：`XH_CCM_CODE` 标记的函数进入
  `.xh_ccm_code` 段（VMA 在 CCM、LMA 在 Flash），`Init()` 启动时整段搬入 CCM。
  链接器把段内地址全部解析成 CCM 地址，函数间 `bl` 相对分支天然正确。
  标记必须与 `noinline` 同用（库已内置），防止函数被内联导致段为空。
  段大小与起点用 `CodeSize()` / `CodeBase()` 查询，未提供段时为 `0` / `nullptr`。
- **运行期单函数搬运（`LoadCode`）**：把 Flash 中一段机器码拷贝到 CCM
  （32 字节对齐），执行 DSB/ISB 后返回已置 Thumb 位、可直接调用的入口指针。
  被搬运的函数**不得包含对其它函数的 PC 相对分支**（`bl` 搬走后偏移失效），
  只适用于自包含的纯计算热点。分配的 CCM 内存不会自动释放，重复加载同一函数
  会重复占用。参数为空或 `size == 0` 返回 `XH_STATUS_ARG_ERR`，池满返回
  `XH_STATUS_NO_MEM`。

### 线程栈供给

链接本库后，`XH_OS_v1_AllocThreadStack()` 强符号自动生效：为
`XH_OS_ThreadCfg.stack_in_ccm = true` 的线程从池中分配 8 字节对齐的栈。
未链接本库时 OS 的弱默认实现返回 `nullptr`，线程栈退回 RTOS 堆，无需任何配置。

### 容量参考

| 项 | 值 |
| --- | --- |
| STM32F407/405/415/417 默认 CCM 区间 | `0x10000000`，64 KB |
| STM32F303xC/E、F358、F398 默认区间 | `0x10000000`，8 KB |
| 池最小尺寸 | 256 字节 |
| 对齐分配映射表 | 8 条 |
| 分配对齐 | 8 字节（TLSF 基础对齐） |

链接脚本片段见 [`ld/xh_ccm_stm32f4.ldi`](ld/xh_ccm_stm32f4.ldi)：
`.xh_ccm`（静态对象）→ `.xh_ccm_code`（指令段，`AT> FLASH`）→
`.xh_ccm_pool`（剩余全部，整块交给运行期分配器），要求 `MEMORY` 中已有
`CCMRAM (xrw) : ORIGIN = 0x10000000, LENGTH = 64K`（CubeMX 默认生成）。

## 文档

| 文档 | 内容 |
| --- | --- |
| [docs/quickstart.md](docs/quickstart.md) | 引入 → 链接脚本 → 静态放置 / 运行期分配 → 统计，精简流程 |

## 性能与资源开销

以下数值在 STM32F407 @168 MHz、`-Os` 优化、DWT 周期计数（`XH_OS_v1_CycleCount`）、每项 512 轮取 min/avg 的条件下测得；链接期占用取自真实固件 Release 映像的逐库统计。

| 操作 | 最小 | 平均 | 折算 |
| --- | --- | --- | --- |
| `Alloc(16) + Free` | 785 周期 | 814 | ≈4.7 µs |
| `Alloc(128) + Free` | 785 | 822 | ≈4.7 µs |
| `AllocAligned(256, 32) + Free` | 746 | 785 | ≈4.4 µs |
| `Alloc(4096) + Free` | 785 | 786 | ≈4.7 µs |
| `IsCCM` | 50 | 50 | ≈0.30 µs |
| `GetStats` | 136 | 136 | ≈0.81 µs |

- 分配器为 TLSF，O(1) 复杂度——分配成本与请求大小基本无关（16 B 到 4 KB 实测一致）。
- 上表为分配+释放成对操作在活池上测得，池水位净变化为 0。Debug(-O0) 构建下同一操作约 3.5 k 周期。
- 资源：分配器实例簿记 1152 B（32 位平台，含于库的静态占用）；块簿记头计入 `Stats.used`。
- 库本体链接占用（`-Os`，实测固件映像）：FLASH 1714 B / SRAM 1412 B。
- CCM 池本体由应用提供，池容量即 `Stats.capacity`（示例固件整机 CCM 峰值 11.3 KB / 64 KB）。

### 数据访问加速与确定性（CCM 的核心价值）

同一运算核与随机访存核，数据分别放在内部 SRAM（S-bus，经 AHB 矩阵与 DMA 共享端口）与 CCM（D-bus，核私有、零等待）。干扰源为 DMA2 循环内存搬运持续占用 SRAM 端口，干扰有效性经目的缓冲与 NDTR 自证：

| 核（512 元素/轮） | SRAM 安静 | SRAM 干扰 | CCM 安静 | CCM 干扰 |
| --- | --- | --- | --- | --- |
| 乘加（顺序读） | 3113 周期 | **3637（+17%）** | 3112 | **3128（+0.5%）** |
| 乘加 平均 | 3442 | **4011（+17%）** | 3336 | 3314 |
| 随机读 | 5684 | **6205（+9%）** | 5683 | **5696（+0.2%）** |
| 随机读 平均 | 6077 | **7128（+17%）** | 5997 | 6117 |

结论（STM32F4 @168 MHz）：

- **安静时 CCM 与 SRAM 等速**——F407 内部 SRAM 本身零等待，CCM 的价值不在绝对速度。
- **DMA 同时占用 SRAM 端口时，SRAM 数据路径慢 9~17%（最坏样本更高），CCM 路径完全不受影响**——把高频访问/实时敏感的变量与缓冲放进 CCM，得到的是**与总线负载无关的确定性访存**。对控制环周期抖动这就是加速。
- 把 DMA 大缓冲挪进 CCM 的反向收益：SRAM 端口让给 DMA，CPU 访存少排队。
- **指令加速不适用于 STM32F4**：本系列 CCM 只挂 D-bus、不可取指（`XH_CCM_CODE_EXEC=0`，从 0x10000000 取指直接 HardFault）。`XH_CCM_CODE`/`XH_CCM_v1_LoadCode` 的代码段特性面向具备可执行 CCM/ITCM 的系列（如 H7）；在 F4 上宏退化为空、代码留在 Flash，API 保持可移植。

## 版本

`0.1.0`（`XH_CCM_v1_Version()` / `XH::CCM::Pool::Version()`）。

## 许可

LGPL-3.0，见 [LICENSE](LICENSE)。
