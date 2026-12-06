# X-HiBer-CCM

STM32 **CCM（Core-Coupled Memory）** 高速内存的驱动与分配器：让高频读写的数据结构跑在零等待内存上。

## 特性

- **两种分配方式**
  - 编译期：`XH_CCM_DEFINE(type, name)` 把对象放进 `.xh_ccm` 段（NOLOAD）；
  - 运行期：`XH_CCM_Init()` 后 `XH_CCM_Alloc()` / `XH_CCM_Free()`，TLSF 分配器，分配/释放 O(1)。
- **多命名池**：按用途隔离（CAN 通道表、协议重组缓冲、线程栈…），互不挤占。
- **统计可观测**：容量/已用/峰值/失败次数，便于上板压测。
- **地址域自检**：`XH_CCM_IsCCM()` 供其他库做"DMA 缓冲禁止入 CCM"的断言。
- 依赖 `X-HiBer-Base`；与 `X-HiBer-CAN` / `CANP` / `UART` / `CANStream` 可选集成。

## 快速开始

```cmake
add_subdirectory(submodules/X-HiBer-Base)
add_subdirectory(submodules/X-HiBer-CCM)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE xhiber_ccm)
```

```c
#include "xh_ccm.h"   /* C：xh_ccm_c.h 的聚合头 */

void App_Init(void)
{
  XH_CCM_Config cfg = {
      .pool_mem = nullptr,   /* 用链接脚本导出的 .xh_ccm 段 */
      .pool_size = 0,
      .name = "app",
  };
  XH_CCM_Init(&cfg);
}

uint8_t *buf = XH_CCM_Alloc(512);
```

## 重要约束

| 约束 | 说明 |
| --- | --- |
| **DMA 到不了 CCM** | CCM 只挂在 CPU 总线上（F4 的 DMA 控制器只能访问 0x2000_0000 起的 SRAM）。DMA 收发缓冲必须放主 RAM |
| NOLOAD 段 | CCM 段在启动时不被搬运，里面的对象不能依赖初值，必须显式初始化 |
| 容量 | STM32F407 为 64 KB；F303 为 8 KB；具体见芯片手册 |
| 线程栈 | FreeRTOS 任务栈不参与 DMA，可以放 CCM；需通过 `XH_OS_AllocThreadStack` 钩子接入 |

## 文档

| 文档 | 内容 |
| --- | --- |
| [docs/quickstart.md](docs/quickstart.md) | 链接脚本配置、静态放置、运行期分配、统计、常见问题 |

## 状态

`0.1.0`：接口已定稿（M0 骨架），分配器与段放置实现在 M1 里程碑落地并通过板上单测。

## 许可

MIT，见 [LICENSE](LICENSE)。
